// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshActor.h"
#include "RealtimeMeshExampleActor.generated.h"

/**
 * Base for the RealtimeMesh example actors; each shows one feature or workflow. Examples that
 * build their mesh once from their properties do it in OnGenerateMesh, with bDeferGeneration on.
 * Examples whose BeginPlay or Tick works on the mesh build it in OnConstruction, so it exists by
 * then. Either way, an example dropped into a level shows its mesh straight away, except where the
 * example is about building in BeginPlay (Simple_AsyncBuild builds its grid on a worker thread once
 * play starts).
 */
UCLASS(Abstract, ClassGroup = (RealtimeMesh), meta = (ChildCanTick))
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExampleActor : public ARealtimeMeshActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExampleActor();

	/** One-line summary of what this example demonstrates. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Example")
	FText Description;

protected:
	/** Warns and ensures if the mesh is missing or has degenerate bounds, so a broken example shows up in a sweep. */
	void VerifyMeshBuilt() const;
};
