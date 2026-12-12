// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_DynamicUpdate.generated.h"

/**
 * A grid that ripples with a sine wave, rebuilt and re-sent as a fresh StreamSet
 * every tick. The simplest animated-mesh pattern; see FastUpdate and the
 * Procedural examples for cheaper partial updates.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_DynamicUpdate : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_DynamicUpdate();

	/** Animation speed multiplier. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
	float AnimationSpeed = 1.0f;

	/** Whether the wave animates. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
	bool bEnableAnimation = true;

protected:
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

private:
	void UpdateMesh(float Time);

	float AccumulatedTime = 0.0f;
};
