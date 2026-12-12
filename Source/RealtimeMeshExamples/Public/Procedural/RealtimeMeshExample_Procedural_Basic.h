// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Procedural_Basic.generated.h"

/**
 * URealtimeMeshProcedural mirrors ProceduralMeshComponent's API. Creates a box section
 * the PMC way: parallel arrays of positions, triangles, normals, UVs and colors passed
 * to CreateMeshSection.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Procedural_Basic : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Procedural_Basic();

protected:
	virtual void OnGenerateMesh_Implementation() override;
};
