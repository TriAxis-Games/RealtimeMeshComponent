// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_ComputeIndirect.generated.h"

/**
 * GPU-driven indirect draw. Builds a 12-triangle box in a compute-writable section
 * group and draws only the first VisibleTriangles, in one of two ways:
 *   - bUseIndirect = true:  the full geometry stays bound and an FRHIDrawIndexedIndirectParameters
 *     buffer (CPU-initialized here; normally written by a compute shader) supplies the index count.
 *   - bUseIndirect = false: the section's CPU stream range is shrunk instead (normal draw).
 *
 * Both must render the same partial box. Needs a real RHI, so check it in PIE.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_ComputeIndirect : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_ComputeIndirect();

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;

	/** Half-extent of the box. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Example")
	FVector3f BoxRadius = FVector3f(100.0f);

	/** How many of the box's 12 triangles to draw. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Example", meta = (ClampMin = "0", ClampMax = "12"))
	int32 VisibleTriangles = 6;

	/** true: limit the draw with a GPU indirect-args buffer. false: limit it with the CPU stream range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Example")
	bool bUseIndirect = true;

private:
	void ApplyDrawLimit();
};
