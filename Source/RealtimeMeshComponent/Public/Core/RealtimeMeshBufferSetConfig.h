// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreFwd.h"
#include "UObject/ObjectMacros.h"
#include "RealtimeMeshBufferSetConfig.generated.h"

/* How a buffer set's sections are drawn.
 * Static: through cached static mesh batches, the cheapest to draw. Replacing its buffers makes the scene gather
 * those batches again; in-place writes (with bCPUWritable) keep them.
 * Dynamic: gathered every frame, which costs a little more to draw, but new data switches in between frames and
 * the buffers always take in-place writes. Use it for geometry that changes often.
 */
UENUM(BlueprintType)
enum class ERealtimeMeshSectionDrawType : uint8
{
	Static,
	Dynamic,
};

USTRUCT(BlueprintType)
struct FRealtimeMeshBufferSetConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="RealtimeMesh|BufferSet|Config", AdvancedDisplay)
	ERealtimeMeshSectionDrawType DrawType;

	/* Allocate GPU buffers with UAV support so compute passes can write into them, whatever the DrawType. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="RealtimeMesh|BufferSet|Config", AdvancedDisplay)
	bool bComputeWritable;

	/* Build ray tracing geometry (a BLAS) for this buffer set while ray tracing is enabled. Turning it off releases an
	 * existing BLAS and saves its memory for meshes that never need to appear in ray tracing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="RealtimeMesh|BufferSet|Config", AdvancedDisplay)
	bool bGenerateRayTracingGeometry;

	/* Give a Static buffer set GPU buffers the CPU can write into, as Dynamic ones always have, so in-place edits
	 * (EditMeshInPlace and the like) overwrite the existing buffers. The Static draw path then keeps its cached draw
	 * commands while the vertices change, which suits meshes animated by editing their vertices. A mesh with Lumen
	 * cards still takes Static changes as full updates. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="RealtimeMesh|BufferSet|Config", AdvancedDisplay)
	bool bCPUWritable;

	FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType InDrawType = ERealtimeMeshSectionDrawType::Static, bool bInComputeWritable = false,
		bool bInGenerateRayTracingGeometry = true, bool bInCPUWritable = false)
		: DrawType(InDrawType)
		, bComputeWritable(bInComputeWritable)
		, bGenerateRayTracingGeometry(bInGenerateRayTracingGeometry)
		, bCPUWritable(bInCPUWritable)
	{ }

	/* Whether the buffers take in-place writes: always for Dynamic, with bCPUWritable for Static. */
	bool IsCPUWritable() const { return DrawType == ERealtimeMeshSectionDrawType::Dynamic || bCPUWritable; }

	bool operator==(const FRealtimeMeshBufferSetConfig& Other) const
	{
		return DrawType == Other.DrawType && bComputeWritable == Other.bComputeWritable
			&& bGenerateRayTracingGeometry == Other.bGenerateRayTracingGeometry && bCPUWritable == Other.bCPUWritable;
	}

	bool operator!=(const FRealtimeMeshBufferSetConfig& Other) const
	{
		return !(*this == Other);
	}

	friend REALTIMEMESHCOMPONENT_API FArchive& operator<<(FArchive& Ar, FRealtimeMeshBufferSetConfig& Config);
};

// Blueprints use a CoreRedirect for the old struct name.
using FRealtimeMeshSectionGroupConfig UE_DEPRECATED(5.8, "Use FRealtimeMeshBufferSetConfig.") = FRealtimeMeshBufferSetConfig;