// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMesh.h"
#include "RealtimeMeshComponent.h"
#include "Data/RealtimeMeshData.h"
#include "Data/RealtimeMeshLOD.h"
#include "Interface_CollisionDataProviderCore.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Core/RealtimeMeshFuture.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "Async/Async.h"
#include "Templates/Function.h"
#include "Misc/LazySingleton.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Logging/MessageLog.h"
#include "Engine/World.h"
#include "RealtimeMeshComponentModule.h"

#define LOCTEXT_NAMESPACE "RealtimeMesh"

namespace
{
	// Only Modify() saved meshes in editor worlds, so meshes updated every frame (or in PIE/game)
	// don't dirty the package and snapshot a transaction on every change.
	void ModifyForRenderDataChange(URealtimeMesh* Mesh)
	{
		bool bShouldModify = Mesh->HasAnyFlags(RF_Transactional) && Mesh->GetPackage() != GetTransientPackage();
		if (bShouldModify)
		{
			if (const UWorld* World = Mesh->GetWorld())
			{
				bShouldModify = World->WorldType == EWorldType::Editor || World->WorldType == EWorldType::EditorPreview;
			}
		}

		if (bShouldModify)
		{
			Mesh->Modify();
		}
	}
}

//////////////////////////////////////////////////////////////////////////
//	URealtimeMesh

URealtimeMesh::URealtimeMesh(const FObjectInitializer& ObjectInitializer)
	: UObject(ObjectInitializer)
	, BodySetup(nullptr)
	, CurrentCollisionVersion(0)
{

}

void URealtimeMesh::DispatchToGameThread(TUniqueFunction<void(URealtimeMesh*)>&& Func)
{
	if (IsInGameThread())
	{
		Func(this);
	}
	else
	{
		TWeakObjectPtr<URealtimeMesh> WeakThis(this);
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Func = MoveTemp(Func)]() mutable
		{
			if (const auto Mesh = WeakThis.Get())
			{
				Func(Mesh);
			}
		});
	}
}

void URealtimeMesh::RebuildSlotNameLookup()
{
	SlotNameLookup.Empty(MaterialSlots.Num());
	for (int32 Index = 0; Index < MaterialSlots.Num(); ++Index)
	{
		if (MaterialSlots[Index].SlotName != NAME_None)
		{
			SlotNameLookup.Add(MaterialSlots[Index].SlotName, Index);
		}
	}
}

void URealtimeMesh::BroadcastBoundsChangedEvent()
{
	DispatchToGameThread([](URealtimeMesh* Mesh)
	{
		Mesh->BoundsChangedEvent.Broadcast(Mesh);
	});
}

void URealtimeMesh::BroadcastRenderDataChangedEvent(bool bShouldRecreateProxies)
{
	DispatchToGameThread([bShouldRecreateProxies](URealtimeMesh* Mesh)
	{
		Mesh->RenderDataChangedEvent.Broadcast(Mesh, bShouldRecreateProxies);
	});
}

void URealtimeMesh::BroadcastCollisionBodyUpdatedEvent(UBodySetup* NewBodySetup)
{
	TWeakObjectPtr<UBodySetup> WeakBodySetup(NewBodySetup);
	DispatchToGameThread([WeakBodySetup](URealtimeMesh* Mesh)
	{
		Mesh->CollisionBodyUpdatedEvent.Broadcast(Mesh, WeakBodySetup.Get());
	});
}

void URealtimeMesh::Initialize(const TSharedRef<RealtimeMesh::FRealtimeMeshContext>& InContext,
                               const RealtimeMesh::FRealtimeMeshRef& InMesh)
{
	if (Context)
	{
		Context->OnRenderProxyRequiresUpdate().RemoveAll(this);
		Context->OnRenderProxyAdopted().RemoveAll(this);
		Context->OnBoundsChanged().RemoveAll(this);
	}

	Context = InContext;

	Context->OnRenderProxyRequiresUpdate().AddUObject(this, &URealtimeMesh::HandleRenderProxyRequiresUpdate);
	Context->OnRenderProxyAdopted().AddWeakLambda(this, [this]()
	{
		ModifyForRenderDataChange(this);
		BroadcastRenderDataChangedEvent(false);
	});
	Context->OnBoundsChanged().AddUObject(this, &URealtimeMesh::HandleBoundsUpdated);

	MeshRef = InMesh;
	Context->SetOwnerMesh(this, MeshRef.ToSharedRef());
}

bool URealtimeMesh::CalcTexCoordAtLocation(const FVector& BodySpaceLocation, int32 ElementIndex, int32 FaceIndex, int32 UVChannel, FVector2D& UV) const
{
	return CalcTexCoordAtLocationOnTriangleMesh(BodySpaceLocation, ElementIndex - CollisionTriangleMeshShapeOffset, FaceIndex, UVChannel, UV);
}

bool URealtimeMesh::CalcTexCoordAtLocationOnTriangleMesh(const FVector& BodySpaceLocation, int32 TriangleMeshIndex, int32 FaceIndex, int32 UVChannel, FVector2D& UV) const
{
	bool bSuccess = false;

	if (UVData.IsValidIndex(TriangleMeshIndex))
	{
		const auto& UVInfo = UVData[TriangleMeshIndex];
		
		if (UVInfo.TexCoords.IsValidIndex(UVChannel) && UVInfo.Triangles.IsValidIndex(FaceIndex))
		{
			const int32 Index0 = UVInfo.Triangles[FaceIndex].V0;
			const int32 Index1 = UVInfo.Triangles[FaceIndex].V1;
			const int32 Index2 = UVInfo.Triangles[FaceIndex].V2;

			const FVector Pos0 = FVector(UVInfo.Positions[Index0]);
			const FVector Pos1 = FVector(UVInfo.Positions[Index1]);
			const FVector Pos2 = FVector(UVInfo.Positions[Index2]);

			FVector2D UV0 = FVector2D(UVInfo.TexCoords[UVChannel][Index0]);
			FVector2D UV1 = FVector2D(UVInfo.TexCoords[UVChannel][Index1]);
			FVector2D UV2 = FVector2D(UVInfo.TexCoords[UVChannel][Index2]);

			// Blend the triangle's UVs by the hit's barycentric coordinates.
			const FVector BaryCoords = FMath::ComputeBaryCentric2D(BodySpaceLocation, Pos0, Pos1, Pos2);
			UV = (BaryCoords.X * UV0) + (BaryCoords.Y * UV1) + (BaryCoords.Z * UV2);

			bSuccess = true;
		}
	}

	return bSuccess;
}

void URealtimeMesh::Reset()
{
	if (MeshRef.IsValid())
	{
		{
			// Committing the reset broadcasts OnBoundsChanged when the bounds actually change.
			RealtimeMesh::FRealtimeMeshUpdateContext UpdateContext(GetMesh());
			GetMesh()->ResetInternal(UpdateContext, false);
		}
	}
	
	MaterialSlots.Empty();
	SlotNameLookup.Empty();

	if (BodySetup)
	{
		BodySetup->InvalidatePhysicsData();
	}
	BodySetup = nullptr;
	UVData.Empty();
	CollisionTriangleMeshShapeOffset = 0;

	// After the body is gone: on the game thread components handle this at once and rebuild their physics from it.
	if (MeshRef.IsValid())
	{
		BroadcastCollisionBodyUpdatedEvent(nullptr);
	}
}

FBoxSphereBounds URealtimeMesh::GetLocalBounds() const
{
	RealtimeMesh::FRealtimeMeshAccessContext AccessContext(GetMesh());
	auto LocalBounds = GetMesh()->GetLocalBounds(AccessContext);
	return LocalBounds.IsSet()? FBoxSphereBounds(LocalBounds.GetValue()) : FBoxSphereBounds(FSphere(FVector::ZeroVector, 1));
}


FRealtimeMeshLODKey URealtimeMesh::AddLOD(const FRealtimeMeshLODConfig& Config)
{
	RealtimeMesh::FRealtimeMeshUpdateContext UpdateContext(GetMesh());
	FRealtimeMeshLODKey LODKey;
	GetMesh()->AddLOD(UpdateContext, Config, &LODKey);
	return LODKey;
}

void URealtimeMesh::UpdateLODConfig(FRealtimeMeshLODKey LODKey, const FRealtimeMeshLODConfig& Config)
{
	RealtimeMesh::FRealtimeMeshUpdateContext UpdateContext(GetMesh());
	if (const auto LOD = GetMesh()->GetLOD(UpdateContext, LODKey))
	{
		LOD->UpdateConfig(UpdateContext, Config);
	}
	else
	{
		FMessageLog("RealtimeMesh").Error(FText::Format(LOCTEXT("UpdateLODConfig_InvalidLODKey", "UpdateLODConfig: Invalid LOD key {0}"), FText::FromString(LODKey.ToString())));
	}
}

void URealtimeMesh::RemoveTrailingLOD()
{
	RealtimeMesh::FRealtimeMeshUpdateContext UpdateContext(GetMesh());
	GetMesh()->RemoveTrailingLOD(UpdateContext);
}


void URealtimeMesh::SetupMaterialSlot(int32 MaterialSlot, FName SlotName, UMaterialInterface* InMaterial)
{
	if (MaterialSlot < 0)
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("SetupMaterialSlot on %s: slot index %d is negative; ignored."), *GetPathName(), MaterialSlot);
		return;
	}

	{
		RealtimeMesh::FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());

		// NAME_None is an unnamed slot: it never goes in the name lookup. A name moves to this slot, leaving the slot
		// that had it unnamed.
		if (const int32* SlotWithName = SlotName != NAME_None ? SlotNameLookup.Find(SlotName) : nullptr; SlotWithName && *SlotWithName != MaterialSlot)
		{
			MaterialSlots[*SlotWithName].SlotName = NAME_None;
		}

		if (!MaterialSlots.IsValidIndex(MaterialSlot))
		{
			MaterialSlots.SetNum(MaterialSlot + 1);
		}
		else
		{
			// We're overwriting an existing slot; drop its old name from the lookup so it
			// doesn't keep resolving to this index after we rename the slot.
			SlotNameLookup.Remove(MaterialSlots[MaterialSlot].SlotName);
		}
		MaterialSlots[MaterialSlot] = FRealtimeMeshMaterialSlot(SlotName, InMaterial);
		if (SlotName != NAME_None)
		{
			SlotNameLookup.Add(SlotName, MaterialSlot);
		}
	}

	// Broadcast outside the write guard so user handlers don't run under the mesh lock.
	BroadcastRenderDataChangedEvent(true);
}

void URealtimeMesh::SetNumMaterialSlots(int32 NewNumSlots)
{
	NewNumSlots = FMath::Max(0, NewNumSlots);

	{
		RealtimeMesh::FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());

		if (NewNumSlots == MaterialSlots.Num())
		{
			return;
		}

		// When shrinking, drop any name lookup entries that resolve to a trimmed index so
		// GetMaterialIndex/IsMaterialSlotNameValid can't keep pointing past the end of the array.
		if (NewNumSlots < MaterialSlots.Num())
		{
			TArray<FName> NamesToRemove;
			for (const TPair<FName, int32>& Pair : SlotNameLookup)
			{
				if (Pair.Value >= NewNumSlots)
				{
					NamesToRemove.Add(Pair.Key);
				}
			}
			for (const FName& Name : NamesToRemove)
			{
				SlotNameLookup.Remove(Name);
			}
		}

		MaterialSlots.SetNum(NewNumSlots);
	}

	// Broadcast outside the write guard so user handlers don't run under the mesh lock.
	BroadcastRenderDataChangedEvent(true);
}

int32 URealtimeMesh::GetMaterialIndex(FName MaterialSlotName) const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
	
	const int32* SlotIndex = SlotNameLookup.Find(MaterialSlotName);
	return SlotIndex ? *SlotIndex : INDEX_NONE;
}

FName URealtimeMesh::GetMaterialSlotName(int32 Index) const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());

	if (MaterialSlots.IsValidIndex(Index))
	{
		return MaterialSlots[Index].SlotName;
	}
	return NAME_None;	
}

bool URealtimeMesh::IsMaterialSlotNameValid(FName MaterialSlotName) const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
	return SlotNameLookup.Contains(MaterialSlotName);
}

FRealtimeMeshMaterialSlot URealtimeMesh::GetMaterialSlot(int32 SlotIndex) const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
	if (!MaterialSlots.IsValidIndex(SlotIndex))
	{
		return FRealtimeMeshMaterialSlot();
	}
	return MaterialSlots[SlotIndex];
}

int32 URealtimeMesh::GetNumMaterials() const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
	return MaterialSlots.Num();
}

TArray<FName> URealtimeMesh::GetMaterialSlotNames() const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
	TArray<FName> OutNames;
	SlotNameLookup.GetKeys(OutNames);
	return OutNames;
}

TArray<FRealtimeMeshMaterialSlot> URealtimeMesh::GetMaterialSlots() const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
	return MaterialSlots;
}

UMaterialInterface* URealtimeMesh::GetMaterial(int32 SlotIndex) const
{
	RealtimeMesh::FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
	if (MaterialSlots.IsValidIndex(SlotIndex))
	{
		return MaterialSlots[SlotIndex].Material;
	}
	return nullptr;
}

void URealtimeMesh::PostInitProperties()
{
	UObject::PostInitProperties();

	if (!IsTemplate() && Context)
	{
		Context->SetMeshName(this->GetFName());
	}
}

void URealtimeMesh::BeginDestroy()
{

	if (Context)
	{
		Context->OnRenderProxyRequiresUpdate().RemoveAll(this);
		Context->OnRenderProxyAdopted().RemoveAll(this);
		Context->OnBoundsChanged().RemoveAll(this);
	}

	Reset();

	Super::BeginDestroy();
}

void URealtimeMesh::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	if (Ar.IsLoading())
	{
		RebuildSlotNameLookup();
	}

	if (!IsTemplate())
	{
		Ar.UsingCustomVersion(RealtimeMesh::FRealtimeMeshVersion::GUID);

		// URealtimeMeshManaged overrides this to make mesh data optional.
		GetMesh()->Serialize(Ar, this);
	}
}

ERealtimeMeshCollisionUpdateResult URealtimeMesh::ApplyCollisionUpdate(FRealtimeMeshCollisionInfo&& InCollisionData, int32 NewCollisionKey)
{
	if (NewCollisionKey > CurrentCollisionVersion)
	{
		UBodySetup* NewBodySetup = NewObject<UBodySetup>(this, NAME_None, (IsTemplate() ? RF_Public : RF_NoFlags));
		NewBodySetup->BodySetupGuid = FGuid::NewGuid();
		NewBodySetup->bGenerateMirroredCollision = false;
		NewBodySetup->bDoubleSidedGeometry = true;
		NewBodySetup->bCreatedPhysicsMeshes = true;
		NewBodySetup->bSupportUVsAndFaceRemap = true;
		NewBodySetup->CollisionTraceFlag = InCollisionData.Configuration.bUseComplexAsSimpleCollision ? CTF_UseComplexAsSimple : CTF_UseDefault;

		if (NewBodySetup->CollisionTraceFlag != CTF_UseComplexAsSimple)
		{
			URealtimeMeshCollisionTools::CopySimpleGeometryToBodySetup(InCollisionData.SimpleGeometry, NewBodySetup);
			NewBodySetup->AggGeom.ConvexElems.RemoveAll([this](const FKConvexElem& Convex)
			{
				if (!Convex.GetChaosConvexMesh().IsValid())
				{
					UE_LOG(LogRealtimeMesh, Warning, TEXT("%s: dropping convex hull '%s', it has no cooked collision."), *GetName(), *Convex.GetName().ToString());
					return true;
				}
				return false;
			});
#if TRACK_CHAOS_GEOMETRY
			for (auto& Convex : NewBodySetup->AggGeom.ConvexElems)
			{
				Convex.GetChaosConvexMesh()->Track(Chaos::MakeSerializable(Convex.GetChaosConvexMesh()), "Realtime Mesh");
			}
#endif
		}

		TArray<FRealtimeMeshCollisionMeshCookedUVData> NewUVData;
		if (NewBodySetup->CollisionTraceFlag != CTF_UseSimpleAsComplex)
		{
			URealtimeMeshCollisionTools::CopyComplexGeometryToBodySetup(InCollisionData.ComplexGeometry, NewBodySetup, NewUVData);
			// Matches UBodySetup, which clears DoCollide on triangle meshes only.
			for (auto& Mesh : NewBodySetup->TriMeshGeometries)
			{
				Mesh->SetDoCollide(false);
#if TRACK_CHAOS_GEOMETRY
				Mesh->Track(Chaos::MakeSerializable(Mesh), "Realtime Mesh");
#endif
			}
		}

		// Bodies get the simple shapes first, then the triangle meshes, except that complex as simple makes no simple
		// shapes and simple as complex no triangle meshes when the other kind exists (CreateGeometry in
		// ChaosInterfaceUtils.cpp, 5.5-5.8).
		{
			const ECollisionTraceFlag BodyTraceFlag = NewBodySetup->CollisionTraceFlag;
			const ECollisionTraceFlag DefaultTraceFlag = UPhysicsSettings::Get()->DefaultShapeComplexity;
			const ECollisionTraceFlag TraceFlag = BodyTraceFlag == CTF_UseDefault ? DefaultTraceFlag : BodyTraceFlag;
			const FKAggregateGeom& Agg = NewBodySetup->AggGeom;
			const int32 NumSimple = Agg.SphereElems.Num() + Agg.BoxElems.Num() + Agg.SphylElems.Num() + Agg.TaperedCapsuleElems.Num() + Agg.ConvexElems.Num();
			const int32 NumTriangleMeshes = NewBodySetup->TriMeshGeometries.Num();
			const bool bMakesSimple = TraceFlag != CTF_UseComplexAsSimple || NumTriangleMeshes == 0;
			const bool bMakesComplex = TraceFlag != CTF_UseSimpleAsComplex || NumSimple == 0;
			CollisionTriangleMeshShapeOffset = bMakesSimple ? NumSimple : 0;
			const int32 NumShapes = (bMakesSimple ? NumSimple : 0) + (bMakesComplex ? NumTriangleMeshes : 0);
			// Hit results report the shape in a uint8 (FHitResult::ElementIndex), so shapes past 255 can't be told apart.
			if (NumShapes > 256 && !bWarnedAboutShapeCount)
			{
				bWarnedAboutShapeCount = true;
				UE_LOG(LogRealtimeMesh, Warning, TEXT("%s: its collision has %d shapes; hit results can only tell the first 256 apart (ElementIndex is 8-bit), so face indices and UVs from hits on later shapes are wrong. Merge buffer sets that collide to stay under it."),
					*GetName(), NumShapes);
			}
		}

		UBodySetup* OldBodySetup = BodySetup;
		BodySetup = NewBodySetup;
		UVData = MoveTemp(NewUVData);
		CurrentCollisionVersion = NewCollisionKey;
			
		BroadcastCollisionBodyUpdatedEvent(NewBodySetup);

		// Components have moved to the new body above. Physics shapes still alive hold their own references to the
		// old geometry, so release the old body's now rather than when it is garbage collected.
		if (OldBodySetup && OldBodySetup != NewBodySetup)
		{
			OldBodySetup->ClearPhysicsMeshes();
		}

		return ERealtimeMeshCollisionUpdateResult::Updated;
	}
	return ERealtimeMeshCollisionUpdateResult::Ignored;
}

void URealtimeMesh::HandleBoundsUpdated()
{
	BroadcastBoundsChangedEvent();
}

void URealtimeMesh::HandleRenderProxyRequiresUpdate()
{
	ModifyForRenderDataChange(this);
	BroadcastRenderDataChangedEvent(true);
}


#undef LOCTEXT_NAMESPACE
