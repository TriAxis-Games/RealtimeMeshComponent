// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshCore.h"
#include "Subsystems/WorldSubsystem.h"
#include "RealtimeMeshSubsystem.generated.h"

class UWorld;
class ARealtimeMeshActor;

/**
 * Runs deferred mesh generation for ARealtimeMeshActors with bDeferGeneration: every actor that
 * asked for a rebuild gets one OnGenerateMesh call on the world's next tick (editor, PIE and game
 * worlds, paused or not), however many times it asked.
 */
UCLASS()
class REALTIMEMESHCOMPONENT_API URealtimeMeshSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	URealtimeMeshSubsystem();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	virtual bool IsTickable() const override;
	virtual bool IsTickableInEditor() const override;
	virtual bool IsTickableWhenPaused() const override;
	virtual void Tick(float DeltaTime) override;

	virtual TStatId GetStatId() const override;

	bool RegisterGeneratedMeshActor(ARealtimeMeshActor* Actor);
	void UnregisterGeneratedMeshActor(ARealtimeMeshActor* Actor);

	// Queues a registered actor for a deferred rebuild. Tick only visits queued actors.
	void MarkActorRebuildPending(ARealtimeMeshActor* Actor);

	static URealtimeMeshSubsystem* GetInstance(UWorld* World);

private:

	TSet<TWeakObjectPtr<ARealtimeMeshActor>> PendingRebuildActors;
	TSharedPtr<class FRealtimeMeshSceneViewExtension> SceneViewExtension;
	bool bInitialized;
};


namespace RealtimeMesh
{
	struct FRealtimeMeshEndOfFrameUpdateManager
	{
	private:
		FCriticalSection SyncRoot;
		// Meshes bucketed by owning world (cached at mark time). The invalid-world bucket (standalone
		// assets, destroyed worlds) is processed on whichever world ticks next.
		TMap<TWeakObjectPtr<UWorld>, TSet<FRealtimeMeshWeakPtr>> MeshesToUpdateByWorld;
		// Marks from off the game thread, where resolving the world isn't GC-safe. Bucketed on the next tick.
		TSet<FRealtimeMeshWeakPtr> UnresolvedMeshes;
		FDelegateHandle EndOfFrameUpdateHandle;

		void OnPreSendAllEndOfFrameUpdates(UWorld* World);

	public:
		~FRealtimeMeshEndOfFrameUpdateManager();

		void MarkComponentForUpdate(const FRealtimeMeshWeakPtr& InMesh);
		void ClearComponentForUpdate(const FRealtimeMeshWeakPtr& InMesh);

		static FRealtimeMeshEndOfFrameUpdateManager& Get();
	};
}