// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Simple/RealtimeMeshExample_Simple_FastUpdate.h"
#include "RealtimeMeshSimple.h"
#include "Core/RealtimeMeshBuilder.h"
#include "Mesh/RealtimeMeshBasicShapeTools.h"
#include "Core/RealtimeMeshBufferSetConfig.h"

using namespace RealtimeMesh;

namespace
{
	// Single buffer set, reused across the build + every animated update.
	FRealtimeMeshBufferSetKey GetGroupKey()
	{
		return FRealtimeMeshBufferSetKey::Create(0, FName("FastUpdate"));
	}

	// A radial sine wave; same function used to build and to animate so the surface
	// is continuous. Time = 0 gives the flat-ish initial state.
	float WaveZ(float XPos, float YPos, float Time)
	{
		const float Distance = FMath::Sqrt(XPos * XPos + YPos * YPos);
		return FMath::Sin(Distance * 0.06f - Time) * 25.0f;
	}
}

ARealtimeMeshExample_Simple_FastUpdate::ARealtimeMeshExample_Simple_FastUpdate()
{
	// This example animates, so opt back into ticking (the base class disables it by default).
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	Description = NSLOCTEXT("RealtimeMeshExamples", "Simple_FastUpdate",
		"URealtimeMeshSimple: a Dynamic grid animated in place via EditMeshInPlace / "
		"EditMeshInPlaceRanged (fast path: no realloc, no republish).");
}

void ARealtimeMeshExample_Simple_FastUpdate::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
	RealtimeMesh->SetupMaterialSlot(0, "DefaultMaterial");

	BuildInitialMesh();

	// Apply one frame so the mesh looks alive even before play (and, in MiddleBandRanged
	// mode, so the static-vs-animated regions are already distinguishable in the editor).
	if (Mode == ERealtimeMeshFastUpdateMode::MiddleBandRanged)
	{
		AnimateMiddleBand(0.0f);
	}
	else
	{
		AnimateFullGrid(0.0f);
	}

	VerifyMeshBuilt();
}

void ARealtimeMeshExample_Simple_FastUpdate::BeginPlay()
{
	Super::BeginPlay();
	AccumulatedTime = 0.0f;
}

void ARealtimeMeshExample_Simple_FastUpdate::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (!bEnableAnimation)
	{
		return;
	}

	AccumulatedTime += DeltaTime * AnimationSpeed;

	if (Mode == ERealtimeMeshFastUpdateMode::MiddleBandRanged)
	{
		AnimateMiddleBand(AccumulatedTime);
	}
	else
	{
		AnimateFullGrid(AccumulatedTime);
	}
}

void ARealtimeMeshExample_Simple_FastUpdate::BuildInitialMesh()
{
	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->TryGetRealtimeMeshAs<URealtimeMeshSimple>();
	if (!RealtimeMesh)
	{
		return;
	}

	// A flat grid; the in-place updates drive Z from here on. Its vertices come in rows, which is what lets
	// AnimateMiddleBand update a band of rows as one contiguous vertex range.
	FRealtimeMeshStreamSet StreamSet;
	URealtimeMeshBasicShapeTools::AppendGridMesh(StreamSet, FVector2f(GridSize * Spacing * 0.5f), FIntPoint(GridSize, GridSize));

	// Dynamic draw type → BUF_Dynamic buffers → the in-place fast path is eligible.
	RealtimeMesh->CreateBufferSet(GetGroupKey(), MoveTemp(StreamSet), FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Dynamic));
}

void ARealtimeMeshExample_Simple_FastUpdate::AnimateFullGrid(float Time)
{
	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->TryGetRealtimeMeshAs<URealtimeMeshSimple>();
	if (!RealtimeMesh)
	{
		return;
	}

	// EditMeshInPlace edits the CPU streams in place; on a Dynamic group the changed
	// streams are then uploaded into the existing GPU buffers with no reallocation.
	RealtimeMesh->EditMeshInPlace(GetGroupKey(), [Time](FRealtimeMeshStreamSet& Streams) -> TSet<FRealtimeMeshStreamKey>
	{
		FRealtimeMeshStream* Positions = Streams.Find(FRealtimeMeshStreams::Position);
		if (!Positions)
		{
			return {};
		}

		TRealtimeMeshStreamBuilder<FVector3f, void> Position(*Positions);
		for (int32 Index = 0; Index < Position.Num(); ++Index)
		{
			FVector3f Vertex = Position.GetValue(Index);
			Vertex.Z = WaveZ(Vertex.X, Vertex.Y, Time);
			Position.Set(Index, Vertex);
		}

		return { FRealtimeMeshStreams::Position };
	});
}

void ARealtimeMeshExample_Simple_FastUpdate::AnimateMiddleBand(float Time)
{
	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->TryGetRealtimeMeshAs<URealtimeMeshSimple>();
	if (!RealtimeMesh)
	{
		return;
	}

	const int32 Width = GridSize + 1;

	// Middle third of the rows. Row-major layout → a contiguous vertex element range.
	const int32 FirstRow = GridSize / 3;
	const int32 LastRow = GridSize - GridSize / 3;          // exclusive
	const int32 VertexStart = FirstRow * Width;
	const int32 VertexEnd = LastRow * Width;                 // half-open [start, end)

	// EditMeshInPlaceRanged uploads only the returned element range. The top and bottom
	// bands are never written, so they stay flat, which makes the partial update visible.
	RealtimeMesh->EditMeshInPlaceRanged(GetGroupKey(),
		[Time, VertexStart, VertexEnd](FRealtimeMeshStreamSet& Streams) -> TMap<FRealtimeMeshStreamKey, FInt32Range>
	{
		TMap<FRealtimeMeshStreamKey, FInt32Range> Updated;

		FRealtimeMeshStream* Positions = Streams.Find(FRealtimeMeshStreams::Position);
		if (!Positions)
		{
			return Updated;
		}

		TRealtimeMeshStreamBuilder<FVector3f, void> Position(*Positions);
		for (int32 Index = VertexStart; Index < VertexEnd; ++Index)
		{
			FVector3f Vertex = Position.GetValue(Index);
			Vertex.Z = WaveZ(Vertex.X, Vertex.Y, Time);
			Position.Set(Index, Vertex);
		}

		Updated.Add(FRealtimeMeshStreams::Position, FInt32Range(VertexStart, VertexEnd));
		return Updated;
	});
}
