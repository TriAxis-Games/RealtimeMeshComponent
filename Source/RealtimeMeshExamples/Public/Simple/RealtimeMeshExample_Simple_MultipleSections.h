// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_MultipleSections.generated.h"

/**
 * Several tiles in one StreamSet, split into sections by poly group, each on its own
 * material slot. This is the usual way to render one mesh with many materials.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_MultipleSections : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_MultipleSections();

protected:
	virtual void OnGenerateMesh_Implementation() override;
};
