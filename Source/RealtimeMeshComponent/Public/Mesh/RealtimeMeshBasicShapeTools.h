// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RealtimeMeshBasicShapeTools.generated.h"

namespace RealtimeMesh
{
	struct FRealtimeMeshStreamSet;
}

class URealtimeMeshStreamSet;

/**
 * Appends simple shapes to a stream set. Every shape:
 * - is built around the origin, then moved by its transform (scaled, mirrored or rotated shapes keep
 *   unit normals that face out),
 * - adds normals, tangents, one UV channel and a vertex color, adapting to stream types the set already has,
 * - puts its triangles in poly group NewPolyGroup (adding a PolyGroups stream when the group isn't 0),
 * - winds its triangles to face out: for triangle (P0, P1, P2), Cross(P2 - P0, P1 - P0) points out,
 * - has tangents that point along +U with the bitangent along +V, so normal maps aren't mirrored,
 * - starts a set that has no Triangles stream with 16-bit indices, or 32-bit ones if the shape needs them.
 *   An existing Triangles stream keeps its type: if its 16-bit indices can't reach the new vertices, the
 *   shape logs an error and adds nothing, so give the set a 32-bit Triangles stream first when it will grow.
 * One call adds at most 16,777,216 vertices and 33,554,432 triangles; a bigger shape logs an error and
 * adds nothing. Don't call these while a mesh builder (TRealtimeMeshBuilderLocal, FRealtimeMeshDynamicBuilder)
 * is bound to the same stream set: create the builder after the shapes, or let it go out of scope first.
 */
UCLASS(meta=(ScriptName="RealtimeMeshBasicShapeTools"))
class REALTIMEMESHCOMPONENT_API URealtimeMeshBasicShapeTools : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	/** Appends a box with half-extents BoxRadius: 24 vertices (4 per face, so each face has its own normal) and 12 triangles. */
	static void AppendBoxMesh(RealtimeMesh::FRealtimeMeshStreamSet& StreamSet, FVector3f BoxRadius, FTransform3f BoxTransform = FTransform3f::Identity, int32 NewPolyGroup = 0, FColor Color = FColor::White);

	/**
	 * Appends a box (given as half-extents) to a Blueprint stream set, optionally tagged
	 * into a poly group. Returns the same stream set for call chaining.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|MeshData", DisplayName = "Append Box Mesh", meta = (BoxRadius = "50,50,50"))
	static URealtimeMeshStreamSet* AppendBoxMesh(URealtimeMeshStreamSet* StreamSet, FVector BoxRadius, FTransform BoxTransform, int32 NewPolyGroup = 0, FLinearColor Color = FLinearColor::White);

	/**
	 * Appends a flat grid in the XY plane, facing +Z, from -GridRadius to +GridRadius, split into NumCells
	 * cells (each at least 1). Vertices come in rows of constant Y, starting at -Y, each row running from -X
	 * to +X: (NumCells.X + 1) * (NumCells.Y + 1) of them, so vertex X + Y * (NumCells.X + 1) is at column X,
	 * row Y. UVs run from 0 to 1 across the grid, U along X and V along Y. Each cell is two triangles, split
	 * from its -X -Y corner to its +X +Y corner. To shape the surface, move the vertices afterwards.
	 */
	static void AppendGridMesh(RealtimeMesh::FRealtimeMeshStreamSet& StreamSet, FVector2f GridRadius, FIntPoint NumCells, FTransform3f GridTransform = FTransform3f::Identity, int32 NewPolyGroup = 0, FColor Color = FColor::White);

	/**
	 * Appends a flat grid (given as half-extents, facing +Z) split into NumCells cells to a Blueprint
	 * stream set, optionally tagged into a poly group. Returns the same stream set for call chaining.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|MeshData", DisplayName = "Append Grid Mesh", meta = (GridRadius = "(X=100.000000,Y=100.000000)", NumCells = "(X=10,Y=10)"))
	static URealtimeMeshStreamSet* AppendGridMesh(URealtimeMeshStreamSet* StreamSet, FVector2D GridRadius, FIntPoint NumCells, FTransform GridTransform, int32 NewPolyGroup = 0, FLinearColor Color = FLinearColor::White);

	/**
	 * Appends a UV sphere: NumSegments slices around Z (at least 3) and NumRings bands from the +Z pole to
	 * the -Z pole (at least 2). Vertices come in rings starting at +Z, (NumSegments + 1) * (NumRings + 1) of
	 * them: the seam and the poles repeat so each copy can have its own UV. U runs from 0 to 1 around the
	 * sphere (increasing to the right seen from outside, starting at +X) and V from 0 at +Z to 1 at -Z.
	 */
	static void AppendSphereMesh(RealtimeMesh::FRealtimeMeshStreamSet& StreamSet, float Radius, int32 NumSegments = 32, int32 NumRings = 16, FTransform3f SphereTransform = FTransform3f::Identity, int32 NewPolyGroup = 0, FColor Color = FColor::White);

	/**
	 * Appends a UV sphere with NumSegments slices around Z and NumRings bands from pole to pole to a
	 * Blueprint stream set, optionally tagged into a poly group. Returns the same stream set for call chaining.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|MeshData", DisplayName = "Append Sphere Mesh", meta = (Radius = "50.0", NumSegments = "32", NumRings = "16"))
	static URealtimeMeshStreamSet* AppendSphereMesh(URealtimeMeshStreamSet* StreamSet, float Radius, int32 NumSegments, int32 NumRings, FTransform SphereTransform, int32 NewPolyGroup = 0, FLinearColor Color = FLinearColor::White);

	static void AppendMesh(RealtimeMesh::FRealtimeMeshStreamSet& TargetMeshData, const RealtimeMesh::FRealtimeMeshStreamSet& MeshDataToAdd, const FTransform3f& Transform = FTransform3f::Identity, bool bSkipMissingStreams = false);

};
