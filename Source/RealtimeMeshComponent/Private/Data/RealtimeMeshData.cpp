// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Data/RealtimeMeshData.h"
#include "RealtimeMeshLockChecks.h"

#include "RealtimeMesh.h"
#include "RealtimeMeshSceneViewExtension.h"
#include "RealtimeMeshSubsystem.h"
#include "Core/RealtimeMeshFuture.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshBufferSet.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "Mesh/RealtimeMeshNaniteResourcesInterface.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "Logging/MessageLog.h"
#include "RealtimeMeshUpdateDiagnostics.h"
#include "RenderProxy/RealtimeMeshVersionAdoption.h"

#define LOCTEXT_NAMESPACE "RealtimeMesh"

namespace RealtimeMesh
{
	// Runs Func on the owning UObject under a GC guard spanning the lookup, IsValid and the call;
	// returns DefaultValue if the mesh is invalid.
	namespace
	{
		template <typename ResultType, typename FunctionType>
		ResultType WithOwningMesh(const FRealtimeMeshContextRef& Context, ResultType DefaultValue, FunctionType&& Func)
		{
			FGCScopeGuard GCGuard;
			if (URealtimeMesh* Mesh = Context->GetOwningMesh(); IsValid(Mesh))
			{
				return Func(Mesh);
			}
			return DefaultValue;
		}

		template <typename FunctionType>
		void WithOwningMesh(const FRealtimeMeshContextRef& Context, FunctionType&& Func)
		{
			FGCScopeGuard GCGuard;
			if (URealtimeMesh* Mesh = Context->GetOwningMesh(); IsValid(Mesh))
			{
				Func(Mesh);
			}
		}
	}

	FRealtimeMesh::FRealtimeMesh(const FRealtimeMeshContextRef& InContext)
		: Context(InContext)
		, CollisionUpdateVersionCounter(0)
	{
	}

	FRealtimeMesh::~FRealtimeMesh()
	{
	}

	int32 FRealtimeMesh::GetNumLODs(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return LODs.Num();
	}

	FRealtimeMeshLODPtr FRealtimeMesh::GetLOD(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshLODKey LODKey) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return LODs.IsValidIndex(LODKey) ? LODs[LODKey] : FRealtimeMeshLODPtr();
	}

	FRealtimeMeshBufferSetPtr FRealtimeMesh::GetBufferSet(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshBufferSetKey BufferSetKey) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		if (const FRealtimeMeshLODPtr LOD = GetLOD(LockContext, BufferSetKey.LOD()))
		{
			return LOD->GetBufferSet(LockContext, BufferSetKey);
		}
		return nullptr;
	}

	FRealtimeMeshSectionPtr FRealtimeMesh::GetSection(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshSectionKey SectionKey) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		if (const FRealtimeMeshLODPtr LOD = GetLOD(LockContext, SectionKey.LOD()))
		{
			if (const FRealtimeMeshBufferSetPtr BufferSet = LOD->GetBufferSet(LockContext, SectionKey.BufferSet()))
			{
				return BufferSet->GetSection(LockContext, SectionKey);
			}
		}
		return nullptr;
	}

	TOptional<FBoxSphereBounds3f> FRealtimeMesh::GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Bounds.Get();
	}

	void FRealtimeMesh::CookCollision(FRealtimeMeshCollisionInfo& InCollisionData)
	{
		// Complex-as-simple drops the simple geometry in ApplyCollisionUpdate, so don't cook
		// convex hulls in that mode.
		TArray<int32> MeshesNeedingCook = InCollisionData.ComplexGeometry.GetMeshIDsNeedingCook();
		TArray<int32> ConvexObjectsNeedingCook;
		if (!InCollisionData.Configuration.bUseComplexAsSimpleCollision)
		{
			ConvexObjectsNeedingCook = InCollisionData.SimpleGeometry.GetMeshIDsNeedingCook();
		}
		const bool bNeedsCookAnything = MeshesNeedingCook.Num() > 0 || ConvexObjectsNeedingCook.Num() > 0;

		if (bNeedsCookAnything)
		{
			ParallelForTemplate(MeshesNeedingCook.Num() + ConvexObjectsNeedingCook.Num(), [&InCollisionData, &MeshesNeedingCook, &ConvexObjectsNeedingCook](int32 Index)
			{
				if (Index < MeshesNeedingCook.Num())
				{
					URealtimeMeshCollisionTools::CookComplexMesh(InCollisionData.ComplexGeometry.GetByIndex(MeshesNeedingCook[Index]));
				}
				else
				{
					URealtimeMeshCollisionTools::CookConvexHull(InCollisionData.SimpleGeometry.ConvexHulls.GetByIndex(ConvexObjectsNeedingCook[Index - MeshesNeedingCook.Num()]));
				}
			});
		}
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMesh::UpdateCollision(FRealtimeMeshCollisionInfo&& InCollisionData, int32 NewCollisionKey)
	{
		CookCollision(InCollisionData);

		return DoOnGameThread([ThisWeak = this->AsWeak(), CollisionData = MoveTemp(InCollisionData), NewCollisionKey]() mutable
		{
			check(IsInGameThread());
			Diagnostics::FScopedCollisionTimer GameThreadTimer(Diagnostics::ECollisionPhase::GameThread);

			auto Pinned = ThisWeak.Pin();

			if (!Pinned)
			{
				return ERealtimeMeshCollisionUpdateResult::Ignored;
			}

			URealtimeMesh* Mesh = Pinned->GetContext()->GetOwningMesh();
			if (!IsValid(Mesh) || Mesh->CurrentCollisionVersion >= NewCollisionKey)
			{
				return ERealtimeMeshCollisionUpdateResult::Ignored;
			}

			return Mesh->ApplyCollisionUpdate(MoveTemp(CollisionData), NewCollisionKey);
		});
	}

	void FRealtimeMesh::MarkForEndOfFrameUpdate() const
	{
		FRealtimeMeshEndOfFrameUpdateManager::Get().MarkComponentForUpdate(ConstCastWeakPtr<FRealtimeMesh>(this->AsWeak()));
	}

	void FRealtimeMesh::MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Bounds.ClearCachedValue();
		if (!Bounds.HasUserSetBounds())
		{
			UpdateContext.GetState().bNeedsBoundsUpdate = true;
		}
	}

	void FRealtimeMesh::InitializeLODs(FRealtimeMeshUpdateContext& UpdateContext, const TFixedLODArray<FRealtimeMeshLODConfig>& InLODConfigs)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (InLODConfigs.Num() == 0)
		{
			FMessageLog("RealtimeMesh").Error(LOCTEXT("RealtimeMeshLODCountError", "RealtimeMesh must have at least one LOD"));
			return;
		}

		// The old LODs' collision goes with them.
		UpdateContext.GetState().bNeedsCollisionUpdate = true;

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
			{
				Proxy.Reset();
			});
		}

		LODs.Empty(InLODConfigs.Num());
		for (int32 Index = 0; Index < InLODConfigs.Num(); Index++)
		{
			LODs.Add(CreateLOD(Index));

			if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
			{
				ProxyBuilder->AddMeshTask([LODIndex = Index](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
				{
					Proxy.AddLODIfNotExists(LODIndex);
				});
			}
			LODs[Index]->Initialize(UpdateContext, InLODConfigs[Index]);
		}
	}

	void FRealtimeMesh::AddLOD(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshLODConfig& LODConfig, FRealtimeMeshLODKey* OutLODKey)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (LODs.Num() >= REALTIME_MESH_MAX_LODS)
		{
			FMessageLog("RealtimeMesh").Error(FText::Format(LOCTEXT("RealtimeMeshLODCountMaxError", "RealtimeMesh must have at most {0} LODs"),
															FText::AsNumber(REALTIME_MESH_MAX_LODS)));
			if (OutLODKey)
			{
				*OutLODKey = FRealtimeMeshLODKey();
			}
			return;
		}

		const int32 NewLODIndex = LODs.Num();
		const auto NewLOD = CreateLOD(NewLODIndex);
		LODs.Add(NewLOD);

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([NewLODIndex](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
			{
				Proxy.AddLODIfNotExists(NewLODIndex);
			});
		}
		NewLOD->Initialize(UpdateContext, LODConfig);

		if (OutLODKey)
		{
			*OutLODKey = NewLODIndex;
		}
	}

	void FRealtimeMesh::RemoveTrailingLOD(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODKey* OutNewLastLODKey)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (LODs.Num() < 2)
		{
			FMessageLog("RealtimeMesh").Error(LOCTEXT("RealtimeMeshLODCountError", "RealtimeMesh must have at least one LOD"));
			if (OutNewLastLODKey)
			{
				*OutNewLastLODKey = FRealtimeMeshLODKey(LODs.Num() - 1);
			}
			return;
		}

		const int32 RemovedLODIndex = LODs.Num() - 1;
		LODs.RemoveAt(RemovedLODIndex);
		MarkBoundsDirtyIfNotOverridden(UpdateContext);

		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([RemovedLODIndex](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
			{
				Proxy.RemoveLOD(RemovedLODIndex);
			});
		}

		if (OutNewLastLODKey)
		{
			*OutNewLastLODKey = LODs.Num() - 1;
		}
	}

	void FRealtimeMesh::SetNaniteResources(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshNaniteResourcesPtr&& InNaniteResources)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			if (InNaniteResources.IsValid())
			{
				FGCScopeGuard GCGuard;
				InNaniteResources->InitResources(Context->GetOwningMesh());
			}

			// Null resources clear the proxy's.
			ProxyBuilder->AddMeshTask([NaniteResources = MoveTemp(InNaniteResources)](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy) mutable
			{
				Proxy.SetNaniteResources_RT(MoveTemp(NaniteResources));
			});
		}
	}

	void FRealtimeMesh::ClearNaniteResources(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy) mutable
			{
				Proxy.ClearNaniteResources_RT();
			});
		}
	}


	void FRealtimeMesh::SetDistanceField(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshDistanceField&& InDistanceField)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateContext.GetState().bDistanceFieldDirty = true;
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([DistanceField = MoveTemp(InDistanceField)](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy) mutable
			{
				Proxy.SetDistanceField(MoveTemp(DistanceField));
			});
		}
	}

	void FRealtimeMesh::ClearDistanceField(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateContext.GetState().bDistanceFieldDirty = true;
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy) mutable
			{
				Proxy.ClearDistanceFieldData();
			});
		}
	}

	void FRealtimeMesh::SetCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshCardRepresentation&& InCardRepresentation)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateContext.GetState().bCardRepresentationDirty = true;
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([CardRepresentation = MoveTemp(InCardRepresentation)](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy) mutable
			{
				Proxy.SetCardRepresentation(MoveTemp(CardRepresentation));
			});
		}
	}

	void FRealtimeMesh::ClearCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateContext.GetState().bCardRepresentationDirty = true;
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			ProxyBuilder->AddMeshTask([](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy) mutable
			{
				Proxy.ClearCardRepresentation();
			});
		}
	}

	void FRealtimeMesh::SetupMaterialSlot(FRealtimeMeshUpdateContext& UpdateContext, int32 MaterialSlot, FName SlotName, UMaterialInterface* InMaterial)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		WithOwningMesh(Context, [&](URealtimeMesh* Mesh)
		{
			Mesh->SetupMaterialSlot(MaterialSlot, SlotName, InMaterial);
		});
	}

	int32 FRealtimeMesh::GetMaterialIndex(const FRealtimeMeshLockContext& LockContext, FName MaterialSlotName) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<int32>(Context, INDEX_NONE, [&](URealtimeMesh* Mesh)
		{
			return Mesh->GetMaterialIndex(MaterialSlotName);
		});
	}

	FName FRealtimeMesh::GetMaterialSlotName(const FRealtimeMeshLockContext& LockContext, int32 Index) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<FName>(Context, NAME_None, [&](URealtimeMesh* Mesh)
		{
			return Mesh->GetMaterialSlotName(Index);
		});
	}

	bool FRealtimeMesh::IsMaterialSlotNameValid(const FRealtimeMeshLockContext& LockContext, FName MaterialSlotName) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<bool>(Context, false, [&](URealtimeMesh* Mesh)
		{
			return Mesh->IsMaterialSlotNameValid(MaterialSlotName);
		});
	}

	FRealtimeMeshMaterialSlot FRealtimeMesh::GetMaterialSlot(const FRealtimeMeshLockContext& LockContext, int32 SlotIndex) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<FRealtimeMeshMaterialSlot>(Context, FRealtimeMeshMaterialSlot(), [&](URealtimeMesh* Mesh)
		{
			return Mesh->GetMaterialSlot(SlotIndex);
		});
	}

	int32 FRealtimeMesh::GetNumMaterials(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<int32>(Context, 0, [&](URealtimeMesh* Mesh)
		{
			return Mesh->GetNumMaterials();
		});
	}

	TArray<FName> FRealtimeMesh::GetMaterialSlotNames(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<TArray<FName>>(Context, {}, [&](URealtimeMesh* Mesh)
		{
			return Mesh->GetMaterialSlotNames();
		});
	}

	TArray<FRealtimeMeshMaterialSlot> FRealtimeMesh::GetMaterialSlots(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<TArray<FRealtimeMeshMaterialSlot>>(Context, {}, [&](URealtimeMesh* Mesh)
		{
			return Mesh->GetMaterialSlots();
		});
	}

	UMaterialInterface* FRealtimeMesh::GetMaterial(const FRealtimeMeshLockContext& LockContext, int32 SlotIndex) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return WithOwningMesh<UMaterialInterface*>(Context, nullptr, [&](URealtimeMesh* Mesh)
		{
			return Mesh->GetMaterial(SlotIndex);
		});
	}

	bool FRealtimeMesh::HasRenderProxy(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		FScopeLock Lock(&RenderProxyLock);
		return RenderProxy.IsValid();
	}

	FRealtimeMeshProxyPtr FRealtimeMesh::GetRenderProxy(bool bCreateIfNotExists) const
	{
		{
			FScopeLock Lock(&RenderProxyLock);
			if (RenderProxy.IsValid() || !bCreateIfNotExists || !FApp::CanEverRender())
			{
				return RenderProxy;
			}
		}

		return CreateRenderProxy();
	}

	bool FRealtimeMesh::ApplyAndPublish_RenderThread(
		FRHICommandListBase& RHICmdList,
		TArray<FRealtimeMeshProxyUpdateBuilder::TaskFunctionType>& InTasks)
	{
		check(IsInRenderingThread());

		// The lock isn't held during clone/apply: render commands serialize, so batches can't
		// race here. It's only needed for the cross-thread publish swap.
		FRealtimeMeshProxyPtr Current;
		{
			FScopeLock Lock(&RenderProxyLock);
			Current = RenderProxy;
		}

		if (!Current.IsValid())
		{
			return false;
		}

		// The clone shares every LOD until a task copies-on-write along the path it touches.
		const TSharedRef<FRealtimeMeshProxy> Draft = Current->Clone();
		for (const auto& Task : InTasks)
		{
			Task(RHICmdList, *Draft);
		}
		Draft->UpdateCachedState(RHICmdList);

		{
			FScopeLock Lock(&RenderProxyLock);
			RenderProxy = Draft;
		}
		Diagnostics::CountUpdatePathEvent(Diagnostics::EUpdatePathEvent::VersionPublished);
		SceneProxyRegistry::OnVersionPublished(*this, *Current, Draft);

		return true;
	}

	ERealtimeMeshInPlaceApplyResult FRealtimeMesh::ApplyInPlace_RenderThread(
		FRHICommandListBase& RHICmdList,
		TArray<FRealtimeMeshInPlaceStreamUpdate>& InUpdates)
	{
		check(IsInRenderingThread());

		FRealtimeMeshProxyPtr Current;
		{
			FScopeLock Lock(&RenderProxyLock);
			Current = RenderProxy;
		}

		if (!Current.IsValid())
		{
			return ERealtimeMeshInPlaceApplyResult::NoProxy;
		}

		// All-or-nothing: if any target is shared or ineligible, nothing is mutated in place and
		// the whole batch takes the publish path.
		TArray<FRealtimeMeshBufferSetProxy*, TInlineAllocator<8>> Targets;
		Targets.Reserve(InUpdates.Num());
		bool bAllInPlace = true;
		for (const FRealtimeMeshInPlaceStreamUpdate& Update : InUpdates)
		{
			FRealtimeMeshBufferSetProxy* BufferSet = Current->FindUniqueBufferSetForInPlace(Update.BufferSetKey);
			if (!BufferSet || !BufferSet->CanUpdateStreamInPlace(Update.UpdateData, Update.ElementOffset, Update.NumElements))
			{
				bAllInPlace = false;
				break;
			}
			// Lumen captures the surface cache from static mesh batches and keeps it until the primitive is added
			// again, so a Static buffer set's geometry changes go through a publish, which recreates for cards.
			if (BufferSet->GetDrawType() == ERealtimeMeshSectionDrawType::Static && Current->HasCardRepresentation())
			{
				bAllInPlace = false;
				break;
			}
			Targets.Add(BufferSet);
		}

		if (bAllInPlace)
		{
			// Updates the version the live scene proxy holds directly.
			for (int32 Index = 0; Index < InUpdates.Num(); ++Index)
			{
				const FRealtimeMeshInPlaceStreamUpdate& Update = InUpdates[Index];
				Targets[Index]->UpdateStreamInPlace(RHICmdList, Update.UpdateData, Update.ElementOffset, Update.NumElements);
			}
			Diagnostics::CountUpdatePathEvent(Diagnostics::EUpdatePathEvent::InPlaceUpdateApplied);
			return ERealtimeMeshInPlaceApplyResult::AppliedInPlace;
		}

		// Fallback: clone, apply reallocating updates and publish.
		const TSharedRef<FRealtimeMeshProxy> Draft = Current->Clone();
		for (const FRealtimeMeshInPlaceStreamUpdate& Update : InUpdates)
		{
			if (FRealtimeMeshLODProxy* LOD = Draft->FindWorkspaceLOD(Update.BufferSetKey.LOD()))
			{
				if (FRealtimeMeshBufferSetProxy* BufferSet = LOD->FindMutableBufferSet(Update.BufferSetKey))
				{
					BufferSet->CreateOrUpdateStream(RHICmdList, Update.UpdateData);
				}
			}
		}
		Draft->UpdateCachedState(RHICmdList);

		{
			FScopeLock Lock(&RenderProxyLock);
			RenderProxy = Draft;
		}
		Diagnostics::CountUpdatePathEvent(Diagnostics::EUpdatePathEvent::VersionPublished);
		SceneProxyRegistry::OnVersionPublished(*this, *Current, Draft);

		return ERealtimeMeshInPlaceApplyResult::FellBackPublished;
	}

	void FRealtimeMesh::ResetInternal(FRealtimeMeshUpdateContext& UpdateContext, bool bRemoveRenderProxy)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);

		ClearNaniteResources(UpdateContext);
		
		bool bHadProxy;
		{
			FScopeLock Lock(&RenderProxyLock);
			bHadProxy = RenderProxy.IsValid();
			if (bHadProxy && bRemoveRenderProxy)
			{
				RenderProxy.Reset();
			}
		}
		if (bHadProxy && !bRemoveRenderProxy)
		{
			if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
			{
				ProxyBuilder->AddMeshTask([](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
				{
					Proxy.Reset();
				});
			}
		}

		Config = FRealtimeMeshConfig();
		LODs.Empty();
		Bounds.Reset();

		UpdateContext.GetState().bNeedsBoundsUpdate = true;
		UpdateContext.GetState().bNeedsCollisionUpdate = true;
		UpdateContext.GetState().bNeedsRenderProxyUpdate = true;
	}

	bool FRealtimeMesh::Serialize(FArchive& Ar, URealtimeMesh* Owner)
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());

		int32 NumLODs = LODs.Num();
		Ar << NumLODs;

		if (Ar.IsLoading())
		{
			LODs.Empty(NumLODs);
			for (int32 Index = 0; Index < NumLODs; Index++)
			{
				LODs.Add(CreateLOD(Index));
				LODs[Index]->Serialize(Ar);
			}
		}
		else
		{
			for (TFixedLODArray<FRealtimeMeshLODRef>::TConstIterator It(LODs); It; ++It)
			{
				(*It)->Serialize(Ar);
			}
		}

		Ar << Config;
		Ar << Bounds;

		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) < FRealtimeMeshVersion::CollisionUpdateFlowRestructure)
		{
			FRealtimeMeshSimpleGeometry SimpleGeom;
			FRealtimeMeshCollisionConfiguration CollisionConfig;
			Ar << SimpleGeom;
			Ar << CollisionConfig;
		}

		// Unlocked on purpose: at load time the proxy isn't yet reachable from other threads.
		if (Ar.IsLoading() && RenderProxy)
		{
			// ReSharper disable once CppExpressionWithoutSideEffects
			CreateRenderProxy(true);
		}

		return true;
	}

	void FRealtimeMesh::InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext) const
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			for (int32 Index = 0; Index < LODs.Num(); Index++)
			{
				ProxyBuilder->AddMeshTask([Index](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
				{
					Proxy.AddLODIfNotExists(Index);
				});
				LODs[Index]->InitializeProxy(UpdateContext);
			}
		}
	}

	void FRealtimeMesh::FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Only descend into LODs the update touched. Stream-only edits don't flag the bounds
		// tree, so check the stream trees too.
		FRealtimeMeshUpdateState& State = UpdateContext.GetState();
		for (const auto& LOD : LODs)
		{
			const FRealtimeMeshLODKey LODKey = LOD->GetKey(UpdateContext);
			if (State.BoundsDirtyTree.IsDirty(LODKey) || State.StreamRangeDirtyTree.IsDirty(LODKey) || State.StreamDirtyTree.HasAnyDirtyStreams(LODKey))
			{
				LOD->FinalizeUpdate(UpdateContext);
			}
		}

		if (UpdateContext.GetState().bNeedsBoundsUpdate && !Bounds.HasUserSetBounds())
		{
			const TOptional<FBoxSphereBounds3f> NewBounds = AccumulateBounds(LODs,
				[&UpdateContext](const FRealtimeMeshLODRef& LOD) { return LOD->GetLocalBounds(UpdateContext); });
			// With no geometry, a unit sphere at the origin keeps the bounds valid for culling and the component.
			Bounds.SetComputedBounds(NewBounds.IsSet() ?
				*NewBounds :
				FBoxSphereBounds3f(FSphere3f(FVector3f::ZeroVector, 1.0f)));
		}
	}

	FRealtimeMeshProxyRef FRealtimeMesh::CreateRenderProxy(bool bForceRecreate) const
	{
		check(FApp::CanEverRender());

		FRealtimeMeshScopeGuardWrite ScopeGuard(Context);

		// Return this captured ref, never an unlocked re-read: Commit() below enqueues a render
		// command that reassigns RenderProxy, and racing that write is UB.
		bool bReusedExisting = false;
		FRealtimeMeshProxyPtr CapturedProxy;
		{
			FScopeLock Lock(&RenderProxyLock);
			if (!bForceRecreate && RenderProxy.IsValid())
			{
				bReusedExisting = true;
			}
			else
			{
				// Empty bootstrap version; readers before the first commit see an empty mesh.
				RenderProxy = MakeShareable(new FRealtimeMeshProxy(Context), FRealtimeMeshRenderThreadDeleter<FRealtimeMeshProxy>());
			}
			CapturedProxy = RenderProxy;
		}

		if (bReusedExisting)
		{
			return CapturedProxy.ToSharedRef();
		}

		FRealtimeMeshUpdateContext UpdateContext(Context);
		InitializeProxy(UpdateContext);
		// Components get no scene proxy for the empty bootstrap; this publish asks them to create one.
		UpdateContext.Commit();

		return CapturedProxy.ToSharedRef();
	}


	FRealtimeMeshSectionRef FRealtimeMesh::CreateSection(const FRealtimeMeshSectionKey& InKey) const
	{
		return MakeShared<FRealtimeMeshSection>(Context, InKey);
	}

	FRealtimeMeshBufferSetRef FRealtimeMesh::CreateBufferSet(const FRealtimeMeshBufferSetKey& InKey) const
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return CreateSectionGroup(InKey);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	FRealtimeMeshBufferSetRef FRealtimeMesh::CreateSectionGroup(const FRealtimeMeshBufferSetKey& InKey) const
	{
		return MakeShared<FRealtimeMeshBufferSet>(Context, InKey);
	}

	FRealtimeMeshLODRef FRealtimeMesh::CreateLOD(const FRealtimeMeshLODKey& InKey) const
	{
		return MakeShared<FRealtimeMeshLOD>(Context, InKey);
	}

	FRealtimeMeshUpdateStateRef FRealtimeMesh::CreateUpdateState() const
	{
		return MakeShared<FRealtimeMeshUpdateState>();
	}
}

#undef LOCTEXT_NAMESPACE
