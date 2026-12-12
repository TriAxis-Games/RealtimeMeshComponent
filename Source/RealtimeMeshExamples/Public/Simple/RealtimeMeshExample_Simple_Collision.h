// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_Collision.generated.h"

UENUM(BlueprintType)
enum class ERealtimeMeshExampleCollisionMode : uint8
{
	/** A flat floor with an explicit simple box collision shape (cheap, analytic). */
	Simple,
	/** A stepped platform using per-triangle (complex-as-simple) collision that follows the surface. */
	Complex
};

/**
 * The two collision setups on URealtimeMeshSimple, chosen with CollisionMode:
 *  - Simple:  a floor with a FRealtimeMeshSimpleGeometry box shape.
 *  - Complex: a stepped platform using complex-as-simple collision, which follows
 *             the rendered triangles exactly.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_Collision : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_Collision();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Collision")
	ERealtimeMeshExampleCollisionMode CollisionMode = ERealtimeMeshExampleCollisionMode::Simple;

protected:
	virtual void OnGenerateMesh_Implementation() override;

private:
	void BuildSimpleCollision();
	void BuildComplexCollision();
};
