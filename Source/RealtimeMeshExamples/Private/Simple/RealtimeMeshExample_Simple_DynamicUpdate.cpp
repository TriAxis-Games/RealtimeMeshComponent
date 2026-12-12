// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Simple/RealtimeMeshExample_Simple_DynamicUpdate.h"
#include "RealtimeMeshSimple.h"
#include "Mesh/RealtimeMeshBasicShapeTools.h"

using namespace RealtimeMesh;

ARealtimeMeshExample_Simple_DynamicUpdate::ARealtimeMeshExample_Simple_DynamicUpdate()
{
	// This example animates, so opt back into ticking (the base class disables it by default).
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	Description = NSLOCTEXT("RealtimeMeshExamples", "Simple_DynamicUpdate",
		"URealtimeMeshSimple: a grid that ripples every frame, rebuilt and sent with CreateOrUpdateBufferSet.");
}

void ARealtimeMeshExample_Simple_DynamicUpdate::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
	RealtimeMesh->SetupMaterialSlot(0, "DefaultMaterial");

	UpdateMesh(0.0f);

	VerifyMeshBuilt();
}

void ARealtimeMeshExample_Simple_DynamicUpdate::BeginPlay()
{
	Super::BeginPlay();
	AccumulatedTime = 0.0f;
}

void ARealtimeMeshExample_Simple_DynamicUpdate::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (bEnableAnimation)
	{
		AccumulatedTime += DeltaTime * AnimationSpeed;
		UpdateMesh(AccumulatedTime);
	}
}

void ARealtimeMeshExample_Simple_DynamicUpdate::UpdateMesh(float Time)
{
	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->TryGetRealtimeMeshAs<URealtimeMeshSimple>();
	if (!RealtimeMesh)
	{
		return;
	}

	constexpr float WaveHeight = 20.0f;
	constexpr float Frequency = 2.0f;

	// A flat 200 x 200 grid of 20 x 20 cells, rebuilt from scratch every frame.
	FRealtimeMeshStreamSet StreamSet;
	URealtimeMeshBasicShapeTools::AppendGridMesh(StreamSet, FVector2f(100.0f, 100.0f), FIntPoint(20, 20));

	// Ripple it outward from the center, and color each vertex by its height.
	TRealtimeMeshStreamBuilder<FVector3f> Positions(StreamSet.FindChecked(FRealtimeMeshStreams::Position));
	TRealtimeMeshStreamBuilder<FColor> Colors(StreamSet.FindChecked(FRealtimeMeshStreams::Color));
	for (int32 Index = 0; Index < Positions.Num(); Index++)
	{
		FVector3f Position = Positions.GetValue(Index);
		const float Distance = FMath::Sqrt(Position.X * Position.X + Position.Y * Position.Y);
		Position.Z = FMath::Sin(Distance * 0.1f * Frequency - Time) * WaveHeight;
		Positions.Set(Index, Position);

		const float ColorValue = (Position.Z + WaveHeight) / (WaveHeight * 2.0f);
		Colors.Set(Index, FLinearColor(ColorValue, 0.5f, 1.0f - ColorValue).ToFColor(false));
	}

	// The first call creates the buffer set; later calls replace its data. Geometry replaced every frame
	// belongs in a Dynamic buffer set: its new data switches in between frames, where a Static one would
	// make the scene gather its static draw commands again on every update. The config only applies when
	// the buffer set is created.
	const FRealtimeMeshBufferSetKey GroupKey = FRealtimeMeshBufferSetKey::Create(0, FName("DynamicMesh"));
	RealtimeMesh->CreateOrUpdateBufferSet(GroupKey, MoveTemp(StreamSet), FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Dynamic));
}
