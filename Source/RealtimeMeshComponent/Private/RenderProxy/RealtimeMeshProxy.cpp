// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshProxy.h"

#include "RealtimeMeshComponentModule.h"
#include "Core/RealtimeMeshFuture.h"
#include "Data/RealtimeMeshShared.h"
#include "Mesh/RealtimeMeshNaniteResourcesInterface.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"

namespace RealtimeMesh
{
	FRealtimeMeshProxy::FRealtimeMeshProxy(const FRealtimeMeshContextRef& InContext)
		: Context(InContext)
		, ActiveLODMask(false, REALTIME_MESH_MAX_LODS)
		, ScreenPercentageNextLODMask(false, REALTIME_MESH_MAX_LODS)
		, ActiveStaticLODMask(false, REALTIME_MESH_MAX_LODS)
		, ActiveDynamicLODMask(false, REALTIME_MESH_MAX_LODS)
#if UE_ENABLE_DEBUG_DRAWING
		, CollisionTraceFlag(CTF_UseSimpleAndComplex)
#endif
	{
	}

	FRealtimeMeshProxy::~FRealtimeMeshProxy()
	{
		// Child RHI resources are released from here through the LOD/buffer set destructors.
		check(IsInRenderingThread());
	}

	ERHIFeatureLevel::Type FRealtimeMeshProxy::GetRHIFeatureLevel() const
	{
		// Max RHI level, not the scene's (not available here); wrong for a lower-feature-level scene.
		return GMaxRHIFeatureLevel;
	}

	TRange<float> FRealtimeMeshProxy::GetScreenSizeRangeForLOD(const FRealtimeMeshLODKey& LODKey) const
	{
		const int32 LODIndex = LODKey.Index();
		if (ScreenSizeRanges.IsValidIndex(LODIndex))
		{
			return ScreenSizeRanges[LODIndex];
		}
		return TRange<float>(0.0f, TNumericLimits<float>::Max());
	}

	float FRealtimeMeshProxy::GetLODScreenSize(const FRealtimeMeshLODKey& LODKey) const
	{
		const int32 LODIndex = LODKey.Index();
		return LODs.IsValidIndex(LODIndex) && LODs[LODIndex].IsValid() ? LODs[LODIndex]->GetScreenSize() : 0.0f;
	}

	int32 FRealtimeMeshProxy::GetLODForScreenRadiusSquared(float ScreenRadiusSquared, int32 MinLOD) const
	{
		int32 FirstEligible = INDEX_NONE;
		for (int32 Position = ActiveLODIndices.Num() - 1; Position >= 0; --Position)
		{
			const int32 LODIndex = ActiveLODIndices[Position];
			if (LODIndex < MinLOD)
			{
				break;
			}
			if (FMath::Square(GetLODScreenSize(LODIndex) * 0.5f) > ScreenRadiusSquared)
			{
				return LODIndex;
			}
			FirstEligible = LODIndex;
		}
		if (FirstEligible == INDEX_NONE && ActiveLODIndices.Num() > 0)
		{
			return ActiveLODIndices.Last();
		}
		return FirstEligible;
	}

	void FRealtimeMeshProxy::SetNaniteResources_RT(FRealtimeMeshNaniteResourcesPtr&& InNaniteResources)
	{
		check(IsInRenderingThread());

		if (InNaniteResources.IsValid())
		{
			UE_LOG(LogRealtimeMesh, Verbose, TEXT("SetNaniteResources_RT: Setting new Nanite resources (HasValidData: %s)"),
				InNaniteResources->HasValidData() ? TEXT("true") : TEXT("false"));

			if (!InNaniteResources->HasValidData())
			{
				UE_LOG(LogRealtimeMesh, Warning, TEXT("SetNaniteResources_RT: Incoming Nanite resources have no valid data"));
			}

			// Shared across proxy versions; the deleter destroys the resources once the last reference drops.
			NaniteResources = MakeShareable(InNaniteResources.Release(), [](FRealtimeMeshNaniteResources* Resources)
			{
				if (Resources)
				{
					UE_LOG(LogRealtimeMesh, VeryVerbose, TEXT("Shared Nanite resources deleter called"));
					FRealtimeMeshNaniteResourcesDeleter::Destroy(Resources);
				}
			});
		}
		else
		{
			UE_LOG(LogRealtimeMesh, Verbose, TEXT("SetNaniteResources_RT: Clearing Nanite resources"));
			NaniteResources.Reset();
		}
		SetHasNaniteData_GT(NaniteResources.IsValid() && NaniteResources->HasValidData());
	}

	void FRealtimeMeshProxy::SetNaniteResources_RT(const TSharedPtr<FRealtimeMeshNaniteResources>& InNaniteResources)
	{
		check(IsInRenderingThread());

		// Already registered and wrapped with its deleter, so just share it.
		NaniteResources = InNaniteResources;
		SetHasNaniteData_GT(NaniteResources.IsValid() && NaniteResources->HasValidData());
	}

	void FRealtimeMeshProxy::ClearNaniteResources_RT()
	{
		NaniteResources.Reset();
		SetHasNaniteData_GT(false);
	}

	void FRealtimeMeshProxy::SetDistanceField(FRealtimeMeshDistanceField&& InDistanceField)
	{
		check(IsInRenderingThread());

		DistanceField = MakeShared<const FDistanceFieldVolumeData>(InDistanceField.MoveToRenderingData());
	}

	void FRealtimeMeshProxy::SetDistanceField(const TSharedRef<const FRealtimeMeshDistanceField>& InDistanceField)
	{
		check(IsInRenderingThread());

		// Copy, not move: the snapshot is shared.
		DistanceField = MakeShared<const FDistanceFieldVolumeData>(InDistanceField->CreateRenderingData());
	}

	void FRealtimeMeshProxy::SetCardRepresentation(FRealtimeMeshCardRepresentation&& InCardRepresentation)
	{
		check(IsInRenderingThread());

		CardRepresentation = MakeShared<const FCardRepresentationData>(InCardRepresentation.MoveToRenderingData());
	}

	void FRealtimeMeshProxy::SetCardRepresentation(const TSharedRef<const FRealtimeMeshCardRepresentation>& InCardRepresentation)
	{
		check(IsInRenderingThread());

		// Copy, not move: the snapshot is shared.
		CardRepresentation = MakeShared<const FCardRepresentationData>(InCardRepresentation->CreateRenderingData());
	}

	FRealtimeMeshLODProxyConstPtr FRealtimeMeshProxy::GetLOD(FRealtimeMeshLODKey LODKey) const
	{
		return LODs.IsValidIndex(LODKey) ? LODs[LODKey].ToSharedPtrConst() : FRealtimeMeshLODProxyConstPtr();
	}

	FRealtimeMeshLODProxy* FRealtimeMeshProxy::FindWorkspaceLOD(FRealtimeMeshLODKey LODKey)
	{
		if (!LODs.IsValidIndex(LODKey))
		{
			return nullptr;
		}
		TCowPtr<FRealtimeMeshLODProxy>& Slot = LODs[LODKey];
		if (!Slot.IsValid())
		{
			return nullptr;
		}
		// Write() copies the LOD if it's still shared with a published version.
		FRealtimeMeshLODProxy& LOD = Slot.Write();
		TouchedLODIndices.Add(LODKey.Index());
		return &LOD;
	}

	FRealtimeMeshBufferSetProxy* FRealtimeMeshProxy::FindUniqueBufferSetForInPlace(const FRealtimeMeshBufferSetKey& BufferSetKey)
	{
		const FRealtimeMeshLODKey LODKey = BufferSetKey.LOD();
		if (!LODs.IsValidIndex(LODKey))
		{
			return nullptr;
		}

		TCowPtr<FRealtimeMeshLODProxy>& Slot = LODs[LODKey];

		// A shared LOD means its buffer sets are shared too; an in-place write would corrupt that snapshot.
		if (!Slot.IsValid() || !Slot.IsUnique())
		{
			return nullptr;
		}

		// GetUniqueUnchecked, not Write(): a game-thread reference appearing after IsUnique() must not
		// trigger a copy-and-rebind of this published slot.
		return Slot.GetUniqueUnchecked()->FindUniqueBufferSetForInPlace(BufferSetKey);
	}

	void FRealtimeMeshProxy::AddLODIfNotExists(const FRealtimeMeshLODKey& LODKey)
	{
		check(IsInRenderingThread());

		if (!LODs.IsValidIndex(LODKey))
		{
			LODs.SetNum(LODKey.Index() + 1);
		}
		else if (LODs[LODKey].IsValid())
		{
			return;
		}

		LODs[LODKey] = TCowPtr<FRealtimeMeshLODProxy>(Context->CreateLODProxy(LODKey));
		TouchedLODIndices.Add(LODKey.Index());
	}

	void FRealtimeMeshProxy::RemoveLOD(const FRealtimeMeshLODKey& LODKey)
	{
		check(IsInRenderingThread());

		if (LODs.IsValidIndex(LODKey))
		{
			LODs[LODKey].Reset();

			for (int32 Index = LODs.Num() - 1; Index >= 0; Index--)
			{
				if (!LODs[Index].IsValid())
				{
					LODs.SetNum(Index);
				}
				else
				{
					break;
				}
			}

			// Drop only the trimmed indices: LODs edited earlier in the batch still need their cached state updated.
			const int32 NumLODs = LODs.Num();
			for (auto It = TouchedLODIndices.CreateIterator(); It; ++It)
			{
				if (*It >= NumLODs)
				{
					It.RemoveCurrent();
				}
			}
		}
	}

#if UE_ENABLE_DEBUG_DRAWING
	void FRealtimeMeshProxy::SetCollisionRenderData(const FKAggregateGeom& InAggGeom, ECollisionTraceFlag InCollisionTraceFlag, const FCollisionResponseContainer& InCollisionResponse)
	{
		bHasCollisionData = true;
		CachedAggGeom = InAggGeom;
		CollisionTraceFlag = InCollisionTraceFlag;
		CollisionResponse = InCollisionResponse;
	}
#endif

	void FRealtimeMeshProxy::UpdateCachedState(FRHICommandListBase& RHICmdList)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshProxy::UpdateCachedState);

		// Untouched LODs keep the cached state they were cloned with.
		for (const int32 LODIndex : TouchedLODIndices)
		{
			if (LODs.IsValidIndex(LODIndex) && LODs[LODIndex].IsValid())
			{
				// Touched slots are already draft-private, so Write() doesn't copy.
				LODs[LODIndex].Write().UpdateCachedState(RHICmdList);
			}
		}

		DrawMask = FRealtimeMeshDrawMask();
		ActiveLODMask = FRealtimeMeshLODMask(false, REALTIME_MESH_MAX_LODS);
		ScreenPercentageNextLODMask = FRealtimeMeshLODMask(false, REALTIME_MESH_MAX_LODS);
		ActiveStaticLODMask = FRealtimeMeshLODMask(false, REALTIME_MESH_MAX_LODS);
		ActiveDynamicLODMask = FRealtimeMeshLODMask(false, REALTIME_MESH_MAX_LODS);

		for (int32 LODIndex = 0; LODIndex < LODs.Num(); LODIndex++)
		{
			if (!LODs[LODIndex].IsValid())
			{
				continue;
			}
			const FRealtimeMeshLODProxy& LOD = LODs[LODIndex].Read();

			const auto LODDrawMask = LOD.GetDrawMask();
			DrawMask |= LODDrawMask;

			if (LODDrawMask.HasAnyFlags())
			{
				ActiveLODMask[LODIndex] = true;
				ScreenPercentageNextLODMask[REALTIME_MESH_MAX_LOD_INDEX - LODIndex] = true;
				ActiveStaticLODMask[LODIndex] = LODDrawMask.DrawsStaticBatches();
				ActiveDynamicLODMask[LODIndex] = LODDrawMask.DrawsDynamicBatches();
			}
		}

		check(!DrawMask.HasAnyFlags() || ActiveLODMask.CountSetBits() > 0);

		ActiveLODIndices.Reset();
		ActiveStaticLODIndices.Reset();
		ActiveDynamicLODIndices.Reset();
		for (TConstSetBitIterator<TFixedAllocator<1>> It(ActiveLODMask); It; ++It)
		{
			if (LODs.IsValidIndex(It.GetIndex()) && LODs[It.GetIndex()].IsValid())
			{
				ActiveLODIndices.Add(It.GetIndex());
			}
		}
		for (TConstSetBitIterator<TFixedAllocator<1>> It(ActiveStaticLODMask); It; ++It)
		{
			if (LODs.IsValidIndex(It.GetIndex()) && LODs[It.GetIndex()].IsValid())
			{
				ActiveStaticLODIndices.Add(It.GetIndex());
			}
		}
		for (TConstSetBitIterator<TFixedAllocator<1>> It(ActiveDynamicLODMask); It; ++It)
		{
			if (LODs.IsValidIndex(It.GetIndex()) && LODs[It.GetIndex()].IsValid())
			{
				ActiveDynamicLODIndices.Add(It.GetIndex());
			}
		}

		// The engine's batch Min/MaxScreenSize convention, which GPU instance culling picks each instance's LOD
		// with: a LOD draws from the next active LOD's screen size up to its own; the first active LOD is unbounded.
		ScreenSizeRanges.Init(TRange<float>(0.0f, TNumericLimits<float>::Max()), LODs.Num());
		for (int32 Position = 0; Position < ActiveLODIndices.Num(); Position++)
		{
			const int32 LODIndex = ActiveLODIndices[Position];
			const float MaxScreenSize = Position == 0 ? TNumericLimits<float>::Max() : GetLODScreenSize(LODIndex);
			const float MinScreenSize = Position + 1 < ActiveLODIndices.Num() ? GetLODScreenSize(ActiveLODIndices[Position + 1]) : 0.0f;
			ScreenSizeRanges[LODIndex] = TRange<float>(MinScreenSize, MaxScreenSize);
		}

		TouchedLODIndices.Reset();
	}

	void FRealtimeMeshProxy::Reset()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshProxy::Reset);

		LODs.Empty();
		TouchedLODIndices.Reset();

		NaniteResources.Reset();
		SetHasNaniteData_GT(false);
		DistanceField.Reset();
		CardRepresentation.Reset();
		DrawMask = FRealtimeMeshDrawMask();
		ActiveLODMask.SetRange(0, REALTIME_MESH_MAX_LODS, false);
		ScreenPercentageNextLODMask.SetRange(0, REALTIME_MESH_MAX_LODS, false);
		ActiveStaticLODMask.SetRange(0, REALTIME_MESH_MAX_LODS, false);
		ActiveDynamicLODMask.SetRange(0, REALTIME_MESH_MAX_LODS, false);
		ActiveLODIndices.Reset();
		ActiveStaticLODIndices.Reset();
		ActiveDynamicLODIndices.Reset();
		ScreenSizeRanges.Reset();
	}

	TSharedRef<FRealtimeMeshProxy> FRealtimeMeshProxy::Clone() const
	{
		const TSharedRef<FRealtimeMeshProxy> Cloned = MakeShareable(new FRealtimeMeshProxy(Context), FRealtimeMeshRenderThreadDeleter<FRealtimeMeshProxy>());
		Cloned->VersionNumber = VersionNumber + 1;
		Cloned->LODs = LODs;
		Cloned->DrawMask = DrawMask;
		Cloned->ActiveLODMask = ActiveLODMask;
		Cloned->ScreenPercentageNextLODMask = ScreenPercentageNextLODMask;
		Cloned->ActiveStaticLODMask = ActiveStaticLODMask;
		Cloned->ActiveDynamicLODMask = ActiveDynamicLODMask;
		Cloned->ActiveLODIndices = ActiveLODIndices;
		Cloned->ActiveStaticLODIndices = ActiveStaticLODIndices;
		Cloned->ActiveDynamicLODIndices = ActiveDynamicLODIndices;
		Cloned->ScreenSizeRanges = ScreenSizeRanges;
		Cloned->DistanceField = DistanceField;
		Cloned->CardRepresentation = CardRepresentation;
		Cloned->NaniteResources = NaniteResources;
		Cloned->bHasNaniteData.store(bHasNaniteData.load(std::memory_order_relaxed), std::memory_order_relaxed);
#if UE_ENABLE_DEBUG_DRAWING
		Cloned->bHasCollisionData = bHasCollisionData;
		Cloned->CollisionTraceFlag = CollisionTraceFlag;
		Cloned->CollisionResponse = CollisionResponse;
		Cloned->CachedAggGeom = CachedAggGeom;
#endif
		// TouchedLODIndices intentionally left empty.
		return Cloned;
	}
}
