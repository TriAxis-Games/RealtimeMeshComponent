// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshStaticRayTracing.h"

#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"
#include "RenderingThread.h"
#include "UObject/UObjectIterator.h"
#include "RealtimeMeshComponent.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"
#if RHI_RAYTRACING
#include "RayTracingGeometry.h"
#include "RayTracingGeometryManagerInterface.h"
#endif

namespace RealtimeMesh
{
	void RecreateSceneProxiesForRayTracingPath(IConsoleVariable*)
	{
		if (!IsInGameThread())
		{
			return;
		}
		for (TObjectIterator<URealtimeMeshComponent> It; It; ++It)
		{
			if (It->IsRenderStateCreated())
			{
				It->MarkRenderStateDirty();
			}
		}
	}

	namespace
	{
		TAutoConsoleVariable<int32> CVarStaticRayTracing(
			TEXT("r.RealtimeMesh.RayTracing.Static"),
			1,
			TEXT("Let the scene cache the ray tracing instances of Realtime Meshes that can be ray traced statically (one Static, not CPU- or compute-writable buffer set per LOD), instead of submitting them every frame. 0: every Realtime Mesh submits dynamic ray tracing instances every frame."),
			FConsoleVariableDelegate::CreateStatic(&RecreateSceneProxiesForRayTracingPath),
			ECVF_RenderThreadSafe);

		TAutoConsoleVariable<int32> CVarStaticRayTracingSettleFrames(
			TEXT("r.RealtimeMesh.RayTracing.StaticSettleFrames"),
			0,
			TEXT("Engine frames a mesh's ray tracing geometry has to stay the same, after an update replaced it, before its scene proxies are ray traced statically again; until then they're recreated on dynamic ray tracing instances. A static scene proxy is recreated when its geometry changes, which costs about what the update costs a dynamic one, so 0 (the default) keeps meshes static through their edits. Raise it if recreating a mesh's components costs more than that in a project."),
			ECVF_RenderThreadSafe);

		TAutoConsoleVariable<int32> CVarStaticRayTracingRecreatesPerFrame(
			TEXT("r.RealtimeMesh.RayTracing.StaticRecreatesPerFrame"),
			32,
			TEXT("Dynamic scene proxies recreated as static at most per engine frame once they can be: their mesh's ray tracing geometry has settled (r.RealtimeMesh.RayTracing.StaticSettleFrames above 0), or the version they draw became one that can be ray traced statically. The rest wait for later frames. It doesn't bound the recreates that geometry edits of static meshes cause. 0 or less: no limit."),
			ECVF_RenderThreadSafe);
	}

	const TCHAR* LexToString(ERealtimeMeshStaticRayTracing Value)
	{
		switch (Value)
		{
		case ERealtimeMeshStaticRayTracing::Static: return TEXT("Static");
		case ERealtimeMeshStaticRayTracing::NoLODs: return TEXT("NoLODs");
		case ERealtimeMeshStaticRayTracing::LODGap: return TEXT("LODGap");
		case ERealtimeMeshStaticRayTracing::LODWithoutRayTracing: return TEXT("LODWithoutRayTracing");
		case ERealtimeMeshStaticRayTracing::SeveralBufferSets: return TEXT("SeveralBufferSets");
		case ERealtimeMeshStaticRayTracing::DynamicBufferSet: return TEXT("DynamicBufferSet");
		case ERealtimeMeshStaticRayTracing::WritableBufferSet: return TEXT("WritableBufferSet");
		case ERealtimeMeshStaticRayTracing::OtherStaticSections: return TEXT("OtherStaticSections");
		case ERealtimeMeshStaticRayTracing::NoGeometry: return TEXT("NoGeometry");
		case ERealtimeMeshStaticRayTracing::SegmentGaps: return TEXT("SegmentGaps");
		case ERealtimeMeshStaticRayTracing::GeometryGroup: return TEXT("GeometryGroup");
		}
		return TEXT("Unknown");
	}

	const TCHAR* LexToString(ERealtimeMeshRayTracingPath Value)
	{
		switch (Value)
		{
		case ERealtimeMeshRayTracingPath::Dynamic: return TEXT("Dynamic");
		case ERealtimeMeshRayTracingPath::DynamicUntilSettled: return TEXT("DynamicUntilSettled");
		case ERealtimeMeshRayTracingPath::Static: return TEXT("Static");
		}
		return TEXT("Unknown");
	}

	ERealtimeMeshStaticRayTracing EvaluateStaticRayTracing(TConstArrayView<FRealtimeMeshStaticRayTracingLOD> LODs, bool bMaterialsFromStaticBatches)
	{
		if (LODs.IsEmpty())
		{
			return ERealtimeMeshStaticRayTracing::NoLODs;
		}
		for (int32 Position = 0; Position < LODs.Num(); ++Position)
		{
			const FRealtimeMeshStaticRayTracingLOD& LOD = LODs[Position];
			if (LOD.LODIndex != Position)
			{
				return ERealtimeMeshStaticRayTracing::LODGap;
			}
			if (LOD.NumRayTracedBufferSets == 0)
			{
				return ERealtimeMeshStaticRayTracing::LODWithoutRayTracing;
			}
			if (LOD.NumRayTracedBufferSets > 1)
			{
				return ERealtimeMeshStaticRayTracing::SeveralBufferSets;
			}
			if (LOD.DrawType != ERealtimeMeshSectionDrawType::Static)
			{
				return ERealtimeMeshStaticRayTracing::DynamicBufferSet;
			}
			if (LOD.bWritable)
			{
				return ERealtimeMeshStaticRayTracing::WritableBufferSet;
			}
			if (bMaterialsFromStaticBatches && LOD.bOtherStaticMainPassSections)
			{
				return ERealtimeMeshStaticRayTracing::OtherStaticSections;
			}
			if (!LOD.bHasGeometry)
			{
				return ERealtimeMeshStaticRayTracing::NoGeometry;
			}
			// The scene sizes the shader binding table from the segments and writes a record per mesh command.
			if (bMaterialsFromStaticBatches && LOD.bSegmentGaps)
			{
				return ERealtimeMeshStaticRayTracing::SegmentGaps;
			}
			if (!LOD.bGeometryGrouped)
			{
				return ERealtimeMeshStaticRayTracing::GeometryGroup;
			}
		}
		return ERealtimeMeshStaticRayTracing::Static;
	}

	FRealtimeMeshStaticRayTracingPlan PlanStaticRayTracing(const FRealtimeMeshProxy& Version)
	{
		FRealtimeMeshStaticRayTracingPlan Plan;
#if RHI_RAYTRACING
		TArray<FRealtimeMeshStaticRayTracingLOD, TInlineAllocator<REALTIME_MESH_MAX_LODS>> LODs;
		TArray<const FRayTracingGeometry*, TInlineAllocator<REALTIME_MESH_MAX_LODS>> Geometries;
		for (const int32 LODIndex : Version.GetActiveLODIndices())
		{
			FRealtimeMeshStaticRayTracingLOD& Desc = LODs.AddDefaulted_GetRef();
			Desc.LODIndex = LODIndex;
			const FRealtimeMeshLODProxy* LOD = Version.GetLODs()[LODIndex].Get();
			const auto& BufferSets = LOD->GetBufferSets();
			const auto& Sections = LOD->GetSections();

			// The entries are grouped by buffer set.
			int32 RayTracedBufferSet = INDEX_NONE;
			for (const FRealtimeMeshRenderEntry& Entry : LOD->GetAllRenderEntries())
			{
				if (Entry.BufferSetIndex != RayTracedBufferSet && Sections[Entry.SectionIndex]->GetDrawMask().ShouldRenderMainPass()
					&& BufferSets[Entry.BufferSetIndex]->GetConfig().bGenerateRayTracingGeometry)
				{
					RayTracedBufferSet = Entry.BufferSetIndex;
					++Desc.NumRayTracedBufferSets;
				}
			}
			if (Desc.NumRayTracedBufferSets != 1)
			{
				Geometries.Add(nullptr);
				continue;
			}

			const FRealtimeMeshBufferSetProxy& BufferSet = *BufferSets[RayTracedBufferSet];
			const FRealtimeMeshBufferSetConfig& Config = BufferSet.GetConfig();
			Desc.DrawType = Config.DrawType;
			Desc.bWritable = Config.IsCPUWritable() || Config.bComputeWritable;
			for (const FRealtimeMeshRenderEntry& Entry : LOD->GetStaticRenderEntries())
			{
				Desc.bOtherStaticMainPassSections |= Entry.BufferSetIndex != RayTracedBufferSet && Sections[Entry.SectionIndex]->GetDrawMask().ShouldRenderMainPass();
			}

			const FRayTracingGeometry* Geometry = BufferSet.GetRayTracingGeometry();
			const FRealtimeMeshRayTracingSectionLayout Layout = BufferSet.GetRayTracingBuildSignature().GetLayout();
			const TArray<FRealtimeMeshRenderEntry>& RayTracingEntries = LOD->GetRayTracingRenderEntries();
			bool bEntriesFromBufferSet = RayTracingEntries.Num() > 0;
			for (const FRealtimeMeshRenderEntry& Entry : RayTracingEntries)
			{
				bEntriesFromBufferSet &= Entry.BufferSetIndex == RayTracedBufferSet;
			}
			Desc.bHasGeometry = Geometry && BufferSet.GetDrawMask().ShouldRenderInRayTracing() && bEntriesFromBufferSet && Layout.SectionSegments.Num() == RayTracingEntries.Num();
			Desc.bSegmentGaps = Layout.SegmentEnabled.Contains(false);
			if (Geometry)
			{
				const bool bSameGroupAsLOD0 = Geometries.IsEmpty() || (Geometries[0] && Geometries[0]->GroupHandle == Geometry->GroupHandle);
				Desc.bGeometryGrouped = !IsNullRayTracingGeometryGroup(Geometry->GroupHandle) && Geometry->LODIndex == LODIndex && bSameGroupAsLOD0;
			}
			Geometries.Add(Desc.bHasGeometry ? Geometry : nullptr);
		}

		Plan.Result = EvaluateStaticRayTracing(LODs, RMC_ENGINE_STATIC_RAY_TRACING_FROM_STATIC_BATCHES);
		if (Plan.IsStatic())
		{
			Plan.Geometries = MoveTemp(Geometries);
			Plan.Group = Plan.Geometries[0]->GroupHandle;
		}
#else
		Plan.Result = ERealtimeMeshStaticRayTracing::NoGeometry;
#endif
		return Plan;
	}

	bool KeepsStaticRayTracing(TConstArrayView<const FRayTracingGeometry*> CachedGeometries, const FRealtimeMeshStaticRayTracingPlan& Next)
	{
		// The geometries decide the group, the segments and, with the static path unchanged, the materials.
		if (!Next.IsStatic() || CachedGeometries.Num() != Next.Geometries.Num())
		{
			return false;
		}
		for (int32 LODIndex = 0; LODIndex < CachedGeometries.Num(); ++LODIndex)
		{
			if (CachedGeometries[LODIndex] != Next.Geometries[LODIndex])
			{
				return false;
			}
		}
		return true;
	}

	ERealtimeMeshRayTracingPath ChooseRayTracingPath(const FRealtimeMeshRayTracingPathInputs& Inputs)
	{
		if (!Inputs.bStaticEnabled || !Inputs.bRayTracingEnabled || Inputs.Plan != ERealtimeMeshStaticRayTracing::Static)
		{
			return ERealtimeMeshRayTracingPath::Dynamic;
		}
		return Inputs.FramesSinceGeometryChange >= Inputs.SettleFrames ? ERealtimeMeshRayTracingPath::Static : ERealtimeMeshRayTracingPath::DynamicUntilSettled;
	}

	FString DescribeRayTracingPath(const FRealtimeMeshRayTracingPathState& State, const FRealtimeMeshRayTracingPathInputs& Inputs)
	{
		if (State.bStatic)
		{
			// Ray tracing turned off after it was made: nothing traces it, and it stays static until it's recreated.
			return Inputs.bRayTracingEnabled ? TEXT("static") : TEXT("static, not traced: ray tracing is off or r.RayTracing.Geometry.RealtimeMeshes is 0");
		}
		if (!State.bEnabledByCreator)
		{
			return TEXT("dynamic: not enabled by its creator (EnableStaticRayTracing)");
		}
		if (!Inputs.bStaticEnabled)
		{
			return TEXT("dynamic: r.RealtimeMesh.RayTracing.Static is 0");
		}
		if (!Inputs.bRayTracingEnabled)
		{
			return TEXT("dynamic: ray tracing is off or r.RayTracing.Geometry.RealtimeMeshes is 0");
		}
		if (Inputs.Plan != ERealtimeMeshStaticRayTracing::Static)
		{
			return FString::Printf(TEXT("dynamic: %s"), LexToString(Inputs.Plan));
		}
		if (State.bRecreateRequested)
		{
			return TEXT("dynamic: settled, recreate requested");
		}
		if (!State.bWaitsToBecomeStatic)
		{
			return TEXT("dynamic: the version it draws could be static, but it was made while it couldn't be and won't ask to be recreated; recreating the component makes it static");
		}
		if (Inputs.FramesSinceGeometryChange < Inputs.SettleFrames)
		{
			return FString::Printf(TEXT("dynamic: settling (%llu of %llu frames)"), Inputs.FramesSinceGeometryChange, Inputs.SettleFrames);
		}
		return TEXT("dynamic: settled, asks to be recreated at the end of a frame (at most r.RealtimeMesh.RayTracing.StaticRecreatesPerFrame per frame)");
	}

	bool IsStaticRayTracingEnabled()
	{
		return CVarStaticRayTracing.GetValueOnAnyThread() != 0;
	}

	uint64 GetStaticRayTracingSettleFrames()
	{
		return static_cast<uint64>(FMath::Max(CVarStaticRayTracingSettleFrames.GetValueOnAnyThread(), 0));
	}

	int32 GetStaticRayTracingRecreatesPerFrame()
	{
		return CVarStaticRayTracingRecreatesPerFrame.GetValueOnAnyThread();
	}

	namespace
	{
		std::atomic<uint64> GStaticRayTracingSettleClock = 0;
	}

	uint64 GetStaticRayTracingSettleClock()
	{
		return GStaticRayTracingSettleClock.load(std::memory_order_relaxed);
	}

	void AdvanceStaticRayTracingSettleClock()
	{
		check(IsInRenderingThread());
		GStaticRayTracingSettleClock.fetch_add(1, std::memory_order_relaxed);
	}

	namespace
	{
		// The ray tracing geometry of every buffer set the version ray traces, in LOD and buffer set order.
		void GetRayTracedGeometries(const FRealtimeMeshProxy& Version, TArray<const void*, TInlineAllocator<REALTIME_MESH_MAX_LODS>>& OutGeometries)
		{
#if RHI_RAYTRACING
			for (const int32 LODIndex : Version.GetActiveLODIndices())
			{
				const FRealtimeMeshLODProxy* LOD = Version.GetLODs()[LODIndex].Get();
				int32 Previous = INDEX_NONE;
				for (const FRealtimeMeshRenderEntry& Entry : LOD->GetRayTracingRenderEntries())
				{
					if (Entry.BufferSetIndex != Previous)
					{
						OutGeometries.Add(LOD->GetBufferSets()[Entry.BufferSetIndex]->GetRayTracingGeometry());
						Previous = Entry.BufferSetIndex;
					}
				}
			}
#endif
		}
	}

#if RHI_RAYTRACING
	namespace
	{
		// The group stays registered while a geometry or scene proxy in it holds a reference. The manager changes its group
		// registry on the render thread, as the engine releases its meshes' groups there.
		void ReleaseGeometryGroup(FRealtimeMeshRayTracingGeometryGroup Group)
		{
			auto Release = [Group]()
			{
				if (GRayTracingGeometryManager)
				{
					GRayTracingGeometryManager->ReleaseRayTracingGeometryGroup(Group);
				}
			};
			if (IsInRenderingThread())
			{
				Release();
			}
			else
			{
				ENQUEUE_RENDER_COMMAND(RMC_ReleaseRayTracingGeometryGroup)([Release](FRHICommandListImmediate&) { Release(); });
			}
		}
	}
#endif

	FRealtimeMeshRayTracingState::~FRealtimeMeshRayTracingState()
	{
#if RHI_RAYTRACING
		if (!IsNullRayTracingGeometryGroup(CurrentGroup))
		{
			ReleaseGeometryGroup(CurrentGroup);
		}
#endif
	}

	bool FRealtimeMeshRayTracingState::ReplacesGeometry(TConstArrayView<const void*> Before, TConstArrayView<const void*> After)
	{
		if (Before.IsEmpty() || Before.Num() != After.Num())
		{
			return !Before.IsEmpty();
		}
		for (int32 Index = 0; Index < Before.Num(); ++Index)
		{
			if (Before[Index] != After[Index])
			{
				return true;
			}
		}
		return false;
	}

	void FRealtimeMeshRayTracingState::OnVersionPublished(const FRealtimeMeshProxy& Previous, const FRealtimeMeshProxy& Next, uint64 Frame)
	{
		TArray<const void*, TInlineAllocator<REALTIME_MESH_MAX_LODS>> Before;
		GetRayTracedGeometries(Previous, Before);
		if (Before.IsEmpty())
		{
			return;
		}
		TArray<const void*, TInlineAllocator<REALTIME_MESH_MAX_LODS>> After;
		GetRayTracedGeometries(Next, After);
		if (ReplacesGeometry(Before, After))
		{
			NoteGeometryReplaced(Frame);
		}
	}

	void FRealtimeMeshRayTracingState::NoteGeometryReplaced(uint64 Frame)
	{
		LastGeometryChange.store(Frame + 1, std::memory_order_relaxed);
	}

	uint64 FRealtimeMeshRayTracingState::GetFramesSinceGeometryChange(uint64 Frame) const
	{
		const uint64 Last = LastGeometryChange.load(std::memory_order_relaxed);
		if (Last == 0)
		{
			return MAX_uint64;
		}
		return Frame + 1 > Last ? Frame + 1 - Last : 0;
	}

#if RHI_RAYTRACING
	FRealtimeMeshRayTracingGeometryGroup FRealtimeMeshRayTracingState::AcquireGeometryGroup(int32 LODIndex)
	{
		check(IsInRenderingThread());
		check(LODIndex >= 0 && LODIndex < REALTIME_MESH_MAX_LODS);
		check(GRayTracingGeometryManager);
		FScopeLock Lock(&GroupLock);
		const uint32 LODBit = 1u << LODIndex;
		if (IsNullRayTracingGeometryGroup(CurrentGroup) || (UsedGroupLODs & LODBit) != 0)
		{
			if (!IsNullRayTracingGeometryGroup(CurrentGroup))
			{
				ReleaseGeometryGroup(CurrentGroup);
			}
			// Room for every LOD a mesh can have. Only the last one counts as always resident
			// (r.RayTracing.NumAlwaysResidentLODs), as in an engine mesh with that many LODs.
			CurrentGroup = GRayTracingGeometryManager->RegisterRayTracingGeometryGroup(REALTIME_MESH_MAX_LODS);
			UsedGroupLODs = 0;
		}
		UsedGroupLODs |= LODBit;
		return CurrentGroup;
	}
#endif
}
