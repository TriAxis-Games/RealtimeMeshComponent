// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreFwd.h"
#include "UObject/ObjectMacros.h"
#include "RealtimeMeshMaterial.generated.h"

class UMaterialInterface;

/* Named material slot that sections reference by index. */
USTRUCT(BlueprintType)
struct FRealtimeMeshMaterialSlot
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="RealtimeMesh|Material")
	FName SlotName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="RealtimeMesh|Material")
	TObjectPtr<UMaterialInterface> Material;

	FRealtimeMeshMaterialSlot() : SlotName(NAME_None), Material(nullptr) { }

	FRealtimeMeshMaterialSlot(const FName& InSlotName, UMaterialInterface* InMaterial)
		: SlotName(InSlotName), Material(InMaterial) { }
};