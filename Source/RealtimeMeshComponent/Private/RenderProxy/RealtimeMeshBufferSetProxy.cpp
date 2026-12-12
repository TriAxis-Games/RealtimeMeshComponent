// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshBufferSetProxy.h"

#include "RealtimeMeshComponentModule.h"
#include "Data/RealtimeMeshShared.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "MaterialDomain.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "Materials/Material.h"
#include "RealtimeMeshUpdateDiagnostics.h"
#include "RenderProxy/RealtimeMeshStaticRayTracing.h"
#include "Core/RealtimeMeshEngineCompat.h"
#if RHI_RAYTRACING
#include "RayTracingGeometry.h"
#endif

namespace RealtimeMesh
{
	FRealtimeMeshBufferSetProxy::FRealtimeMeshBufferSetProxy(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshBufferSetKey& InKey)
		: Context(InContext)
		, Key(InKey)
		// Made by UpdateCachedState, or shared by Clone.
		, VertexFactory(nullptr)
		, bVertexFactoryDirty(false)
	{
	}

	FRealtimeMeshBufferSetProxy::~FRealtimeMeshBufferSetProxy()
	{
		check(IsInRenderingThread());
		Reset();
	}

	TSharedRef<FRealtimeMeshBufferSetProxy> FRealtimeMeshBufferSetProxy::Clone() const
	{
		const TSharedRef<FRealtimeMeshBufferSetProxy> Cloned = Context->CreateBufferSetProxy(Key);
		Cloned->Config = Config;
		// Safe to share: UpdateCachedState allocates a new factory rather than reinitializing this one.
		Cloned->VertexFactory = VertexFactory;
		// Buffers are shared (updates replace entries, never mutate buffers); the map itself is copied.
		Cloned->Streams = Streams;
		Cloned->DrawMask = DrawMask;
		Cloned->bVertexFactoryDirty = false;
		Cloned->StreamGeneration = StreamGeneration;
#if RHI_RAYTRACING
		Cloned->RayTracingGeometry = RayTracingGeometry;
		// Must travel with the shared geometry, or the rebuild-skip compare could never match.
		Cloned->LastRayTracingSignature = LastRayTracingSignature;
#endif
		// ParentLOD left null; the owning LOD sets it (FindMutableBufferSet or UpdateCachedState).
		return Cloned;
	}

	FRealtimeMeshSectionProxyConstPtr FRealtimeMeshBufferSetProxy::GetSection(const FRealtimeMeshSectionKey& SectionKey) const
	{
		check(SectionKey.IsPartOf(Key));
		// A dead ParentLOD means this buffer set was shared into a newer version whose old LOD died
		// (see the ParentLOD note in the header).
		const auto LODPinned = ParentLOD.Pin();
		if (!ensure(LODPinned.IsValid()))
		{
			return FRealtimeMeshSectionProxyConstPtr();
		}
		return LODPinned->GetSection(SectionKey);
	}

	TSharedPtr<FRealtimeMeshGPUBuffer> FRealtimeMeshBufferSetProxy::GetStream(const FRealtimeMeshStreamKey& StreamKey) const
	{
		return Streams.FindRef(StreamKey);
	}

	FRayTracingGeometry* FRealtimeMeshBufferSetProxy::GetRayTracingGeometry()
	{
#if RHI_RAYTRACING
		return RayTracingGeometry.IsValid() && RayTracingGeometry->IsValid()? RayTracingGeometry.Get() : nullptr;
#else
		return nullptr;
#endif
	}

	void FRealtimeMeshBufferSetProxy::UpdateConfig(const FRealtimeMeshBufferSetConfig& NewConfig)
	{
		if (Config != NewConfig)
		{
			Config = NewConfig;
			bVertexFactoryDirty = true;
		}
	}

	void FRealtimeMeshBufferSetProxy::CreateSectionIfNotExists(const FRealtimeMeshSectionKey& SectionKey)
	{
		check(SectionKey.IsPartOf(Key));
		const auto LODPinned = ParentLOD.Pin();
		if (!ensure(LODPinned.IsValid()))
		{
			return;
		}
		// A section created through a buffer set is bound to it.
		LODPinned->CreateSectionIfNotExists(SectionKey, Key.Index());
	}

	void FRealtimeMeshBufferSetProxy::RemoveSection(const FRealtimeMeshSectionKey& SectionKey)
	{
		check(SectionKey.IsPartOf(Key));
		const auto LODPinned = ParentLOD.Pin();
		if (!ensure(LODPinned.IsValid()))
		{
			return;
		}
		LODPinned->RemoveSection(SectionKey);
		bVertexFactoryDirty = true;
	}

	void FRealtimeMeshBufferSetProxy::CreateOrUpdateStream(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferSetStreamUpdateDataRef& InStream)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::CreateOrUpdateStream);

		// Creates the buffer now if it wasn't created async.
		InStream->FinalizeInitialization(RHICmdList);

		check(InStream->GetBuffer().IsValid() && InStream->GetBuffer()->GetSize() > 0);

		// Only drop our reference: snapshots may still share the old buffer, which the deleter frees
		// once the last one lets go. Don't call ReleaseUnderlyingResource.
		Streams.Remove(InStream->GetStreamKey());

		TSharedPtr<FRealtimeMeshGPUBuffer> GPUBuffer = InStream->GetStreamKey().GetStreamType() == ERealtimeMeshStreamType::Vertex
							? StaticCastSharedPtr<FRealtimeMeshGPUBuffer>(TSharedPtr<FRealtimeMeshVertexBuffer>(MakeShareable(new FRealtimeMeshVertexBuffer(InStream->GetBufferLayout()), FRealtimeMeshRenderResourceDeleter<FRealtimeMeshVertexBuffer>())))
							: StaticCastSharedPtr<FRealtimeMeshGPUBuffer>(TSharedPtr<FRealtimeMeshIndexBuffer>(MakeShareable(new FRealtimeMeshIndexBuffer(InStream->GetBufferLayout()), FRealtimeMeshRenderResourceDeleter<FRealtimeMeshIndexBuffer>())));

		GPUBuffer->InitializeResources(RHICmdList, InStream);
		Streams.Add(InStream->GetStreamKey(), GPUBuffer);

		check(GPUBuffer);
		check(GPUBuffer->IsResourceInitialized());

		bVertexFactoryDirty = true;
		bPrevPositionWritten |= InStream->GetStreamKey() == FRealtimeMeshStreams::PositionPrev;
		++StreamGeneration;
	}

	bool FRealtimeMeshBufferSetProxy::CanUpdateStreamInPlace(const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData, int32 ElementOffset, int32 NumElements) const
	{
		const TSharedPtr<FRealtimeMeshGPUBuffer>* Found = Streams.Find(UpdateData->GetStreamKey());
		if (!Found || !Found->IsValid())
		{
			return false;
		}

		// A copied buffer set shares its buffers with the version it was copied from, which a scene proxy may still
		// draw; only a buffer nothing else holds can be written without that version seeing the write.
		if (Found->GetSharedReferenceCount() != 1)
		{
			return false;
		}

		const FRealtimeMeshGPUBuffer& GPUBuffer = *Found->Get();

		// Only values may change, not layout or element count.
		if (GPUBuffer.GetBufferLayout() != UpdateData->GetBufferLayout() || UpdateData->GetNumElements() != GPUBuffer.Num())
		{
			return false;
		}

		return GPUBuffer.CanUpdateInPlace(UpdateData->GetBufferLayout(), ElementOffset, NumElements);
	}

	bool FRealtimeMeshBufferSetProxy::UpdateStreamInPlace(FRHICommandListBase& RHICmdList, const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData, int32 ElementOffset, int32 NumElements)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::UpdateStreamInPlace);

		const TSharedPtr<FRealtimeMeshGPUBuffer>* Found = Streams.Find(UpdateData->GetStreamKey());
		if (!Found || !Found->IsValid())
		{
			return false;
		}

		const void* SrcData = UpdateData->GetResource() ? UpdateData->GetResource()->GetResourceData() : nullptr;
		if (!SrcData)
		{
			return false;
		}

		// No bVertexFactoryDirty: the buffer handle and SRV are unchanged.
		const bool bUpdated = (*Found)->UpdateInPlace(RHICmdList, SrcData, ElementOffset, NumElements);
		if (bUpdated)
		{
			// The write copied the rows into staging memory.
			UpdateData->ReleasePayload();
			Diagnostics::NoteStreamBytesUploaded(static_cast<int64>(NumElements) * (*Found)->GetStride());
		}
		if (bUpdated && UpdateData->GetStreamKey() == FRealtimeMeshStreams::PositionPrev)
		{
			QueuePrevPositionFrameStamp(VertexFactory);
		}

#if RHI_RAYTRACING
		// Case 2 of the invalidation contract on FRealtimeMeshRayTracingBuildSignature: only a
		// Position write affects the BLAS, and the signature can't detect it.
		if (bUpdated && UpdateData->GetStreamKey() == FRealtimeMeshStreams::Position)
		{
			RefreshRayTracingGeometryInPlace(RHICmdList);
		}
#endif // RHI_RAYTRACING

		return bUpdated;
	}

	void FRealtimeMeshBufferSetProxy::RegisterGPUStream(FRHICommandListBase& RHICmdList, const TSharedRef<FRealtimeMeshGPUStream>& InStream)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::RegisterGPUStream);

		check(InStream->GetBuffer().IsValid());

		// As in CreateOrUpdateStream, only drop our reference; snapshots may share the old buffer.
		Streams.Remove(InStream->GetStreamKey());

		TSharedPtr<FRealtimeMeshGPUBuffer> GPUBuffer = InStream->GetStreamKey().GetStreamType() == ERealtimeMeshStreamType::Vertex
			? StaticCastSharedPtr<FRealtimeMeshGPUBuffer>(TSharedPtr<FRealtimeMeshVertexBuffer>(MakeShareable(new FRealtimeMeshVertexBuffer(InStream->GetLayout()), FRealtimeMeshRenderResourceDeleter<FRealtimeMeshVertexBuffer>())))
			: StaticCastSharedPtr<FRealtimeMeshGPUBuffer>(TSharedPtr<FRealtimeMeshIndexBuffer>(MakeShareable(new FRealtimeMeshIndexBuffer(InStream->GetLayout()), FRealtimeMeshRenderResourceDeleter<FRealtimeMeshIndexBuffer>())));

		GPUBuffer->InitializeResourcesFromGPUStream(RHICmdList, *InStream);
		Streams.Add(InStream->GetStreamKey(), GPUBuffer);

		check(GPUBuffer);
		check(GPUBuffer->IsResourceInitialized());

		bVertexFactoryDirty = true;
		// The buffer may be the same address with new GPU-written contents; the generation bump forces a BLAS rebuild.
		++StreamGeneration;
	}

	void FRealtimeMeshBufferSetProxy::RemoveStream(const FRealtimeMeshStreamKey& StreamKey)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::RemoveStream);

		if (Streams.Contains(StreamKey))
		{
			Streams.Remove(StreamKey);
			bVertexFactoryDirty = true;
			++StreamGeneration;
		}
	}

	bool FRealtimeMeshBufferSetProxy::InitializeMeshBatch(FMeshBatch& MeshBatch, FRealtimeMeshResourceReferenceList& Resources, bool bIsLocalToWorldDeterminantNegative) const
	{
		if (ensure(VertexFactory && VertexFactory->IsInitialized()) == false)
		{
			return false;
		}
		// Resources is unused: the version being drawn holds this buffer set, its vertex factory and its buffers, so
		// a batch needs no references of its own (nor the allocations they took).

		// The vertex factory hands back a reversed-winding index buffer for a mirroring transform if it has one, and
		// clears the flag when the buffer it returns has the normal winding. A mirroring transform flips the winding on
		// screen, so culling is reversed exactly when the winding wasn't, as FStaticMeshSceneProxy::IsReversedCullingNeeded.
		bool bDepthOnly = false;
		bool bReversedWinding = bIsLocalToWorldDeterminantNegative;
		FMeshBatchElement& BatchElement = MeshBatch.Elements[0];
		BatchElement.IndexBuffer = &VertexFactory->GetIndexBuffer(bDepthOnly, bReversedWinding, Resources);
		MeshBatch.VertexFactory = VertexFactory.Get();

		MeshBatch.LODIndex = Key.LOD();
		MeshBatch.SegmentIndex = 0;

		MeshBatch.ReverseCulling = bIsLocalToWorldDeterminantNegative != bReversedWinding;
		MeshBatch.bDisableBackfaceCulling = false;

		MeshBatch.CastShadow = DrawMask.ShouldRenderShadow();
		MeshBatch.bUseForMaterial = true;
		MeshBatch.bUseForDepthPass = true;
		MeshBatch.bUseAsOccluder = true;

		MeshBatch.Type = VertexFactory->GetPrimitiveType();
		MeshBatch.DepthPriorityGroup = SDPG_World;

		MeshBatch.bCanApplyViewModeOverrides = false;
		MeshBatch.bDitheredLODTransition = true;

		MeshBatch.bRenderToVirtualTexture = false;
		MeshBatch.RuntimeVirtualTextureMaterialType = 0;
		MeshBatch.bOverlayMaterial = false;

#if RHI_RAYTRACING
		MeshBatch.CastRayTracedShadow = MeshBatch.CastShadow;
#endif

		MeshBatch.bUseForWaterInfoTextureDepth = false;
		MeshBatch.bUseForLumenSurfaceCacheCapture = false;

#if UE_ENABLE_DEBUG_DRAWING
		MeshBatch.VisualizeLODIndex = MeshBatch.LODIndex;
#endif

		return true;
	}

	void FRealtimeMeshBufferSetProxy::UpdateCachedState(FRHICommandListBase& RHICmdList)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::UpdateCachedState);

		// Section range changes don't need a reinit: the factory's ValidRange depends only on the bound
		// buffers. Ranges are handled by the section draw masks and the ray-tracing build signature.
		const bool bNeedsFactoryInitialization = bVertexFactoryDirty || !VertexFactory.IsValid() || !VertexFactory->IsInitialized();

		if (bNeedsFactoryInitialization)
		{
			// New factory, so snapshots holding the old one keep rendering their state.
			VertexFactory = Context->CreateVertexFactory();
			VertexFactory->Initialize(RHICmdList, Streams);
		}
		if (bPrevPositionWritten)
		{
			QueuePrevPositionFrameStamp(VertexFactory);
		}

		bVertexFactoryDirty = false;
		bPrevPositionWritten = false;
		bLayoutChanged = false;
		// DrawMask is set later by SetDrawMaskFromActiveSections.
	}

	void FRealtimeMeshBufferSetProxy::SetDrawMaskFromActiveSections(FRHICommandListBase& RHICmdList, const TArray<int32>& ActiveSectionIndices, const TArray<TCowPtr<FRealtimeMeshSectionProxy>>& AllSections)
	{
		DrawMask = FRealtimeMeshDrawMask();
		for (const int32 SectionIndex : ActiveSectionIndices)
		{
			if (AllSections.IsValidIndex(SectionIndex))
			{
				DrawMask |= AllSections[SectionIndex]->GetDrawMask();
			}
		}

		if (DrawMask.HasAnyFlags())
		{
			DrawMask.SetFlag(Config.DrawType == ERealtimeMeshSectionDrawType::Static ? ERealtimeMeshDrawMask::DrawStatic : ERealtimeMeshDrawMask::DrawDynamic);
		}

#if RHI_RAYTRACING
		// Skip the rebuild when the build signature matches the live geometry (e.g. material/config-only
		// edits). bVertexFactoryDirty is already cleared by now; StreamGeneration carries that signal.
		const FRealtimeMeshRayTracingBuildPlan Plan = ComputeRayTracingBuildPlan(ActiveSectionIndices, AllSections);

		// A geometry built while the buffer set couldn't be ray traced statically has no geometry group, which static
		// ray tracing needs, so a config change that makes it eligible builds it again. One that makes it ineligible keeps
		// a grouped geometry: being in a group changes nothing for dynamic instances, and the plan rules the buffer set out.
		const bool bNeedsGroup = CanJoinStaticRayTracingGroup(Config) && RayTracingGeometry.IsValid() && IsNullRayTracingGeometryGroup(RayTracingGeometry->GroupHandle);
		if (RayTracingGeometry.IsValid() && RayTracingGeometry->IsValid()
			&& Plan.Signature.DescribesBuiltGeometry()
			&& Plan.Signature == LastRayTracingSignature
			&& !bNeedsGroup)
		{
			// DrawMask was reset above, so re-assert the RayTracing flag.
			DrawMask.SetFlag(ERealtimeMeshDrawMask::RayTracing);
			return;
		}

		if (BuildRayTracingGeometryFromPlan(RHICmdList, Plan))
		{
			DrawMask.SetFlag(ERealtimeMeshDrawMask::RayTracing);
		}
		LastRayTracingSignature = Plan.Signature;
#endif
	}

	void FRealtimeMeshBufferSetProxy::Reset()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::Reset);
		bLayoutChanged = true;

#if RHI_RAYTRACING
		// Snapshots may still hold the geometry; it's released when the last reference drops.
		RayTracingGeometry.Reset();
		LastRayTracingSignature = FRealtimeMeshRayTracingBuildSignature();
#endif
		// Shared with snapshots: drop references only, never release the RHI resources directly.
		VertexFactory.Reset();
		Streams.Empty();

		DrawMask = FRealtimeMeshDrawMask();
	}

	FRealtimeMeshRayTracingSectionLayout::EResult FRealtimeMeshRayTracingSectionLayout::Compute(TConstArrayView<FRealtimeMeshStreamRange> SectionRanges, FRealtimeMeshRayTracingSectionLayout& OutLayout)
	{
		OutLayout = FRealtimeMeshRayTracingSectionLayout();
		OutLayout.SectionSegments.Init(INDEX_NONE, SectionRanges.Num());

		struct FRange
		{
			int32 First;
			int32 NumPrimitives;
			int32 Section;
		};
		TArray<FRange, TInlineAllocator<16>> Ranges;
		for (int32 Section = 0; Section < SectionRanges.Num(); ++Section)
		{
			const int32 NumPrimitives = SectionRanges[Section].NumPrimitives(REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE);
			if (NumPrimitives > 0)
			{
				Ranges.Add({ SectionRanges[Section].GetMinIndex(), NumPrimitives, Section });
			}
		}
		if (Ranges.Num() == 0)
		{
			OutLayout.SectionSegments.Reset();
			return EResult::Empty;
		}
		Ranges.Sort([](const FRange& A, const FRange& B) { return A.First < B.First; });

		int32 Cursor = 0;
		for (const FRange& Range : Ranges)
		{
			if (Range.First % REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE != 0 || Range.First < Cursor)
			{
				OutLayout = FRealtimeMeshRayTracingSectionLayout();
				return EResult::NotContiguous;
			}
			if (Range.First > Cursor)
			{
				OutLayout.Segments.Emplace(Cursor / REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE, (Range.First - Cursor) / REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE);
				OutLayout.SegmentEnabled.Add(false);
			}
			OutLayout.SectionSegments[Range.Section] = OutLayout.Segments.Num();
			OutLayout.Segments.Emplace(Range.First / REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE, Range.NumPrimitives);
			OutLayout.SegmentEnabled.Add(true);
			Cursor = Range.First + Range.NumPrimitives * REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE;
		}
		OutLayout.MinIndex = Ranges[0].First;
		OutLayout.MaxIndex = Cursor - 1;
		return EResult::Ok;
	}

	TArray<int32> FRealtimeMeshRayTracingSectionLayout::GetSegmentMaterialSections() const
	{
		TArray<int32> SegmentSections;
		SegmentSections.Init(INDEX_NONE, Segments.Num());
		for (int32 Section = 0; Section < SectionSegments.Num(); ++Section)
		{
			if (SegmentSections.IsValidIndex(SectionSegments[Section]))
			{
				SegmentSections[SectionSegments[Section]] = Section;
			}
		}
		// A gap takes the section before it; a leading gap the first section after it.
		int32 Previous = INDEX_NONE;
		for (int32& Section : SegmentSections)
		{
			Section = Section != INDEX_NONE ? Section : Previous;
			Previous = Section;
		}
		const int32 LastLeadingGap = SegmentSections.FindLastByPredicate([](int32 Section) { return Section == INDEX_NONE; });
		if (LastLeadingGap != INDEX_NONE)
		{
			if (!SegmentSections.IsValidIndex(LastLeadingGap + 1))
			{
				return {};
			}
			for (int32 Segment = 0; Segment <= LastLeadingGap; ++Segment)
			{
				SegmentSections[Segment] = SegmentSections[LastLeadingGap + 1];
			}
		}
		return SegmentSections;
	}

#if RHI_RAYTRACING
	void FRealtimeMeshRayTracingSectionLayout::FillGeometryInitializer(FRayTracingGeometryInitializer& OutInitializer) const
	{
		// Segments count from the buffer's start: an offset would have to be a multiple of 16 bytes on D3D12.
		OutInitializer.IndexBufferOffset = 0;
		OutInitializer.TotalPrimitiveCount = GetTotalPrimitiveCount();
		OutInitializer.Segments.Reset(Segments.Num());
		for (int32 SegmentIndex = 0; SegmentIndex < Segments.Num(); ++SegmentIndex)
		{
			FRayTracingGeometrySegment& Segment = OutInitializer.Segments.AddDefaulted_GetRef();
			Segment.FirstPrimitive = Segments[SegmentIndex].Key;
			Segment.NumPrimitives = Segments[SegmentIndex].Value;
			// A gap: built with no primitives by both RHIs, there so the counts add up.
			Segment.bEnabled = SegmentEnabled.IsValidIndex(SegmentIndex) && SegmentEnabled[SegmentIndex];
		}
	}

	bool FRealtimeMeshRayTracingSectionLayout::ValidateGeometryInitializer(const FRayTracingGeometryInitializer& Initializer, int32 IndexStride, int32 NumMaterials, FString* OutError)
	{
		auto Fail = [OutError](FString&& Error)
		{
			if (OutError)
			{
				*OutError = MoveTemp(Error);
			}
			return false;
		};
		if (Initializer.TotalPrimitiveCount == 0 || Initializer.Segments.IsEmpty())
		{
			return Fail(TEXT("no primitives"));
		}
		if (Initializer.IndexBufferOffset % 16 != 0 || (IndexStride > 0 && Initializer.IndexBufferOffset % IndexStride != 0))
		{
			return Fail(FString::Printf(TEXT("index buffer offset %u isn't a multiple of 16 bytes and of the index size"), Initializer.IndexBufferOffset));
		}
		uint64 Sum = 0;
		uint64 End = 0;
		for (int32 SegmentIndex = 0; SegmentIndex < Initializer.Segments.Num(); ++SegmentIndex)
		{
			const FRayTracingGeometrySegment& Segment = Initializer.Segments[SegmentIndex];
			if (uint64(Segment.FirstPrimitive) + Segment.NumPrimitives > Initializer.TotalPrimitiveCount)
			{
				return Fail(FString::Printf(TEXT("segment %d ends past the total of %u primitives"), SegmentIndex, Initializer.TotalPrimitiveCount));
			}
			if (Segment.FirstPrimitive < End)
			{
				return Fail(FString::Printf(TEXT("segment %d overlaps the one before or is out of order"), SegmentIndex));
			}
			End = uint64(Segment.FirstPrimitive) + Segment.NumPrimitives;
			Sum += Segment.NumPrimitives;
		}
		if (Sum != Initializer.TotalPrimitiveCount)
		{
			return Fail(FString::Printf(TEXT("the segments have %llu primitives, the total is %u"), Sum, Initializer.TotalPrimitiveCount));
		}
		if (NumMaterials != Initializer.Segments.Num())
		{
			return Fail(FString::Printf(TEXT("%d materials for %d segments"), NumMaterials, Initializer.Segments.Num()));
		}
		return true;
	}
#endif

	bool FRealtimeMeshRayTracingSectionLayout::Validate(FString* OutError) const
	{
		auto Fail = [OutError](FString&& Error)
		{
			if (OutError)
			{
				*OutError = MoveTemp(Error);
			}
			return false;
		};
		if (Segments.IsEmpty())
		{
			return Fail(TEXT("no segments"));
		}
		if (SegmentEnabled.Num() != Segments.Num())
		{
			return Fail(TEXT("not one enabled flag per segment"));
		}
		int64 Sum = 0;
		for (int32 Segment = 0; Segment < Segments.Num(); ++Segment)
		{
			if (Segments[Segment].Key != Sum)
			{
				return Fail(FString::Printf(TEXT("segment %d starts at primitive %d, not where the previous one ends (%lld)"), Segment, Segments[Segment].Key, Sum));
			}
			if (Segments[Segment].Value <= 0)
			{
				return Fail(FString::Printf(TEXT("segment %d has no primitives"), Segment));
			}
			Sum += Segments[Segment].Value;
		}
		if (Sum != GetTotalPrimitiveCount())
		{
			return Fail(TEXT("the segments' primitive counts don't add up to the total"));
		}
		TArray<int32> SectionsPerSegment;
		SectionsPerSegment.Init(0, Segments.Num());
		for (const int32 Segment : SectionSegments)
		{
			if (Segment != INDEX_NONE)
			{
				if (!Segments.IsValidIndex(Segment) || !SegmentEnabled[Segment])
				{
					return Fail(FString::Printf(TEXT("a section maps to segment %d, which isn't an enabled segment"), Segment));
				}
				++SectionsPerSegment[Segment];
			}
		}
		for (int32 Segment = 0; Segment < Segments.Num(); ++Segment)
		{
			if (SectionsPerSegment[Segment] != (SegmentEnabled[Segment] ? 1 : 0))
			{
				return Fail(FString::Printf(TEXT("segment %d has %d sections"), Segment, SectionsPerSegment[Segment]));
			}
		}
		return true;
	}

#if RHI_RAYTRACING
	FRealtimeMeshRayTracingBuildPlan FRealtimeMeshBufferSetProxy::ComputeRayTracingBuildPlan(const TArray<int32>& ActiveSectionIndices, const TArray<TCowPtr<FRealtimeMeshSectionProxy>>& AllSections) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::ComputeRayTracingBuildPlan);

		FRealtimeMeshRayTracingBuildPlan Plan;
		Plan.Signature.StreamGeneration = StreamGeneration;
		Plan.Signature.bRayTracingEnabled = IsRayTracingEnabled();

		bool bShouldGenerateRayTracingGeometry = DrawMask.HasAnyFlags() && VertexFactory.IsValid() && Plan.Signature.bRayTracingEnabled
			&& Config.bGenerateRayTracingGeometry;

		// Only sections drawn in the main pass go into the ray-tracing geometry.
		TArray<FRealtimeMeshStreamRange, TInlineAllocator<16>> SectionRanges;
		SectionRanges.Reserve(ActiveSectionIndices.Num());
		for (const int32 SectionIndex : ActiveSectionIndices)
		{
			if (!AllSections.IsValidIndex(SectionIndex)) continue;
			const TCowPtr<FRealtimeMeshSectionProxy>& Section = AllSections[SectionIndex];
			if (Section->GetDrawMask().ShouldRender() && Section->GetDrawMask().ShouldRenderMainPass())
			{
				SectionRanges.Add(Section->GetStreamRange());
			}
		}

		FRealtimeMeshRayTracingSectionLayout Layout;
		const FRealtimeMeshRayTracingSectionLayout::EResult LayoutResult = FRealtimeMeshRayTracingSectionLayout::Compute(SectionRanges, Layout);
		if (LayoutResult == FRealtimeMeshRayTracingSectionLayout::EResult::NotContiguous)
		{
			// No sections at all is normal and doesn't warn.
			UE_LOG(LogRealtimeMesh, Warning, TEXT("No ray tracing geometry for buffer set %s of %s: two rendered sections overlap, or one starts between whole triangles."),
				*Key.ToString(), *Context->GetMeshName().ToString());
		}
		if (LayoutResult != FRealtimeMeshRayTracingSectionLayout::EResult::Ok)
		{
			bShouldGenerateRayTracingGeometry = false;
		}

		if (!bShouldGenerateRayTracingGeometry)
		{
			// Null buffers keep DescribesBuiltGeometry() false, so an empty plan never counts as a match.
			Plan.bShouldGenerate = false;
			return Plan;
		}

		Plan.PositionStream = StaticCastSharedPtr<FRealtimeMeshVertexBuffer>(Streams.FindChecked(FRealtimeMeshStreams::Position));
		Plan.IndexStream = StaticCastSharedPtr<FRealtimeMeshIndexBuffer>(Streams.FindChecked(FRealtimeMeshStreams::Triangles));
		Plan.bShouldGenerate = true;

		Plan.Signature.PositionBuffer = Plan.PositionStream->VertexBufferRHI;
		Plan.Signature.IndexBuffer = Plan.IndexStream->IndexBufferRHI;
		Plan.Signature.PositionNumVertices = Plan.PositionStream->Num();
		Plan.Signature.MinIndex = Layout.MinIndex;
		Plan.Signature.MaxIndex = Layout.MaxIndex;
		Plan.Signature.Segments = MoveTemp(Layout.Segments);
		Plan.Signature.SegmentEnabled = MoveTemp(Layout.SegmentEnabled);
		Plan.Signature.SectionSegments = MoveTemp(Layout.SectionSegments);

		return Plan;
	}

	bool FRealtimeMeshBufferSetProxy::BuildRayTracingGeometryFromPlan(FRHICommandListBase& RHICmdList, const FRealtimeMeshRayTracingBuildPlan& Plan)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::BuildRayTracingGeometryFromPlan);

		// Always a new geometry; snapshots keep the previous one alive.
		RayTracingGeometry.Reset();

		if (!Plan.bShouldGenerate)
		{
			return false;
		}

		check(VertexFactory->IsInitialized());
		check(Plan.PositionStream.IsValid() && Plan.IndexStream.IsValid());

		const FRealtimeMeshRayTracingBuildSignature& Sig = Plan.Signature;

		const FRealtimeMeshRayTracingSectionLayout Layout = Sig.GetLayout();
		FRayTracingGeometryInitializer Initializer;
		Initializer.DebugName = *(Context->GetMeshName().ToString() + TEXT("_") + Key.ToString() + " RTGeometry");
		Initializer.OwnerName = Context->GetMeshName();
		Initializer.IndexBuffer = Plan.IndexStream->IndexBufferRHI;
#if RMC_ENGINE_RAY_TRACING_INITIALIZER_NEEDS_INDEX_STRIDE
		Initializer.IndexBufferStride = Plan.IndexStream->IndexBufferRHI->GetStride();
#endif
		Initializer.GeometryType = RTGT_Triangles;
		Initializer.bFastBuild = true;
		Initializer.bAllowUpdate = false;
		Layout.FillGeometryInitializer(Initializer);
		for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
		{
			Segment.VertexBuffer = Plan.PositionStream->VertexBufferRHI;
			Segment.VertexBufferOffset = 0;
			Segment.MaxVertices = Plan.PositionStream->Num();
		}

		// The rules the RHIs check when they size and create the geometry (D3D12 asserts on them), and the material
		// count the gather hands the renderer (one per segment).
		FString LayoutError;
		if (!ensureMsgf(Layout.Validate(&LayoutError)
				&& FRealtimeMeshRayTracingSectionLayout::ValidateGeometryInitializer(Initializer, Plan.IndexStream->IndexBufferRHI->GetStride(), Layout.GetSegmentMaterialSections().Num(), &LayoutError),
			TEXT("Ray tracing geometry for %s breaks an RHI rule: %s"), *Key.ToString(), *LayoutError))
		{
			return false;
		}

		// Released on the render thread when the last reference drops.
		RayTracingGeometry = MakeShareable(new FRayTracingGeometry(), FRealtimeMeshRenderResourceDeleter<FRayTracingGeometry>());
		RayTracingGeometry->SetInitializer(Initializer);
		// A scene proxy can be ray traced statically only from geometry that never changes after it's built, and the scene
		// takes static geometry only from one geometry group (registered with the group when it's initialized).
		if (CanJoinStaticRayTracingGroup(Config))
		{
			RayTracingGeometry->LODIndex = Key.LOD();
			RayTracingGeometry->GroupHandle = Context->GetRayTracingState().AcquireGeometryGroup(Key.LOD());
		}
		RayTracingGeometry->InitResource(RHICmdList);

		check(RayTracingGeometry->GetRHI()->IsValid());

		return true;
	}

	void FRealtimeMeshBufferSetProxy::RefreshRayTracingGeometryInPlace(FRHICommandListBase& RHICmdList)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshBufferSetProxy::RefreshRayTracingGeometryInPlace);

		// Full build rather than a refit: needs no bAllowUpdate (so other meshes keep their build flags)
		// and no scratch buffer. LastRayTracingSignature stays valid since no field it captures changed.
		if (RayTracingGeometry.IsValid()
			&& RayTracingGeometry->IsValid()
			&& RayTracingGeometry->GetRHI() != nullptr
			&& IsRayTracingEnabled())
		{
			// The manager asserts on a second pending request; a pending build will see these positions anyway.
			// Requested through the geometry, which records the request on itself: on UE 5.5 the manager
			// leaves that to the caller, and an unrecorded request fails the manager's check when it builds.
			// Immediate: a ray tracing build budget (r.RayTracing.Geometry.MaxBuiltPrimitivesPerFrame) defers other
			// requests to later frames, and 5.8 leaves a geometry with a pending build out of the ray tracing scene,
			// so a mesh edited every frame would never appear in it.
			if (!RayTracingGeometry->HasPendingBuildRequest())
			{
				RayTracingGeometry->SetRequiresBuild(true);
				RayTracingGeometry->RequestBuildIfNeeded(RHICmdList, ERTAccelerationStructureBuildPriority::Immediate);
			}
			++NumInPlaceRayTracingRefreshes;
		}
	}
#endif // RHI_RAYTRACING
}
