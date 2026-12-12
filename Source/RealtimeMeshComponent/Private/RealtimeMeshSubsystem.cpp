// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshSubsystem.h"
#include "RealtimeMeshActor.h"
#include "RealtimeMeshSceneViewExtension.h"
#include "SceneViewExtension.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/LazySingleton.h"
#include "Misc/CoreDelegates.h"


URealtimeMeshSubsystem::URealtimeMeshSubsystem()
	: bInitialized(false)
{
}

bool URealtimeMeshSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	// Skip worlds that never generate meshes (Inactive, None, etc.). EditorPreview is needed so
	// Blueprint-editor previews rebuild generated meshes and dispatch compute providers.
	if (const UWorld* World = Cast<UWorld>(Outer))
	{
		switch (World->WorldType)
		{
		case EWorldType::Game:
		case EWorldType::Editor:
		case EWorldType::PIE:
		case EWorldType::EditorPreview:
			return true;
		default:
			return false;
		}
	}

	return true;
}

void URealtimeMeshSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bInitialized = true;	
	SceneViewExtension = FSceneViewExtensions::NewExtension<FRealtimeMeshSceneViewExtension>(GetWorld());
}

void URealtimeMeshSubsystem::Deinitialize()
{
	SceneViewExtension.Reset();
	bInitialized = false;
	Super::Deinitialize();
}

bool URealtimeMeshSubsystem::IsTickable() const
{
	return PendingRebuildActors.Num() > 0;
}

bool URealtimeMeshSubsystem::IsTickableInEditor() const
{
	return true;
}

bool URealtimeMeshSubsystem::IsTickableWhenPaused() const
{
	// An actor spawned or edited while the game is paused still gets its mesh. The editor ticks it in
	// paused worlds anyway (IsTickableInEditor); a game without the editor only does with this.
	return true;
}

void URealtimeMeshSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (PendingRebuildActors.Num() == 0)
	{
		return;
	}

	// Iterate a copy: user OnGenerateMesh callbacks can spawn/destroy actors and re-enter
	// MarkActorRebuildPending. Newly marked actors are picked up next tick.
	TArray<TWeakObjectPtr<ARealtimeMeshActor>> ActorsToRebuild = PendingRebuildActors.Array();

	for (const TWeakObjectPtr<ARealtimeMeshActor>& WeakActor : ActorsToRebuild)
	{
		ARealtimeMeshActor* Actor = WeakActor.Get();
		if (!Actor)
		{
			PendingRebuildActors.Remove(WeakActor);
			continue;
		}

		if (IsValid(Actor->GetLevel()))
		{
			Actor->ExecuteRebuildGeneratedMeshIfPending();
		}

		// Re-resolve (the callback may have destroyed the actor). Actors that still want a rebuild
		// (frozen or not ready yet) stay queued and retry next tick.
		Actor = WeakActor.Get();
		if (!Actor || !Actor->WantsGeneratedMeshRebuild())
		{
			PendingRebuildActors.Remove(WeakActor);
		}
	}
}

TStatId URealtimeMeshSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(URealtimeMeshSubsystem, STATGROUP_Tickables);
}

bool URealtimeMeshSubsystem::RegisterGeneratedMeshActor(ARealtimeMeshActor* Actor)
{
	if (GetWorld() && bInitialized)
	{
		// Pick up a rebuild requested before registration (e.g. from OnConstruction).
		if (Actor && Actor->WantsGeneratedMeshRebuild())
		{
			PendingRebuildActors.Add(Actor);
		}
		return true;
	}
	return false;
}

void URealtimeMeshSubsystem::UnregisterGeneratedMeshActor(ARealtimeMeshActor* Actor)
{
	if (GetWorld() && bInitialized)
	{
		PendingRebuildActors.Remove(Actor);
	}
}

void URealtimeMeshSubsystem::MarkActorRebuildPending(ARealtimeMeshActor* Actor)
{
	// Frozen actors wait outside the queue, so the tick doesn't walk them; SetFrozen brings them back.
	if (Actor && Actor->WantsGeneratedMeshRebuild() && GetWorld() && bInitialized)
	{
		PendingRebuildActors.Add(Actor);
	}
}

URealtimeMeshSubsystem* URealtimeMeshSubsystem::GetInstance(UWorld* World)
{
	return World ? World->GetSubsystem<URealtimeMeshSubsystem>() : nullptr;
}

void RealtimeMesh::FRealtimeMeshEndOfFrameUpdateManager::OnPreSendAllEndOfFrameUpdates(UWorld* World)
{
	// Fires once per ticking world. Only process this world's meshes (so PIE meshes don't update during
	// the editor world's tick, and vice versa), plus the invalid-world bucket.
	TArray<FRealtimeMeshWeakPtr> MeshesForThisWorld;
	{
		FScopeLock Lock(&SyncRoot);

		// Bucket meshes marked from worker threads (resolving the world needs the game thread).
		for (const FRealtimeMeshWeakPtr& MeshWeak : UnresolvedMeshes)
		{
			TWeakObjectPtr<UWorld> OwningWorld;
			if (FRealtimeMeshPtr Mesh = MeshWeak.Pin())
			{
				if (URealtimeMesh* OwningMesh = Mesh->GetContext()->GetOwningMesh())
				{
					OwningWorld = OwningMesh->GetWorld();
				}
				MeshesToUpdateByWorld.FindOrAdd(OwningWorld).Add(MeshWeak);
			}
		}
		UnresolvedMeshes.Reset();

		TSet<FRealtimeMeshWeakPtr> ThisWorldBucket;
		if (MeshesToUpdateByWorld.RemoveAndCopyValue(TWeakObjectPtr<UWorld>(World), ThisWorldBucket))
		{
			MeshesForThisWorld.Append(ThisWorldBucket.Array());
		}

		// Drain the invalid-world bucket (standalone assets, destroyed worlds) so nothing is stranded.
		for (auto It = MeshesToUpdateByWorld.CreateIterator(); It; ++It)
		{
			if (!It->Key.IsValid())
			{
				MeshesForThisWorld.Append(It->Value.Array());
				It.RemoveCurrent();
			}
		}
	}

	for (const auto& MeshWeak : MeshesForThisWorld)
	{
		if (auto Mesh = MeshWeak.Pin())
		{
			Mesh->ProcessEndOfFrameUpdates();
		}
	}
}

RealtimeMesh::FRealtimeMeshEndOfFrameUpdateManager::~FRealtimeMeshEndOfFrameUpdateManager()
{
	if (EndOfFrameUpdateHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickEnd.Remove(EndOfFrameUpdateHandle);
		EndOfFrameUpdateHandle.Reset();
	}
}

void RealtimeMesh::FRealtimeMeshEndOfFrameUpdateManager::MarkComponentForUpdate(const RealtimeMesh::FRealtimeMeshWeakPtr& InMesh)
{
	// After shutdown teardown, late GC-purged callers reach here via Get()'s fallback; no-op.
	if (TLazySingleton<FRealtimeMeshEndOfFrameUpdateManager>::TryGet() == nullptr)
	{
		return;
	}

	// Resolve the owning world now; that's only GC-safe on the game thread, so worker-thread marks
	// go to UnresolvedMeshes and are bucketed on the next tick.
	const bool bCanResolveWorld = IsInGameThread();
	TWeakObjectPtr<UWorld> OwningWorld;
	if (bCanResolveWorld)
	{
		if (FRealtimeMeshPtr Mesh = InMesh.Pin())
		{
			if (URealtimeMesh* OwningMesh = Mesh->GetContext()->GetOwningMesh())
			{
				OwningWorld = OwningMesh->GetWorld();
			}
		}
	}

	FScopeLock Lock(&SyncRoot);
	if (!EndOfFrameUpdateHandle.IsValid())
	{

		// Not OnWorldPreSendAllEndOfFrameUpdates: on dedicated servers that only fires about every 60 seconds.
		// Not OnWorldPostActorTick: UWorld::Tick skips it while actors don't tick (a paused world), which would
		// hold pending collision updates and their futures until unpause.
		EndOfFrameUpdateHandle = FWorldDelegates::OnWorldTickEnd.AddLambda([this](UWorld* World, ELevelTick TickType, float DeltaSeconds) { OnPreSendAllEndOfFrameUpdates(World); });

		// Tear the singleton down on engine exit so its tick delegate doesn't dangle.
		FCoreDelegates::OnEnginePreExit.AddStatic([]() { TLazySingleton<FRealtimeMeshEndOfFrameUpdateManager>::TearDown(); });
	}

	if (bCanResolveWorld)
	{
		MeshesToUpdateByWorld.FindOrAdd(OwningWorld).Add(InMesh);
	}
	else
	{
		UnresolvedMeshes.Add(InMesh);
	}
}

void RealtimeMesh::FRealtimeMeshEndOfFrameUpdateManager::ClearComponentForUpdate(const RealtimeMesh::FRealtimeMeshWeakPtr& InMesh)
{
	// No-op after shutdown teardown (see MarkComponentForUpdate).
	if (TLazySingleton<FRealtimeMeshEndOfFrameUpdateManager>::TryGet() == nullptr)
	{
		return;
	}

	// The owning world may have changed since marking, so check every bucket.
	FScopeLock Lock(&SyncRoot);
	UnresolvedMeshes.Remove(InMesh);
	for (auto It = MeshesToUpdateByWorld.CreateIterator(); It; ++It)
	{
		if (It->Value.Remove(InMesh) > 0 && It->Value.Num() == 0)
		{
			It.RemoveCurrent();
		}
	}
}

RealtimeMesh::FRealtimeMeshEndOfFrameUpdateManager& RealtimeMesh::FRealtimeMeshEndOfFrameUpdateManager::Get()
{
	// After teardown, TLazySingleton::Get() would hit a fatal check, so late callers during final GC
	// get a fallback whose Mark/Clear no-op.
	if (FRealtimeMeshEndOfFrameUpdateManager* Existing = TLazySingleton<FRealtimeMeshEndOfFrameUpdateManager>::TryGet())
	{
		return *Existing;
	}

	static FRealtimeMeshEndOfFrameUpdateManager ShutdownFallback;
	return ShutdownFallback;
}









