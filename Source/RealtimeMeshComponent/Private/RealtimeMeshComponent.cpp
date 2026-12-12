// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshComponent.h"

#include "GameDelegates.h"
#include "MaterialDomain.h"
#include "NaniteVertexFactory.h"
#include "RealtimeMeshComponentModule.h"
#include "RenderProxy/RealtimeMeshComponentProxy.h"
#include "PhysicsEngine/BodySetup.h"
#include "RealtimeMeshCore.h"
#include "RealtimeMesh.h"
#include "NavigationSystem.h"
#include "RenderProxy/RealtimeMeshNaniteProxyInterface.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "Net/UnrealNetwork.h"


DECLARE_CYCLE_STAT(TEXT("RealtimeMeshComponent - Create Scene Proxy"), STAT_RealtimeMeshComponent_CreateSceneProxy, STATGROUP_RealtimeMesh);

URealtimeMeshComponent::URealtimeMeshComponent()
{
	// Net-addressable so a component keeps its name as its network identity on server and clients, which
	// mesh replication keys meshes by; replicated by default so the RealtimeMesh property reaches clients.
	SetNetAddressable();
	SetIsReplicatedByDefault(true);
}

URealtimeMeshComponent::FRealtimeMeshComponentSyncCandidateEvent& URealtimeMeshComponent::OnMeshSyncCandidateChanged()
{
	static FRealtimeMeshComponentSyncCandidateEvent Event;
	return Event;
}

void URealtimeMeshComponent::SetReplicateMeshData(bool bNewReplicateMeshData)
{
	if (bReplicateMeshData != bNewReplicateMeshData)
	{
		bReplicateMeshData = bNewReplicateMeshData;
		if (IsRegistered())
		{
			OnMeshSyncCandidateChanged().Broadcast(this, bReplicateMeshData);
		}
	}
}

void URealtimeMeshComponent::SetRealtimeMesh(URealtimeMesh* NewMesh)
{
	if (IsValid(NewMesh) && IsValid(RealtimeMesh) && NewMesh == RealtimeMesh)
	{
		return;
	}

	bool bUpdatedMesh = false;
	if (IsValid(RealtimeMesh) || BoundMesh.IsValid())
	{
		UnbindFromEvents(RealtimeMesh);
	}
	if (IsValid(RealtimeMesh))
	{
		RealtimeMesh = nullptr;
		bUpdatedMesh = true;
	}

	if (IsValid(NewMesh))
	{
		RealtimeMesh = NewMesh;
		BindToEvents(RealtimeMesh);
		bUpdatedMesh = true;
	}

	if (bUpdatedMesh)
	{
		bCachedLocalBoundsValid = false;
		UpdateBounds();
		UpdateCollision();
		MarkRenderStateDirty();

		// Re-offer to the sync layer so it rebinds to the new mesh.
		if (IsRegistered())
		{
			OnMeshSyncCandidateChanged().Broadcast(this, true);
		}
	}
}

URealtimeMesh* URealtimeMeshComponent::InitializeRealtimeMesh(TSubclassOf<URealtimeMesh> MeshClass)
{
	if (!MeshClass || MeshClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("InitializeRealtimeMesh on %s: mesh class %s is null or abstract; the current mesh is unchanged."),
			*GetPathName(), MeshClass ? *MeshClass->GetName() : TEXT("None"));
		return nullptr;
	}

	URealtimeMesh* NewMesh = NewObject<URealtimeMesh>(this, MeshClass);
	if (!IsValid(NewMesh))
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("InitializeRealtimeMesh on %s: failed to create a %s."), *GetPathName(), *MeshClass->GetName());
		return nullptr;
	}

	SetRealtimeMesh(NewMesh);
	return NewMesh;
}

bool URealtimeMeshComponent::CheckMeshClassIsA(UClass* MeshClass, UClass* RequiredClass) const
{
	if (MeshClass && !MeshClass->IsChildOf(RequiredClass))
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("InitializeRealtimeMesh on %s: mesh class %s is not a %s; the current mesh is unchanged."),
			*GetPathName(), *MeshClass->GetName(), *RequiredClass->GetName());
		return false;
	}
	return true;
}

void URealtimeMeshComponent::OnRep_RealtimeMesh(class URealtimeMesh *OldRealtimeMesh)
{
	if (RealtimeMesh != OldRealtimeMesh)
	{		
		// Restore the old value, then apply the new one through SetRealtimeMesh so rebinding runs.
		URealtimeMesh* NewRealtimeMesh = RealtimeMesh;

		RealtimeMesh = OldRealtimeMesh;

		SetRealtimeMesh(NewRealtimeMesh);
	}
}

void URealtimeMeshComponent::OnRegister()
{
	// Bounds changes aren't observed while unregistered, so the cache may be stale.
	bCachedLocalBoundsValid = false;

	Super::OnRegister();

	if (RealtimeMesh)
	{
		BindToEvents(RealtimeMesh);
		UpdateCollision();
	}

	OnMeshSyncCandidateChanged().Broadcast(this, true);
}

void URealtimeMeshComponent::OnUnregister()
{
	Super::OnUnregister();

	UnbindFromEvents(RealtimeMesh);

	OnMeshSyncCandidateChanged().Broadcast(this, false);
}

FBoxSphereBounds URealtimeMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	if (URealtimeMesh* Mesh = GetRealtimeMesh())
	{
		if (!bCachedLocalBoundsValid)
		{
			CachedLocalBounds = FBoxSphereBounds(Mesh->GetLocalBounds());
			bCachedLocalBoundsValid = true;
		}
		return CachedLocalBounds.TransformBy(LocalToWorld);
	}

	return FBoxSphereBounds(FSphere(FVector::ZeroVector, 1)).TransformBy(LocalToWorld);
}


FPrimitiveSceneProxy* URealtimeMeshComponent::CreateSceneProxy()
{
	SCOPE_CYCLE_COUNTER(STAT_RealtimeMeshComponent_CreateSceneProxy);

	if (IsValid(RealtimeMesh))
	{		
		const auto MeshRenderProxy = RealtimeMesh->GetMesh()->GetRenderProxy(true);
		// Before the first publish there is nothing to draw; that publish recreates the render state.
		if (MeshRenderProxy.IsValid() && !MeshRenderProxy->IsInitialVersion())
		{
			// Nanite scene proxies come from the optional Nanite module; without it, Nanite isn't supported.
			if (RealtimeMesh::IRealtimeMeshNaniteSceneProxyManager::IsNaniteSupportAvailable())
			{
				RealtimeMesh::IRealtimeMeshNaniteSceneProxyManager& NaniteModule = RealtimeMesh::IRealtimeMeshNaniteSceneProxyManager::GetNaniteModule();

				if (MeshRenderProxy->HasNaniteResources_GT() && NaniteModule.ShouldUseNanite(this))
				{					
					return NaniteModule.CreateNewSceneProxy(this, MeshRenderProxy.ToSharedRef());
				}				
			}
			
			RealtimeMesh::FRealtimeMeshComponentSceneProxy* Proxy = new RealtimeMesh::FRealtimeMeshComponentSceneProxy(this, MeshRenderProxy.ToSharedRef());
			Proxy->EnableStaticRayTracing();
			return Proxy;
		}
	}

	return nullptr;
}

UBodySetup* URealtimeMeshComponent::GetBodySetup()
{
	if (GetRealtimeMesh())
	{
		return GetRealtimeMesh()->GetBodySetup();
	}

	return nullptr;
}

int32 URealtimeMeshComponent::GetMaterialIndex(FName MaterialSlotName) const
{
	if (const URealtimeMesh* Mesh = GetRealtimeMesh())
	{
		return Mesh->GetMaterialIndex(MaterialSlotName);
	}
	return INDEX_NONE;
}

FName URealtimeMeshComponent::GetMaterialSlotName(uint32 Index) const
{
	if (const URealtimeMesh* Mesh = GetRealtimeMesh())
	{
		return Mesh->GetMaterialSlotName(Index);
	}
	return NAME_None;
}

TArray<FName> URealtimeMeshComponent::GetMaterialSlotNames() const
{
	if (const URealtimeMesh* Mesh = GetRealtimeMesh())
	{
		return Mesh->GetMaterialSlotNames();
	}
	return TArray<FName>();
}

bool URealtimeMeshComponent::IsMaterialSlotNameValid(FName MaterialSlotName) const
{
	if (const URealtimeMesh* Mesh = GetRealtimeMesh())
	{
		return Mesh->IsMaterialSlotNameValid(MaterialSlotName);
	}
	return false;
}

void URealtimeMeshComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials /*= false*/) const
{
	TSet<UMaterialInterface*> InUseMats;

	const bool bNaniteOverrides = UseNaniteOverrideMaterials();
	const bool bRayTracesSlotMaterials = bNaniteOverrides && RayTracesThroughNaniteProxy();
	TArray<UMaterialInterface*> SlotMaterials;
	GetNaniteAuditMaterials(SlotMaterials);
	for (UMaterialInterface* Mat : SlotMaterials)
	{
		if (Mat)
		{
			UMaterialInterface* NaniteOverride = bNaniteOverrides ? Mat->GetNaniteOverride() : nullptr;
			InUseMats.Add(NaniteOverride ? NaniteOverride : Mat);
			// The Nanite scene proxy ray traces the regular LODs with the slot materials, as the engine's static mesh
			// component reports a Nanite mesh's ray-tracing-only materials.
			if (NaniteOverride && bRayTracesSlotMaterials)
			{
				InUseMats.Add(Mat);
			}
		}
	}

	OutMaterials.Append(InUseMats.Array());
}

bool URealtimeMeshComponent::RayTracesThroughNaniteProxy() const
{
#if RHI_RAYTRACING
	// The version a Nanite scene proxy would be made from has ray tracing geometry (its regular LODs).
	const auto MeshRenderProxy = IsValid(RealtimeMesh) ? RealtimeMesh->GetMesh()->GetRenderProxy(false) : nullptr;
	return MeshRenderProxy && !MeshRenderProxy->IsInitialVersion() && MeshRenderProxy->HasNaniteResources_GT()
		&& RealtimeMesh::IsRayTracedThroughNaniteSceneProxy(*MeshRenderProxy);
#else
	return false;
#endif
}

bool URealtimeMeshComponent::UseNaniteOverrideMaterials() const
{
	// As UStaticMeshComponent does: the overrides apply when the component gets a Nanite proxy. Without a render
	// proxy there is no Nanite data to draw yet. A query: getters must not set material usage or log.
	static const IConsoleVariable* CVarNaniteMaterialOverrides = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.MaterialOverrides"));
	const auto MeshRenderProxy = IsValid(RealtimeMesh) ? RealtimeMesh->GetMesh()->GetRenderProxy(false) : nullptr;
	return MeshRenderProxy && !MeshRenderProxy->IsInitialVersion() && MeshRenderProxy->HasNaniteResources_GT()
		&& (!CVarNaniteMaterialOverrides || CVarNaniteMaterialOverrides->GetInt() != 0)
		&& RealtimeMesh::IRealtimeMeshNaniteSceneProxyManager::IsNaniteSupportAvailable()
		&& RealtimeMesh::IRealtimeMeshNaniteSceneProxyManager::GetNaniteModule().WouldUseNanite(this);
}

int32 URealtimeMeshComponent::GetNumMaterials() const
{
	const int32 NumOverrideMaterials = GetNumOverrideMaterials();
	const int32 NumMaterialSlots = GetRealtimeMesh() != nullptr ? GetRealtimeMesh()->GetNumMaterials() : 0;
	return FMath::Max(NumOverrideMaterials, NumMaterialSlots);
}

UMaterialInterface* URealtimeMeshComponent::GetMaterial(int32 ElementIndex) const
{
	UMaterialInterface* Mat = GetNaniteAuditMaterial(ElementIndex);
	UMaterialInterface* NaniteOverride = Mat && UseNaniteOverrideMaterials() ? Mat->GetNaniteOverride() : nullptr;
	return NaniteOverride ? NaniteOverride : Mat;
}

void URealtimeMeshComponent::GetNaniteAuditMaterials(TArray<UMaterialInterface*>& OutMaterials) const
{
	const URealtimeMesh* Mesh = GetRealtimeMesh();
	const TArray<FRealtimeMeshMaterialSlot> Slots = Mesh ? Mesh->GetMaterialSlots() : TArray<FRealtimeMeshMaterialSlot>();
	const int32 NumMaterials = FMath::Max(GetNumOverrideMaterials(), Slots.Num());
	OutMaterials.Reset(NumMaterials);
	for (int32 Index = 0; Index < NumMaterials; ++Index)
	{
		UMaterialInterface* Override = OverrideMaterials.IsValidIndex(Index) ? OverrideMaterials[Index].Get() : nullptr;
		OutMaterials.Add(IsValid(Override) ? Override : Slots.IsValidIndex(Index) ? Slots[Index].Material.Get() : nullptr);
	}
}

UMaterialInterface* URealtimeMeshComponent::GetNaniteAuditMaterial(int32 ElementIndex) const
{
	// Not Super::GetMaterial, which applies the Nanite override (UseNaniteOverrideMaterials audits these materials).
	UMaterialInterface* Mat = OverrideMaterials.IsValidIndex(ElementIndex) ? OverrideMaterials[ElementIndex].Get() : nullptr;

	if (IsValid(Mat))
	{
		return Mat;
	}

	if (const URealtimeMesh* Mesh = GetRealtimeMesh())
	{
		return Mesh->GetMaterial(ElementIndex);
	}

	return nullptr;
}

void URealtimeMeshComponent::CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	if (RealtimeMesh)
	{
		if (const auto MeshRenderProxy = RealtimeMesh->GetMesh()->GetRenderProxy(true))
		{
			// Collect the vertex-factory types this mesh can be drawn with so their PSOs precache
			// ahead of first draw instead of hitching when procedural content first appears.
			FPSOPrecacheVertexFactoryDataList VFDataList;

			// As the engine's static mesh does, this asks the question the scene proxy creation will ask (setting usage).
			if (RealtimeMesh::IRealtimeMeshNaniteSceneProxyManager::IsNaniteSupportAvailable() && MeshRenderProxy->HasNaniteResources_GT()
				&& RealtimeMesh::IRealtimeMeshNaniteSceneProxyManager::GetNaniteModule().ShouldUseNanite(this))
			{
				VFDataList.Add(FPSOPrecacheVertexFactoryData(&FNaniteVertexFactory::StaticType));
			}
			else
			{
				VFDataList.Add(FPSOPrecacheVertexFactoryData(&RealtimeMesh::FRealtimeMeshLocalVertexFactory::StaticType));
			}

			const bool bNaniteOverrides = UseNaniteOverrideMaterials();
			TArray<UMaterialInterface*> SlotMaterials;
			GetNaniteAuditMaterials(SlotMaterials);
			for (UMaterialInterface* MaterialInterface : SlotMaterials)
			{
				if (MaterialInterface)
				{
					UMaterialInterface* NaniteOverride = bNaniteOverrides ? MaterialInterface->GetNaniteOverride() : nullptr;
					FMaterialInterfacePSOPrecacheParams& ComponentParams = OutParams.AddDefaulted_GetRef();
					ComponentParams.Priority = EPSOPrecachePriority::Medium;
					ComponentParams.MaterialInterface = NaniteOverride ? NaniteOverride : MaterialInterface;
					ComponentParams.VertexFactoryDataList = VFDataList;
					ComponentParams.PSOPrecacheParams = BasePrecachePSOParams;
				}
			}
		}
	}

	Super::CollectPSOPrecacheData(BasePrecachePSOParams, OutParams);
}

void URealtimeMeshComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	
	DOREPLIFETIME(URealtimeMeshComponent, RealtimeMesh);
}

void URealtimeMeshComponent::BindToEvents(URealtimeMesh* InRealtimeMesh)
{
	// May already be bound (SetRealtimeMesh while unregistered, then OnRegister), so unbind first.
	UnbindFromEvents(InRealtimeMesh);

	BoundsChangedHandle = InRealtimeMesh->OnBoundsChanged().AddUObject(this, &URealtimeMeshComponent::HandleBoundsUpdated);
	RenderDataChangedHandle = InRealtimeMesh->OnRenderDataChanged().AddUObject(this, &URealtimeMeshComponent::HandleMeshRenderingDataChanged);
	CollisionBodyUpdatedHandle = InRealtimeMesh->OnCollisionBodyUpdated().AddUObject(this, &URealtimeMeshComponent::HandleCollisionBodyUpdated);
	BoundMesh = InRealtimeMesh;
}

void URealtimeMeshComponent::UnbindFromEvents(URealtimeMesh* InRealtimeMesh)
{
	// The handles belong to the mesh they were added on, which an edit of the property or a replicated
	// pointer may have replaced in RealtimeMesh by now.
	if (URealtimeMesh* Mesh = BoundMesh.Get())
	{
		Mesh->OnBoundsChanged().Remove(BoundsChangedHandle);
		Mesh->OnRenderDataChanged().Remove(RenderDataChangedHandle);
		Mesh->OnCollisionBodyUpdated().Remove(CollisionBodyUpdatedHandle);
	}
	BoundsChangedHandle.Reset();
	RenderDataChangedHandle.Reset();
	CollisionBodyUpdatedHandle.Reset();
	BoundMesh.Reset();
}


void URealtimeMeshComponent::HandleBoundsUpdated(URealtimeMesh* InRealtimeMesh)
{
	bCachedLocalBoundsValid = false;
	UpdateBounds();
	// UpdateBounds doesn't reach the renderer; a transform update carries the new bounds to the scene and GPU Scene.
	// Without a scene proxy the scene would treat it as an add, and there's nothing to update.
	if (SceneProxy)
	{
		MarkRenderTransformDirty();
	}
	OnMeshBoundsChanged();
}

void URealtimeMeshComponent::HandleMeshRenderingDataChanged(URealtimeMesh* InRealtimeMesh, bool bShouldProxyRecreate)
{
	if (bShouldProxyRecreate)
	{
		bCachedLocalBoundsValid = false;
		UpdateBounds();
		PrecachePSOs();
		MarkRenderStateDirty();
	}
	else if (SceneProxy)
	{
		// The scene proxy draws the new version, or will at its static mesh regather, which this transform update
		// starts. The update refreshes what the renderer keeps per primitive and doesn't get from the scene proxy each
		// frame, such as GPU Scene data and cached shadow maps. Bounds that changed with the version came with the
		// mesh's bounds event, at the commit.
		MarkRenderTransformDirty();
	}
}

void URealtimeMeshComponent::HandleCollisionBodyUpdated(URealtimeMesh* InRealtimeMesh, UBodySetup* BodySetup)
{
	UpdateCollision();
	UpdateCollisionView(BodySetup);
}

void URealtimeMeshComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	// The scene proxy about to be created copies the current body's shapes.
	bCollisionViewMayHaveShapes = RealtimeMesh::FRealtimeMeshComponentSceneProxy::MakeCollisionViewGeometry(GetBodySetup()).IsValid();
#endif
	bSceneProxyMirrored = GetRenderMatrix().Determinant() < 0.0f;
	Super::CreateRenderState_Concurrent(Context);
}

void URealtimeMeshComponent::SendRenderTransform_Concurrent()
{
	// The scene keeps the static mesh batches, with the culling the transform had when they were gathered (reversed for
	// a mirroring one), and doesn't gather them again for a transform update of a scene proxy that sets
	// bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer. So a transform that starts or stops mirroring recreates it.
	if (SceneProxy && (GetRenderMatrix().Determinant() < 0.0f) != bSceneProxyMirrored)
	{
		RecreateRenderState_Concurrent();
		return;
	}
	Super::SendRenderTransform_Concurrent();
}

void URealtimeMeshComponent::UpdateCollisionView(const UBodySetup* BodySetup)
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	TSharedPtr<const FKAggregateGeom> Geometry = RealtimeMesh::FRealtimeMeshComponentSceneProxy::MakeCollisionViewGeometry(BodySetup);
	const bool bHasShapes = Geometry.IsValid();

	// Nanite proxies don't draw the collision view; every other scene proxy of this component is a
	// FRealtimeMeshComponentSceneProxy. Updated in place, so a collision-only change never recreates it.
	if (SceneProxy && !SceneProxy->IsNaniteMesh() && (bHasShapes || bCollisionViewMayHaveShapes))
	{
		// The proxy is destroyed by a render command enqueued after this one, so it is alive when this runs.
		ENQUEUE_RENDER_COMMAND(RealtimeMeshUpdateCollisionView)(
			[Proxy = static_cast<RealtimeMesh::FRealtimeMeshComponentSceneProxy*>(SceneProxy), Geometry = MoveTemp(Geometry)](FRHICommandListImmediate&)
			{
				Proxy->SetCollisionGeometry_RenderThread(Geometry);
			});
	}
	bCollisionViewMayHaveShapes = bHasShapes;
#endif
}

void URealtimeMeshComponent::UpdateCollision()
{
	if (KeepMomentumOnCollisionUpdate)
	{
		// RecreatePhysicsState resets velocity, so save and restore it to keep momentum.
		const FVector PrevLinearVelocity = GetPhysicsLinearVelocity();
		const FVector PrevAngularVelocity = GetPhysicsAngularVelocityInDegrees();

		RecreatePhysicsState();

		SetPhysicsLinearVelocity(PrevLinearVelocity, false);
		SetPhysicsAngularVelocityInDegrees(PrevAngularVelocity, false);
	}
	else
	{
		RecreatePhysicsState();
	}

	// Only while registered: navigation takes an unregistered component's bounds as invalid and logs a warning.
	if (bUpdateNavigationOnCollisionUpdate && CanEverAffectNavigation() && IsRegistered())
	{
		FNavigationSystem::UpdateComponentData(*this);
	}
}
