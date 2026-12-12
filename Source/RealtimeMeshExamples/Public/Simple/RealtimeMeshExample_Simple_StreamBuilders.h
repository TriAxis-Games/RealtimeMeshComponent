// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_StreamBuilders.generated.h"

/**
 * HelloTriangle built with one TRealtimeMeshStreamBuilder per stream instead of
 * TRealtimeMeshBuilderLocal. Each buffer is an independent stream, and the type you
 * work in can differ from the stored type (e.g. full-precision tangents stored packed).
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_StreamBuilders : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_StreamBuilders();

protected:
	virtual void OnGenerateMesh_Implementation() override;
};
