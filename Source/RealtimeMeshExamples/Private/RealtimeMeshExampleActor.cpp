// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshExampleActor.h"
#include "RealtimeMeshExamples.h"
#include "RealtimeMeshComponent.h"
#include "RealtimeMesh.h"
#include "Data/RealtimeMeshData.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshUpdateBuilder.h"

ARealtimeMeshExampleActor::ARealtimeMeshExampleActor()
{
	// Most examples never tick; the animated ones opt back in in their own constructors.
	PrimaryActorTick.bCanEverTick = false;
}

void ARealtimeMeshExampleActor::VerifyMeshBuilt() const
{
	const URealtimeMeshComponent* Component = GetRealtimeMeshComponent();
	const URealtimeMesh* Mesh = Component ? Component->GetRealtimeMesh() : nullptr;

	if (!ensureMsgf(Mesh != nullptr, TEXT("%s: no RealtimeMesh was initialized"), *GetName()))
	{
		UE_LOG(LogRealtimeMeshExamples, Warning, TEXT("%s did not initialize a RealtimeMesh"), *GetName());
		return;
	}

	// GetLocalBounds() reports a unit sphere for an empty mesh, so look for actual geometry.
	bool bHasGeometry = false;
	{
		const RealtimeMesh::FRealtimeMeshRef MeshData = Mesh->GetMesh();
		RealtimeMesh::FRealtimeMeshAccessContext Context(MeshData);
		MeshData->ProcessLODs(Context, [&](const RealtimeMesh::FRealtimeMeshLOD& LOD)
		{
			bHasGeometry |= LOD.GetBufferSetKeys(Context).Num() > 0;
		});
		const TOptional<FBoxSphereBounds3f> Bounds = MeshData->GetLocalBounds(Context);
		bHasGeometry &= Bounds.IsSet() && Bounds->SphereRadius > 0.0f;
	}
	if (!ensureMsgf(bHasGeometry, TEXT("%s: mesh has no geometry"), *GetName()))
	{
		UE_LOG(LogRealtimeMeshExamples, Warning, TEXT("%s built a mesh with no geometry"), *GetName());
	}
}
