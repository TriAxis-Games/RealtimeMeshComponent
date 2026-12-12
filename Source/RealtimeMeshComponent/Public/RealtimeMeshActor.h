// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RealtimeMeshComponent.h"
#include "Mesh/RealtimeMeshBlueprintMeshBuilder.h"
#include "RealtimeMeshActor.generated.h"

UCLASS(ConversionRoot, ComponentWrapperClass, ClassGroup=RealtimeMesh, meta = (ChildCanTick))
class REALTIMEMESHCOMPONENT_API ARealtimeMeshActor : public AActor
{
	GENERATED_BODY()

protected:
	UPROPERTY(Category = "RealtimeMesh|Actor", VisibleAnywhere, BlueprintReadOnly,
		meta = (ExposeFunctionCategories = "Mesh,Rendering,Physics,Components|StaticMesh", AllowPrivateAccess = "true"))
	TObjectPtr<class URealtimeMeshComponent> RealtimeMeshComponent;

public:

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Actor")
	URealtimeMeshStream* MakeStream(const FRealtimeMeshStreamKey& StreamKey, ERealtimeMeshSimpleStreamType StreamType, int32 NumElements);
	
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Actor")
	URealtimeMeshStreamSet* MakeStreamSet();
	
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Actor")
	URealtimeMeshLocalBuilder* MakeMeshBuilder(ERealtimeMeshSimpleStreamConfig WantedTangents = ERealtimeMeshSimpleStreamConfig::Normal,
		ERealtimeMeshSimpleStreamConfig WantedTexCoords = ERealtimeMeshSimpleStreamConfig::Normal,
		bool bWants32BitIndices = false,
		ERealtimeMeshSimpleStreamConfig WantedPolyGroupType = ERealtimeMeshSimpleStreamConfig::None,
		bool bWantsColors = true, int32 WantedTexCoordChannels = 1, bool bKeepExistingData = true);


	/**
	 * If true, construction only asks for a rebuild, and OnGenerateMesh builds the mesh on the world's
	 * next tick, once however many times construction ran (editor, PIE and game worlds, paused or not).
	 * Construction runs when the actor is spawned or placed, after every property edit and undo, when a
	 * drag in the editor ends and, in a Blueprint with "Run Construction Script on Drag" on (the default),
	 * on every mouse move during the drag. The mesh doesn't exist until that tick: an actor spawned
	 * during play builds it after BeginPlay.
	 */
	UPROPERTY(Category = "RealtimeMesh|Actor", EditAnywhere, BlueprintReadWrite)
	bool bDeferGeneration = false;
	
	/**
	 * If true, deferred rebuilds wait: OnGenerateMesh isn't called until this is cleared, and then runs once
	 * if a rebuild was asked for meanwhile. Clear it with SetFrozen (setting it in Blueprint does; editing it in
	 * the Details panel reruns construction, which asks again); assigning false in C++ leaves a waiting rebuild
	 * until the next construction. The mesh can
	 * still be modified by explicit calls.
	 */
	UPROPERTY(Category = "RealtimeMesh|Actor", EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetFrozen)
	bool bFrozen = false;

	/**
	 * If true, the component's mesh is detached (set to null) before OnGenerateMesh is called, so OnGenerateMesh
	 * must create a new mesh object each rebuild, for example with InitializeRealtimeMesh. Turn it off to keep the
	 * existing mesh and update it in place (fetch it with GetRealtimeMesh; InitializeRealtimeMesh always creates
	 * a new one).
	 */
	UPROPERTY(Category = "RealtimeMesh|Actor|Advanced", EditAnywhere, BlueprintReadWrite)
	bool bResetOnRebuild = true;

public:
	ARealtimeMeshActor();
	virtual ~ARealtimeMeshActor() override;

	UFUNCTION(Category = "RealtimeMesh|Actor", BlueprintCallable)
	URealtimeMeshComponent* GetRealtimeMeshComponent() const { return RealtimeMeshComponent; }

	/**
	 * Builds the mesh when Defer Generation is on: called on the world tick after construction, and
	 * after the component's mesh is cleared when Reset On Rebuild is on. Build the mesh here instead of
	 * in the Construction Script. A rebuild asked for from in here runs on the next tick, so one that always
	 * asks for another regenerates the mesh every tick.
	 */
	UFUNCTION(BlueprintNativeEvent, CallInEditor, Category = "RealtimeMesh|Actor")
	void OnGenerateMesh();

	virtual void OnGenerateMesh_Implementation()
	{
	}


	/** Calls OnGenerateMesh if a rebuild is pending (e.g. from OnConstruction). */
	virtual void ExecuteRebuildGeneratedMeshIfPending();

	/** True if a deferred rebuild is queued and can run (not frozen); the subsystem keeps the actor queued while true. */
	bool WantsGeneratedMeshRebuild() const
	{
		return bDeferGeneration && !bFrozen && bGeneratedMeshRebuildPending && IsValid(RealtimeMeshComponent);
	}

	/** Sets bFrozen. Unfreezing runs a rebuild asked for while frozen on the next tick. */
	UFUNCTION(BlueprintSetter, Category = "RealtimeMesh|Actor")
	void SetFrozen(bool bNewFrozen);

public:
	//~ Begin UObject/AActor Interface
	virtual void BeginPlay() override;
	virtual void PostLoad() override;
	virtual void PostActorCreated() override;
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Destroyed() override;

	// Called when the actor's sublevel is hidden/shown.
	virtual void PreRegisterAllComponents() override;
	virtual void PostUnregisterAllComponents() override;

#if WITH_EDITOR
	virtual void PostEditUndo() override;
#endif

protected:
	// Set in OnConstruction; cleared once ExecuteRebuildGeneratedMeshIfPending calls OnGenerateMesh.
	bool bGeneratedMeshRebuildPending = false;

	// Registered with URealtimeMeshSubsystem, which runs the rebuilds.
	bool bIsRegisteredWithGenerationManager = false;

	void RegisterWithGenerationManager();
	void UnregisterWithGenerationManager();

	void MarkGeneratedMeshRebuildPending();
};