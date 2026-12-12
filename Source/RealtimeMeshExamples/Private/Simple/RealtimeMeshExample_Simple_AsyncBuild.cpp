// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Simple/RealtimeMeshExample_Simple_AsyncBuild.h"
#include "RealtimeMeshSimple.h"
#include "Core/RealtimeMeshFuture.h"
#include "Mesh/RealtimeMeshBasicShapeTools.h"

using namespace RealtimeMesh;

namespace
{
	// Pure CPU work with no UObject access, so it's safe on a worker thread.
	FRealtimeMeshStreamSet BuildGridStreamSet()
	{
		constexpr int32 GridSize = 64;

		// A flat 640 x 640 grid of 64 x 64 cells, centered on the actor.
		FRealtimeMeshStreamSet StreamSet;
		URealtimeMeshBasicShapeTools::AppendGridMesh(StreamSet, FVector2f(320.0f, 320.0f), FIntPoint(GridSize, GridSize));

		// Raise it into hills. The grid's vertices come in rows, so vertex Index is at column
		// Index % (GridSize + 1) of row Index / (GridSize + 1).
		TRealtimeMeshStreamBuilder<FVector3f> Positions(StreamSet.FindChecked(FRealtimeMeshStreams::Position));
		for (int32 Index = 0; Index < Positions.Num(); Index++)
		{
			const int32 X = Index % (GridSize + 1);
			const int32 Y = Index / (GridSize + 1);
			FVector3f Position = Positions.GetValue(Index);
			Position.Z = FMath::Sin(X * 0.3f) * FMath::Cos(Y * 0.3f) * 30.0f;
			Positions.Set(Index, Position);
		}

		return StreamSet;
	}
}

ARealtimeMeshExample_Simple_AsyncBuild::ARealtimeMeshExample_Simple_AsyncBuild()
{
	Description = NSLOCTEXT("RealtimeMeshExamples", "Simple_AsyncBuild",
		"URealtimeMeshSimple: build the StreamSet on a worker thread, then commit on the game thread (DoOnAsyncThread + ContinueOnGameThread).");
}

void ARealtimeMeshExample_Simple_AsyncBuild::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	// Initialize the mesh and material here; the geometry itself is built asynchronously in BeginPlay.
	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
	RealtimeMesh->SetupMaterialSlot(0, "DefaultMaterial");
}

void ARealtimeMeshExample_Simple_AsyncBuild::BeginPlay()
{
	Super::BeginPlay();

	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->TryGetRealtimeMeshAs<URealtimeMeshSimple>();
	if (!RealtimeMesh)
	{
		return;
	}

	TWeakObjectPtr<URealtimeMeshSimple> WeakMesh(RealtimeMesh);
	TWeakObjectPtr<ARealtimeMeshExample_Simple_AsyncBuild> WeakThis(this);

	// 1) Build the heavy StreamSet off the game thread.
	TFuture<FRealtimeMeshStreamSet> BuildFuture = DoOnAsyncThread([]()
	{
		return BuildGridStreamSet();
	});

	// 2) Hop back to the game thread to create the buffer set with the finished data.
	ContinueOnGameThread(MoveTemp(BuildFuture), [WeakMesh, WeakThis](TFuture<FRealtimeMeshStreamSet>&& Result)
	{
		if (URealtimeMeshSimple* Mesh = WeakMesh.Get())
		{
			// Consume() moves the finished StreamSet out of the future, so the mesh takes it without a copy.
			Mesh->CreateBufferSet(FRealtimeMeshBufferSetKey::Create(0, FName("AsyncMesh")), Result.Consume());
			if (ARealtimeMeshExample_Simple_AsyncBuild* Self = WeakThis.Get())
			{
				Self->VerifyMeshBuilt();
			}
		}
	});
}
