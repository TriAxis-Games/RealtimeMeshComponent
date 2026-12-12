// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_VertexColors.generated.h"

class URealtimeMeshSimple;

/**
 * Per-vertex colors four ways: a rainbow grid, an RGB-cornered box, a radial gradient
 * disc and a height-gradient cylinder. Needs a material that uses vertex color.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_VertexColors : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_VertexColors();

protected:
	virtual void OnGenerateMesh_Implementation() override;

private:
	void CreateRainbowGrid(URealtimeMeshSimple* RealtimeMesh, const FVector3f& Offset);
	void CreateRGBCornerBox(URealtimeMeshSimple* RealtimeMesh, const FVector3f& Offset);
	void CreateRadialGradientPlane(URealtimeMeshSimple* RealtimeMesh, const FVector3f& Offset);
	void CreateHeightGradientMesh(URealtimeMeshSimple* RealtimeMesh, const FVector3f& Offset);
};
