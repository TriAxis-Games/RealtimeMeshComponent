// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_LODs.generated.h"

/**
 * Multiple LODs, each a box at a different rotation and color so the switches are
 * easy to see. Shows AddLOD, per-LOD screen sizes, and buffer sets keyed per LOD.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_LODs : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_LODs();

protected:
	virtual void OnGenerateMesh_Implementation() override;
};
