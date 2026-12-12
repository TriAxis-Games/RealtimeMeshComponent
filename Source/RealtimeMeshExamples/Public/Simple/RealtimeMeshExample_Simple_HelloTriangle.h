// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_HelloTriangle.generated.h"

/**
 * The first example: a single triangle on a URealtimeMeshSimple. Builds a StreamSet,
 * sets up material slots and creates one buffer set. The triangle is added twice,
 * in two poly groups, so it's visible from both sides.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_HelloTriangle : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_HelloTriangle();

protected:
	virtual void OnGenerateMesh_Implementation() override;
};
