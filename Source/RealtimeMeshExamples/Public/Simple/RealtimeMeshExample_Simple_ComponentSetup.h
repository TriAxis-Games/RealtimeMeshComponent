// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RealtimeMeshComponent.h"
#include "RealtimeMeshExample_Simple_ComponentSetup.generated.h"

/**
 * Sets up a URealtimeMeshComponent by hand on a plain AActor (root component,
 * mobility, collision profile), which ARealtimeMeshActor normally does for you.
 * Use this pattern when adding a RealtimeMesh to your own actor. It deliberately
 * doesn't derive from ARealtimeMeshExampleActor.
 */
UCLASS(ClassGroup = (RealtimeMesh))
class REALTIMEMESHEXAMPLES_API ARealtimeMeshExample_Simple_ComponentSetup : public AActor
{
	GENERATED_BODY()

public:
	ARealtimeMeshExample_Simple_ComponentSetup();

protected:
	virtual void OnConstruction(const FTransform& Transform) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "RealtimeMesh")
	TObjectPtr<URealtimeMeshComponent> RealtimeMeshComponent;
};
