// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Simple/RealtimeMeshExample_Simple_HighPoly.h"
#include "RealtimeMeshSimple.h"
#include "Mesh/RealtimeMeshBasicShapeTools.h"

using namespace RealtimeMesh;

ARealtimeMeshExample_Simple_HighPoly::ARealtimeMeshExample_Simple_HighPoly()
{
	bDeferGeneration = true;

	Description = NSLOCTEXT("RealtimeMeshExamples", "Simple_HighPoly",
		"URealtimeMeshSimple: a high-poly sphere in one section (32-bit indices). Raise SubdivisionLevel to stress-test.");
}

void ARealtimeMeshExample_Simple_HighPoly::OnGenerateMesh_Implementation()
{
	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
	RealtimeMesh->SetupMaterialSlot(0, "DefaultMaterial");

	const int32 NumSegments = FMath::Clamp(16 * (1 << SubdivisionLevel), 16, 512);
	const int32 NumRings = FMath::Clamp(8 * (1 << SubdivisionLevel), 8, 256);
	constexpr float Radius = 50.0f;

	// 32-bit indices: past SubdivisionLevel 4 the sphere has more vertices than 16-bit indices can reach.
	// AppendSphereMesh would pick them for an empty set when it needs to; asking up front keeps the format the same
	// at every level.
	FRealtimeMeshStreamSet StreamSet;
	StreamSet.AddStream(FRealtimeMeshStreams::Triangles, GetRealtimeMeshBufferLayout<TIndex3<uint32>>());
	URealtimeMeshBasicShapeTools::AppendSphereMesh(StreamSet, Radius, NumSegments, NumRings);

	// Shade from blue at the bottom to red at the top, for materials that show vertex colors.
	TRealtimeMeshStreamBuilder<FVector3f> Positions(StreamSet.FindChecked(FRealtimeMeshStreams::Position));
	TRealtimeMeshStreamBuilder<FColor> Colors(StreamSet.FindChecked(FRealtimeMeshStreams::Color));
	for (int32 Index = 0; Index < Positions.Num(); Index++)
	{
		const float Height = (Positions.GetValue(Index).Z + Radius) / (Radius * 2.0f);
		Colors.Set(Index, FLinearColor(Height, 0.5f, 1.0f - Height).ToFColor(false));
	}

	RealtimeMesh->CreateBufferSet(FRealtimeMeshBufferSetKey::Create(0, FName("HighPolySphere")), MoveTemp(StreamSet));

	VerifyMeshBuilt();
}
