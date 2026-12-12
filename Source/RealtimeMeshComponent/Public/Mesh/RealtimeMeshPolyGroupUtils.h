// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Core/RealtimeMeshDataStream.h"

struct FRealtimeMeshStreamKey;

namespace RealtimeMesh
{
	struct FRealtimeMeshStream;
	struct FRealtimeMeshStreamSet;
}

/**
 * Polygon-group utilities: organizing triangles by polygon group and deriving
 * per-group stream ranges (what drives polygroup auto-created sections).
 * The RealtimeMeshAlgo namespace name is kept for source compatibility.
 */
namespace RealtimeMeshAlgo
{
	/**
	 * Sorts the triangle (and poly group) streams so that each poly group's
	 * triangles are contiguous, which is required for a single section range per
	 * group. Returns false if the streams are missing or their sizes disagree.
	 */
	REALTIMEMESHCOMPONENT_API bool OrganizeTrianglesByPolyGroup(RealtimeMesh::FRealtimeMeshStream& IndexStream, RealtimeMesh::FRealtimeMeshStream& PolyGroupStream,
	                                                            TArrayView<uint32> OutRemapTable);

	REALTIMEMESHCOMPONENT_API bool OrganizeTrianglesByPolyGroup(RealtimeMesh::FRealtimeMeshStreamSet& InStreamSet, const FRealtimeMeshStreamKey& IndexStreamKey,
	                                                            const FRealtimeMeshStreamKey& PolyGroupStreamKey, TArray<uint32>* OutRemapTable = nullptr);

	UE_DEPRECATED(5.8, "Use OrganizeTrianglesByPolyGroup.")
	inline bool OrganizeTrianglesByPolygonGroup(RealtimeMesh::FRealtimeMeshStream& IndexStream, RealtimeMesh::FRealtimeMeshStream& PolygonGroupStream,
	                                            TArrayView<uint32> OutRemapTable)
	{
		return OrganizeTrianglesByPolyGroup(IndexStream, PolygonGroupStream, OutRemapTable);
	}

	UE_DEPRECATED(5.8, "Use OrganizeTrianglesByPolyGroup.")
	inline bool OrganizeTrianglesByPolygonGroup(RealtimeMesh::FRealtimeMeshStreamSet& InStreamSet, const FRealtimeMeshStreamKey& IndexStreamKey,
	                                            const FRealtimeMeshStreamKey& PolygonGroupStreamKey, TArray<uint32>* OutRemapTable = nullptr)
	{
		return OrganizeTrianglesByPolyGroup(InStreamSet, IndexStreamKey, PolygonGroupStreamKey, OutRemapTable);
	}

	/**
	 * Derives per-polygroup vertex/index stream ranges from the triangle + polygroup
	 * (or polygroup-segment) streams. Unset when the required streams are absent.
	 */
	REALTIMEMESHCOMPONENT_API TOptional<TMap<int32, FRealtimeMeshStreamRange>> GetStreamRangesFromPolyGroups(const RealtimeMesh::FRealtimeMeshStreamSet& Streams,
		const FRealtimeMeshStreamKey& TrianglesKey = RealtimeMesh::FRealtimeMeshStreams::Triangles,
		const FRealtimeMeshStreamKey& PolyGroupsKey = RealtimeMesh::FRealtimeMeshStreams::PolyGroups,
		const FRealtimeMeshStreamKey& PolyGroupSegmentsKey = RealtimeMesh::FRealtimeMeshStreams::PolyGroupSegments);

	UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
	REALTIMEMESHCOMPONENT_API TOptional<TMap<int32, FRealtimeMeshStreamRange>> GetStreamRangesFromPolyGroupsDepthOnly(const RealtimeMesh::FRealtimeMeshStreamSet& Streams);
}
