// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_BasicShapes.generated.h"

/**
 * Builds three boxes of different sizes and colors with URealtimeMeshBasicShapeTools,
 * each in its own buffer set, without hand-authoring vertices.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_BasicShapes : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_BasicShapes();

protected:
	virtual void OnGenerateMesh_Implementation() override;
};
