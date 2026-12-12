// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshActor.h"
#include "RealtimeMeshComponent.h"
#include "RealtimeMeshSubsystem.h"
#include "Engine/CollisionProfile.h"
#include "Mesh/RealtimeMeshBlueprintMeshBuilder.h"
#include "Engine/Level.h"

URealtimeMeshStream* ARealtimeMeshActor::MakeStream(const FRealtimeMeshStreamKey& StreamKey, ERealtimeMeshSimpleStreamType StreamType, int32 NumElements)
{
	auto Stream = NewObject<URealtimeMeshStream>(this);
	Stream->Initialize(StreamKey, StreamType, NumElements);
	return Stream;
}

URealtimeMeshStreamSet* ARealtimeMeshActor::MakeStreamSet()
{
	auto StreamSet = NewObject<URealtimeMeshStreamSet>(this);
	return StreamSet;
}

URealtimeMeshLocalBuilder* ARealtimeMeshActor::MakeMeshBuilder(ERealtimeMeshSimpleStreamConfig WantedTangents, ERealtimeMeshSimpleStreamConfig WantedTexCoords,
	bool bWants32BitIndices, ERealtimeMeshSimpleStreamConfig WantedPolyGroupType, bool bWantsColors, int32 WantedTexCoordChannels, bool bKeepExistingData)
{
	auto Builder = NewObject<URealtimeMeshLocalBuilder>(this);
	Builder->Initialize(WantedTangents, WantedTexCoords, bWants32BitIndices, WantedPolyGroupType, bWantsColors, WantedTexCoordChannels, bKeepExistingData);
	return Builder;
}

void ARealtimeMeshActor::BeginPlay()
{
	// Replication is opt-in via bReplicates.
	if (bReplicates && GetLocalRole() == ROLE_Authority)
	{
		SetRemoteRoleForBackwardsCompat(ROLE_SimulatedProxy);
		SetReplicates(true);

		// Resimulation is only the fallback: a mode chosen on the actor wins.
		if (RealtimeMeshComponent && RealtimeMeshComponent->BodyInstance.bSimulatePhysics
			&& GetPhysicsReplicationMode() == EPhysicsReplicationMode::Default)
		{
			SetPhysicsReplicationMode(EPhysicsReplicationMode::Resimulation);
		}
	}

	Super::BeginPlay();
}

ARealtimeMeshActor::ARealtimeMeshActor()
{
	RealtimeMeshComponent = CreateDefaultSubobject<URealtimeMeshComponent>(TEXT("RealtimeMeshComponent"));
	RealtimeMeshComponent->SetMobility(EComponentMobility::Movable);
	RealtimeMeshComponent->SetGenerateOverlapEvents(false);
	RealtimeMeshComponent->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);

	SetRootComponent(RealtimeMeshComponent);

}


ARealtimeMeshActor::~ARealtimeMeshActor()
{
	// Don't unregister here: the outer chain may already be destroyed during GC. Destroyed() and
	// friends unregister while live, and the subsystem prunes stale weak pointers.
}


void ARealtimeMeshActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	MarkGeneratedMeshRebuildPending();
}

void ARealtimeMeshActor::PostLoad()
{
	Super::PostLoad();
	RegisterWithGenerationManager();
}

void ARealtimeMeshActor::PostActorCreated()
{
	Super::PostActorCreated();
	RegisterWithGenerationManager();
}

void ARealtimeMeshActor::Destroyed()
{
	UnregisterWithGenerationManager();
	Super::Destroyed();
}


void ARealtimeMeshActor::PreRegisterAllComponents()
{
	Super::PreRegisterAllComponents();

	// Handle UWorld::AddToWorld() to catch ULevel visibility toggles
	if (GetLevel() && GetLevel()->bIsAssociatingLevel)
	{
		RegisterWithGenerationManager();
	}
}

void ARealtimeMeshActor::PostUnregisterAllComponents()
{
	// Handle UWorld::RemoveFromWorld() to catch ULevel visibility toggles
	if (GetLevel() && GetLevel()->bIsDisassociatingLevel)
	{
		UnregisterWithGenerationManager();
	}

	Super::PostUnregisterAllComponents();
}


#if WITH_EDITOR

void ARealtimeMeshActor::PostEditUndo()
{
	Super::PostEditUndo();

	// No direct signal for undo/redo creating or destroying an actor; assume created unless destroyed.

	if (IsActorBeingDestroyed() || !IsValid(this)) // equivalent to AActor::IsPendingKillPending()
	{
		UnregisterWithGenerationManager();
	}
	else
	{
		RegisterWithGenerationManager();
	}
}

#endif


void ARealtimeMeshActor::RegisterWithGenerationManager()
{
	// Ignore generation on the CDO.
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	if (bIsRegisteredWithGenerationManager == false)
	{
		// this could fail if the subsystem is not initialized yet, or if it is shutting down
		if (URealtimeMeshSubsystem* Subsystem = URealtimeMeshSubsystem::GetInstance(GetWorld()))
		{
			bIsRegisteredWithGenerationManager = Subsystem->RegisterGeneratedMeshActor(this);
		}
	}
}


void ARealtimeMeshActor::UnregisterWithGenerationManager()
{
	if (bIsRegisteredWithGenerationManager)
	{
		if (UWorld* World = GetWorld())
		{
			if (URealtimeMeshSubsystem* Subsystem = URealtimeMeshSubsystem::GetInstance(World))
			{
				Subsystem->UnregisterGeneratedMeshActor(this);
			}
		}
		bIsRegisteredWithGenerationManager = false;
		bGeneratedMeshRebuildPending = false;
	}
}


void ARealtimeMeshActor::MarkGeneratedMeshRebuildPending()
{
	bGeneratedMeshRebuildPending = true;

	if (bIsRegisteredWithGenerationManager)
	{
		if (URealtimeMeshSubsystem* Subsystem = URealtimeMeshSubsystem::GetInstance(GetWorld()))
		{
			Subsystem->MarkActorRebuildPending(this);
		}
	}
	else
	{
		// Actors loaded with a map run PostLoad before the world creates its subsystems, so they
		// register here, on their first rebuild request. Registering queues the pending rebuild.
		RegisterWithGenerationManager();
	}
}


void ARealtimeMeshActor::SetFrozen(bool bNewFrozen)
{
	bFrozen = bNewFrozen;
	// Frozen actors leave the subsystem's queue; bring back one whose rebuild waited.
	if (!bFrozen && bGeneratedMeshRebuildPending)
	{
		MarkGeneratedMeshRebuildPending();
	}
}

void ARealtimeMeshActor::ExecuteRebuildGeneratedMeshIfPending()
{
	if (!bDeferGeneration || bFrozen ||
		!bGeneratedMeshRebuildPending ||
		!IsValid(RealtimeMeshComponent))
	{
		return;
	}

	// Cleared first, so a rebuild requested from inside OnGenerateMesh runs on the next tick.
	bGeneratedMeshRebuildPending = false;

	if (bResetOnRebuild)
	{
		RealtimeMeshComponent->SetRealtimeMesh(nullptr);
	}

	FEditorScriptExecutionGuard Guard;

	OnGenerateMesh();
}






