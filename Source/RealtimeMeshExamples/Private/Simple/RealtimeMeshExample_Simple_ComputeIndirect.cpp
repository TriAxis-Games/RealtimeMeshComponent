// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Simple/RealtimeMeshExample_Simple_ComputeIndirect.h"
#include "RealtimeMeshExamples.h"
#include "RealtimeMeshSimple.h"
#include "RealtimeMesh.h"
#include "Mesh/RealtimeMeshBasicShapeTools.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"

using namespace RealtimeMesh;

namespace
{
	// Deterministic key shared by OnConstruction (build) and BeginPlay (limit).
	FRealtimeMeshBufferSetKey GetComputeIndirectBoxGroupKey()
	{
		return FRealtimeMeshBufferSetKey::Create(FRealtimeMeshLODKey(0), FName("ComputeIndirectBox"));
	}
}

ARealtimeMeshExample_Simple_ComputeIndirect::ARealtimeMeshExample_Simple_ComputeIndirect()
{
	Description = NSLOCTEXT("RealtimeMeshExamples", "Simple_ComputeIndirect",
		"URealtimeMeshSimple: draw only part of a compute-writable box, with the triangle count taken from a GPU "
		"indirect-args buffer or, for comparison, from a shorter CPU stream range. Both draw the same triangles.");
}

void ARealtimeMeshExample_Simple_ComputeIndirect::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
	RealtimeMesh->SetupMaterialSlot(0, "DefaultMaterial");

	FRealtimeMeshStreamSet StreamSet;
	URealtimeMeshBasicShapeTools::AppendBoxMesh(StreamSet, BoxRadius, FTransform3f::Identity, 0, FColor::White);

	const FRealtimeMeshBufferSetKey BoxGroupKey = GetComputeIndirectBoxGroupKey();

	// Compute-writable gives the buffers UAVs, so a compute pass can write the geometry the indirect
	// draw then draws (for example the triangles a GPU culling pass keeps). This example fills the
	// buffers on the CPU; the flag shows the setup such a pass needs.
	const FRealtimeMeshBufferSetConfig Config(ERealtimeMeshSectionDrawType::Static, /*bComputeWritable*/ true);
	RealtimeMesh->CreateBufferSet(BoxGroupKey, MoveTemp(StreamSet), Config);

	VerifyMeshBuilt();
}

void ARealtimeMeshExample_Simple_ComputeIndirect::BeginPlay()
{
	Super::BeginPlay();
	ApplyDrawLimit();
}

void ARealtimeMeshExample_Simple_ComputeIndirect::ApplyDrawLimit()
{
	URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->TryGetRealtimeMeshAs<URealtimeMeshSimple>();
	if (!RealtimeMesh)
	{
		return;
	}

	const FRealtimeMeshBufferSetKey GroupKey = GetComputeIndirectBoxGroupKey();
	const FRealtimeMeshSectionKey SectionKey = FRealtimeMeshSectionKey::CreateForPolyGroup(GroupKey, 0);

	const uint32 NumIndices = static_cast<uint32>(FMath::Clamp(VisibleTriangles, 0, 12)) * 3;

	if (!bUseIndirect)
	{
		// Express the same limit as a normal CPU-counted draw by shrinking the section's index range.
		int32 NumVertices = 0;
		RealtimeMesh->ProcessMesh(GroupKey, [&NumVertices](const FRealtimeMeshStreamSet& Streams)
		{
			NumVertices = Streams.FindChecked(FRealtimeMeshStreams::Position).Num();
		});
		const FRealtimeMeshStreamRange Range(FInt32Range(0, NumVertices), FInt32Range(0, static_cast<int32>(NumIndices)));
		RealtimeMesh->UpdateSectionRange(SectionKey, Range).Next([NumIndices](ERealtimeMeshProxyUpdateStatus Status)
		{
			UE_LOG(LogRealtimeMeshExamples, Log, TEXT("ComputeIndirect example: applied CPU-range limit of %u indices (status %d)."),
				NumIndices, static_cast<int32>(Status));
		});
		return;
	}

	// The args buffer belongs to the render thread's section proxy, so a proxy task sets it there.
	FRealtimeMeshProxyUpdateBuilder Builder;
	Builder.AddSectionTask(SectionKey,
		[NumIndices](FRHICommandListBase& RHICmdList, FRealtimeMeshSectionProxy& Section)
		{
			// FRHIDrawIndexedIndirectParameters layout: IndexCountPerInstance, InstanceCount,
			// StartIndexLocation, BaseVertexLocation, StartInstanceLocation.
			const uint32 Args[] = { NumIndices, 1, 0, 0, 0 };
			FBufferRHIRef ArgsBuffer = FRealtimeMeshSectionProxy::CreateIndirectArgsBuffer(RHICmdList, Args, TEXT("RMC_ExampleIndirectArgs"));
			Section.SetIndirectArgs(ArgsBuffer, 0);
		});

	Builder.Commit(RealtimeMesh->GetMesh()).Next([NumIndices](ERealtimeMeshProxyUpdateStatus Status)
	{
		UE_LOG(LogRealtimeMeshExamples, Log, TEXT("ComputeIndirect example: applied indirect limit of %u indices (status %d)."),
			NumIndices, static_cast<int32>(Status));
	});
}
