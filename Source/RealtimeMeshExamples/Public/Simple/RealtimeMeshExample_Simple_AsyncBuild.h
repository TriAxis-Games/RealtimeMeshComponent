// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExample_Simple_AsyncBuild.generated.h"

/**
 * Builds the StreamSet on a worker thread and applies it on the game thread, the
 * recommended pattern for heavy procedural geometry. Uses DoOnAsyncThread and
 * ContinueOnGameThread.
 *
 * Runs in BeginPlay rather than OnConstruction so editing in the editor doesn't
 * restart it; play in PIE to see it populate.
 */
UCLASS()
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_AsyncBuild : public ARealtimeMeshExampleActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_AsyncBuild();

protected:
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
};
