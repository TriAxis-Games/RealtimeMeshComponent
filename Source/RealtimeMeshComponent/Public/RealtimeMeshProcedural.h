// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshManaged.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshSection.h"
#include "Data/RealtimeMeshBufferSet.h"
#include "Core/RealtimeMeshBuilder.h"
#include "Core/RealtimeMeshDataStream.h"
#include "RealtimeMeshProcedural.generated.h"


class URealtimeMeshProcedural;


/**
 * Mirror of FProcMeshTangent (same bFlipTangentY semantic), defined here so RMC
 * doesn't depend on the ProceduralMeshComponent module.
 */
USTRUCT(BlueprintType)
struct REALTIMEMESHCOMPONENT_API FRealtimeMeshProceduralTangent
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Procedural")
	FVector TangentX;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Procedural")
	bool bFlipTangentY;

	FRealtimeMeshProceduralTangent()
		: TangentX(FVector::ForwardVector)
		, bFlipTangentY(false)
	{
	}

	FRealtimeMeshProceduralTangent(float X, float Y, float Z)
		: TangentX(X, Y, Z)
		, bFlipTangentY(false)
	{
	}

	FRealtimeMeshProceduralTangent(FVector InTangentX, bool bInFlipTangentY)
		: TangentX(InTangentX)
		, bFlipTangentY(bInFlipTangentY)
	{
	}
};


namespace RealtimeMesh
{
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshProcedural : public FRealtimeMeshManaged
	{
	public:
		FRealtimeMeshProcedural(const FRealtimeMeshContextRef& InContext)
			: FRealtimeMeshManaged(InContext)
		{
		}

		friend class ::URealtimeMeshProcedural;
	};
}


/**
 * Mirrors UProceduralMeshComponent's Blueprint API so PMC users can migrate by
 * find-and-replace. Each section index gets its own buffer set with a single
 * section, so updating one section never touches the others (as in PMC), and
 * draws with the material slot of the same index (created if missing).
 *
 * For flexible stream layouts, polygroup auto-sectioning, or minimum-copy
 * per-frame updates, use URealtimeMeshSimple with the StreamSet API instead.
 */
UCLASS(Blueprintable)
class REALTIMEMESHCOMPONENT_API URealtimeMeshProcedural : public URealtimeMeshManaged
{
	GENERATED_UCLASS_BODY()
public:
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	static URealtimeMeshProcedural* InitializeRealtimeMeshProcedural(URealtimeMeshComponent* Owner);

	TSharedRef<RealtimeMesh::FRealtimeMeshProcedural> GetProceduralMeshData() const
	{
		return StaticCastSharedRef<RealtimeMesh::FRealtimeMeshProcedural>(GetMesh());
	}

	/**
	 * Create a mesh section. Replaces any existing section at the same index.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural",
		meta = (DisplayName = "Create Mesh Section", AutoCreateRefTerm = "Normals,UV0,VertexColors,Tangents"))
	void CreateMeshSection(int32 SectionIndex,
						   const TArray<FVector>& Vertices,
						   const TArray<int32>& Triangles,
						   const TArray<FVector>& Normals,
						   const TArray<FVector2D>& UV0,
						   const TArray<FColor>& VertexColors,
						   const TArray<FRealtimeMeshProceduralTangent>& Tangents,
						   bool bCreateCollision = false);

	/**
	 * Create a mesh section with linear-color vertex colors and 4 UV channels.
	 *
	 * bSRGBConversion: false (default) passes values unchanged to the material's
	 * Vertex Color node; true makes the stored color match the swatch.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural",
		meta = (DisplayName = "Create Mesh Section (LinearColor)", AutoCreateRefTerm = "Normals,UV0,UV1,UV2,UV3,VertexColors,Tangents", AdvancedDisplay = "UV1,UV2,UV3,bSRGBConversion"))
	void CreateMeshSection_LinearColor(int32 SectionIndex,
									   const TArray<FVector>& Vertices,
									   const TArray<int32>& Triangles,
									   const TArray<FVector>& Normals,
									   const TArray<FVector2D>& UV0,
									   const TArray<FVector2D>& UV1,
									   const TArray<FVector2D>& UV2,
									   const TArray<FVector2D>& UV3,
									   const TArray<FLinearColor>& VertexColors,
									   const TArray<FRealtimeMeshProceduralTangent>& Tangents,
									   bool bCreateCollision = false,
									   bool bSRGBConversion = false);

	/**
	 * Update vertex attributes on an existing section; triangles are not modified.
	 * Leave an optional array empty to keep that stream as-is.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural",
		meta = (DisplayName = "Update Mesh Section", AutoCreateRefTerm = "Normals,UV0,VertexColors,Tangents"))
	void UpdateMeshSection(int32 SectionIndex,
						   const TArray<FVector>& Vertices,
						   const TArray<FVector>& Normals,
						   const TArray<FVector2D>& UV0,
						   const TArray<FColor>& VertexColors,
						   const TArray<FRealtimeMeshProceduralTangent>& Tangents);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural",
		meta = (DisplayName = "Update Mesh Section (LinearColor)", AutoCreateRefTerm = "Normals,UV0,UV1,UV2,UV3,VertexColors,Tangents", AdvancedDisplay = "UV1,UV2,UV3,bSRGBConversion"))
	void UpdateMeshSection_LinearColor(int32 SectionIndex,
									   const TArray<FVector>& Vertices,
									   const TArray<FVector>& Normals,
									   const TArray<FVector2D>& UV0,
									   const TArray<FVector2D>& UV1,
									   const TArray<FVector2D>& UV2,
									   const TArray<FVector2D>& UV3,
									   const TArray<FLinearColor>& VertexColors,
									   const TArray<FRealtimeMeshProceduralTangent>& Tangents,
									   bool bSRGBConversion = false);

	/**
	 * Read a section's geometry back into CPU arrays. Optional outputs are left
	 * empty when the section doesn't carry that stream; UV channels past the last
	 * one supplied at creation (or by a later update) come back empty.
	 *
	 * Tangents come back with bFlipTangentY = false: the flip is baked into the
	 * stored basis and can't be recovered.
	 *
	 * Returns false if no section exists at this index.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural",
		meta = (DisplayName = "Get Mesh Section"))
	bool GetMeshSection(int32 SectionIndex,
						TArray<FVector>& Vertices,
						TArray<int32>& Triangles,
						TArray<FVector>& Normals,
						TArray<FVector2D>& UV0,
						TArray<FVector2D>& UV1,
						TArray<FVector2D>& UV2,
						TArray<FVector2D>& UV3,
						TArray<FColor>& VertexColors,
						TArray<FRealtimeMeshProceduralTangent>& Tangents) const;

	/** Remove the section at this index, if any. Index space is not compacted. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	void ClearMeshSection(int32 SectionIndex);

	/** Remove every section. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	void ClearAllMeshSections();

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	void SetMeshSectionVisible(int32 SectionIndex, bool bNewVisibility);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	bool IsMeshSectionVisible(int32 SectionIndex) const;

	/**
	 * As in UProceduralMeshComponent: highest-ever-allocated index plus one,
	 * including holes from ClearMeshSection.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	int32 GetNumSections() const;

	/** Append a convex hull to this mesh's simple-collision shapes. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	void AddCollisionConvexMesh(const TArray<FVector>& ConvexVerts);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	void ClearCollisionConvexMeshes();

	/**
	 * Whether per-poly (complex) collision is also used as simple collision, like
	 * UProceduralMeshComponent::bUseComplexAsSimpleCollision. Set to false if the
	 * mesh has simple collision shapes and is meant to be simulated.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	bool GetUseComplexAsSimpleCollision() const;

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Procedural")
	void SetUseComplexAsSimpleCollision(bool bNewUseComplexAsSimpleCollision);

	virtual void Reset() override;
	virtual void PostLoad() override;

private:
	UPROPERTY(Transient)
	TMap<int32, FRealtimeMeshBufferSetKey> BufferSetByIndex;

	UPROPERTY(Transient)
	int32 MaxAllocatedIndex = 0;

	FRealtimeMeshBufferSetKey AllocateOrGetGroupKey(int32 SectionIndex);
	bool TryGetGroupKey(int32 SectionIndex, FRealtimeMeshBufferSetKey& OutKey) const;
	FRealtimeMeshSectionKey MakeSectionKey(const FRealtimeMeshBufferSetKey& GroupKey) const;
	void EnsureMaterialSlotForSection(int32 SectionIndex);
};
