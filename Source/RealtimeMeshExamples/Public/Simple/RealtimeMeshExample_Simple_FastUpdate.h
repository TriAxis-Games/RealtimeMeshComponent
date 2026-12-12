// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_FastUpdate.generated.h"

UENUM(BlueprintType)
enum class ERealtimeMeshFastUpdateMode : uint8
{
	/** Ripple every vertex each frame via EditMeshInPlace (whole-stream fast path). */
	FullGridFastInPlace,
	/** Ripple only the middle band of rows via EditMeshInPlaceRanged; the rest stays flat, showing only that range is uploaded. */
	MiddleBandRanged,
};

/**
 * The in-place fast-update paths on URealtimeMeshSimple. Unlike Simple_DynamicUpdate,
 * which re-sends a whole StreamSet each frame, this builds a Dynamic draw-type
 * buffer set once and then animates it with:
 *   - EditMeshInPlace (FullGridFastInPlace): overwrites all positions in place,
 *     with no buffer reallocation.
 *   - EditMeshInPlaceRanged (MiddleBandRanged): uploads only the middle band's
 *     element range.
 *
 * The Dynamic draw type is what makes the fast path possible; a Static group
 * falls back to a full update.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_FastUpdate : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_FastUpdate();

	/** Which fast-update path to demonstrate. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fast Update")
	ERealtimeMeshFastUpdateMode Mode = ERealtimeMeshFastUpdateMode::MiddleBandRanged;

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
	void BuildInitialMesh();

	void AnimateFullGrid(float Time);

	void AnimateMiddleBand(float Time);

	float AccumulatedTime = 0.0f;

	// (GridSize + 1)^2 vertices, row-major, so a span of rows is a contiguous vertex range.
	static constexpr int32 GridSize = 32;
	static constexpr float Spacing = 10.0f;
};
