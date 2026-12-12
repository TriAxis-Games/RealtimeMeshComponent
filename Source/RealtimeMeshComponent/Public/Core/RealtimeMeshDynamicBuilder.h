// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCoreFwd.h"
#include "RealtimeMeshBuilder.h"
#include "RealtimeMeshDataStream.h"
#include "RealtimeMeshKeys.h"

namespace RealtimeMesh
{
	/**
	 * Non-templated builder whose stream formats are chosen at runtime (EnableX calls).
	 * Per-call writes pay a small layout-dispatch cost; prefer TRealtimeMeshBuilderLocal
	 * when the format is known at compile time and the loop is hot. Use this one for
	 * runtime-decided formats, passing a builder into non-templated utilities, or
	 * N-channel UVs. Three stream linkages keep vertex, triangle and depth-only
	 * triangle streams the same length.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshDynamicBuilder
	{
	private:
		FRealtimeMeshStreamSet& Streams;

		TUniquePtr<TRealtimeMeshStreamBuilder<FVector3f, void>> Vertices;
		TUniquePtr<TRealtimeMeshStreamBuilder<TIndex3<uint32>, void>> Triangles;

		TUniquePtr<TRealtimeMeshStreamBuilder<TRealtimeMeshTangents<FVector4f>, void>> Tangents;
		TUniquePtr<TRealtimeMeshStreamBuilder<FColor, void>> Colors;

		// One strided builder per channel of the single multi-element TexCoords stream.
		TArray<TUniquePtr<TRealtimeMeshStridedStreamBuilder<FVector2f, void>>> TexCoordChannels;

		TUniquePtr<TRealtimeMeshStreamBuilder<TIndex3<uint32>, void>> DepthOnlyTriangles;
		TUniquePtr<TRealtimeMeshStreamBuilder<uint32, void>> TrianglePolyGroups;
		TUniquePtr<TRealtimeMeshStreamBuilder<uint32, void>> DepthOnlyTrianglePolyGroups;

		FRealtimeMeshStreamLinkage VerticesLinkage;
		FRealtimeMeshStreamLinkage TrianglesLinkage;
		FRealtimeMeshStreamLinkage DepthOnlyTrianglesLinkage;

		// Largest value the Triangles and PolyGroups streams' element types hold; a larger one widens the stream.
		uint32 TriangleIndexLimit = MAX_uint32;
		uint32 PolyGroupLimit = MAX_uint32;
		bool bLoggedDroppedPolyGroup = false;

	public:
		// InStreams must outlive the builder. Valid layouts follow FRealtimeMeshStreamSchema.
		// Position is always FVector3f: a missing stream is added and an existing one in another
		// format is converted. An existing Triangles stream keeps its index type (one index per row
		// is laid out as three per row); a new one is uint16. A 16 bit Triangles or PolyGroups stream
		// becomes 32 bit, keeping its rows, the first time a value doesn't fit. Existing Tangents, Color, TexCoords, PolyGroups,
		// DepthOnlyTriangles and DepthOnlyPolyGroups streams with a valid layout are enabled in the
		// type they have, and resized to match the vertex (or triangle) count; the depth-only ones are
		// only kept as data. An existing optional stream whose layout isn't valid for its key is left
		// out, with a warning. A type the GPU can't draw from is logged once.
		explicit FRealtimeMeshDynamicBuilder(FRealtimeMeshStreamSet& InStreams);

		// Non-copyable and non-movable: the linkages aren't movable and the strided builders
		// would need rebinding.
		FRealtimeMeshDynamicBuilder(const FRealtimeMeshDynamicBuilder&) = delete;
		FRealtimeMeshDynamicBuilder(FRealtimeMeshDynamicBuilder&&) = delete;
		FRealtimeMeshDynamicBuilder& operator=(const FRealtimeMeshDynamicBuilder&) = delete;
		FRealtimeMeshDynamicBuilder& operator=(FRealtimeMeshDynamicBuilder&&) = delete;

		// Enabling a stream that is already enabled keeps its rows: in another element type they are
		// converted to the requested one (an integer that doesn't fit is clamped, with a warning), and
		// TexCoords with another channel count keeps the channels both counts have (dropping channels
		// is logged).

		// Normal + Tangent as a two-element row, stored in ElementType: FPackedNormal or
		// FPackedRGBA16N for the GPU, or another type that converts to FPackedNormal.
		void EnableTangents(const FRealtimeMeshElementType& ElementType);
		void EnableTangents() { EnableTangents(GetRealtimeMeshDataElementType<FPackedNormal>()); }
		void DisableTangents();
		bool HasTangents() const { return Tangents.IsValid(); }

		// Colors are written as FColor. A new stream is FColor; a Color stream the set already had when the builder
		// was created keeps its own type.
		void EnableColors();
		void DisableColors();
		bool HasColors() const { return Colors.IsValid(); }
		bool HasVertexColors() const { return HasColors(); }  // Compat alias matching TRealtimeMeshBuilderLocal.

		// Stored in ElementType: FVector2f or FVector2DHalf for the GPU, or another type that
		// converts to FVector2f. NumChannels is clamped to [1, REALTIME_MESH_MAX_TEX_COORDS].
		void EnableTexCoords(const FRealtimeMeshElementType& ElementType, int32 NumChannels);
		void EnableTexCoords(int32 NumChannels = 1) { EnableTexCoords(GetRealtimeMeshDataElementType<FVector2DHalf>(), NumChannels); }
		void DisableTexCoords();
		bool HasTexCoords() const { return TexCoordChannels.Num() > 0; }
		int32 NumTexCoordChannels() const { return TexCoordChannels.Num(); }

		// uint16, int16, uint32 or int32; defaults to uint16. Only valid while there are no triangles. A 16 bit
		// type becomes 32 bit when an index doesn't fit.
		void SetTriangleIndexType(const FRealtimeMeshElementType& IndexType);

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void EnableDepthOnlyTriangles(const FRealtimeMeshElementType& IndexType);
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void DisableDepthOnlyTriangles();
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		bool HasDepthOnlyTriangles() const { return DepthOnlyTriangles.IsValid(); }

		void EnablePolyGroups(const FRealtimeMeshElementType& IndexType);
		void DisablePolyGroups();
		bool HasPolyGroups() const { return TrianglePolyGroups.IsValid(); }

		// Grows every vertex-side stream by NumRows, filled with each stream's default.
		// Returns the first new row index.
		int32 AddVerticesDefaulted(int32 NumRows) { return VerticesLinkage.AddRowsDefaulted(NumRows); }

		// Caller must write every new row of every linked stream before the data is read.
		int32 AddVerticesUninitialized(int32 NumRows) { return VerticesLinkage.AddRowsUninitialized(NumRows); }

		int32 AddTrianglesDefaulted(int32 NumRows) { return TrianglesLinkage.AddRowsDefaulted(NumRows); }
		int32 AddTrianglesUninitialized(int32 NumRows) { return TrianglesLinkage.AddRowsUninitialized(NumRows); }

		UE_DEPRECATED(5.8, "Renamed to AddVerticesDefaulted: new rows take each stream's default row, not zero.")
		int32 AddVerticesZeroed(int32 NumRows) { return AddVerticesDefaulted(NumRows); }
		UE_DEPRECATED(5.8, "Renamed to AddTrianglesDefaulted: new rows take each stream's default row, not zero.")
		int32 AddTrianglesZeroed(int32 NumRows) { return AddTrianglesDefaulted(NumRows); }

		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 AddDepthOnlyTrianglesZeroed(int32 NumRows) { return DepthOnlyTrianglesLinkage.AddRowsDefaulted(NumRows); }
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 AddDepthOnlyTrianglesUninitialized(int32 NumRows) { return DepthOnlyTrianglesLinkage.AddRowsUninitialized(NumRows); }

		void ReserveAdditionalVertices(int32 N) { VerticesLinkage.ReserveRows(VerticesLinkage.GetNumRows() + N); }
		void ReserveAdditionalTriangles(int32 N) { TrianglesLinkage.ReserveRows(TrianglesLinkage.GetNumRows() + N); }
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void ReserveAdditionalDepthOnlyTriangles(int32 N) { DepthOnlyTrianglesLinkage.ReserveRows(DepthOnlyTrianglesLinkage.GetNumRows() + N); }

		void EmptyVertices();
		void EmptyTriangles();
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void EmptyDepthOnlyTriangles();
		void Reset();

		// Per-row writes convert at runtime (slow path).

		void SetPosition(int32 Row, const FVector3f& Value);
		void SetTangents(int32 Row, const FVector3f& Normal, const FVector3f& Tangent);
		// Derives tangent W (handedness) from the supplied binormal.
		void SetTangents(int32 Row, const FVector3f& Normal, const FVector3f& Binormal, const FVector3f& Tangent);
		void SetColor(int32 Row, const FColor& Value);
		void SetColor(int32 Row, const FLinearColor& Value);
		void SetTexCoord(int32 Row, int32 Channel, const FVector2f& Value);
		void SetTriangle(int32 Row, uint32 A, uint32 B, uint32 C);
		// Without poly groups enabled the triangle is written and a non-zero poly group is dropped, which is logged
		// once per builder.
		void SetTriangle(int32 Row, uint32 A, uint32 B, uint32 C, uint32 PolyGroup);
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void SetDepthOnlyTriangle(int32 Row, uint32 A, uint32 B, uint32 C);
		void SetPolyGroup(int32 Row, uint32 PolyGroupIndex);
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		void SetDepthOnlyPolyGroup(int32 Row, uint32 PolyGroupIndex);

		// Returns the new row index.
		int32 AddVertex(const FVector3f& Position);
		int32 AddTriangle(uint32 A, uint32 B, uint32 C);
		// Without poly groups enabled, as SetTriangle with a poly group.
		int32 AddTriangle(uint32 A, uint32 B, uint32 C, uint32 PolyGroup);
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 AddDepthOnlyTriangle(uint32 A, uint32 B, uint32 C);

		// Per-row reads convert at runtime (slow path).

		FVector3f GetPosition(int32 Row) const;
		FVector3f GetNormal(int32 Row) const;
		FVector3f GetTangent(int32 Row) const;
		FColor GetColor(int32 Row) const;
		FVector2f GetTexCoord(int32 Row, int32 Channel) const;
		TIndex3<uint32> GetTriangle(int32 Row) const;
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		TIndex3<uint32> GetDepthOnlyTriangle(int32 Row) const;
		uint32 GetPolyGroup(int32 Row) const;
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		uint32 GetDepthOnlyPolyGroup(int32 Row) const;

		int32 NumVertices() const { return VerticesLinkage.GetNumRows(); }
		int32 NumTriangles() const { return TrianglesLinkage.GetNumRows(); }
		UE_DEPRECATED(5.8, RMC_DEPTH_ONLY_DEPRECATION_MESSAGE)
		int32 NumDepthOnlyTriangles() const { return DepthOnlyTrianglesLinkage.GetNumRows(); }

		FRealtimeMeshStreamSet& GetStreamSet() { return Streams; }
		const FRealtimeMeshStreamSet& GetStreamSet() const { return Streams; }

		// Untyped; pair with TLayoutDispatch or the converting accessors. Null when not enabled.
		const FRealtimeMeshStream* GetPositionStream() const { return Vertices ? &Vertices->GetStream() : nullptr; }
		const FRealtimeMeshStream* GetTangentsStream() const { return Tangents ? &Tangents->GetStream() : nullptr; }
		const FRealtimeMeshStream* GetColorStream() const { return Colors ? &Colors->GetStream() : nullptr; }
		const FRealtimeMeshStream* GetTexCoordsStream() const;
		const FRealtimeMeshStream* GetTriangleStream() const { return Triangles ? &Triangles->GetStream() : nullptr; }

	private:
		// Re-creates the per-channel strided builders after the TexCoords stream is replaced.
		void RebuildTexCoordChannels();
		FRealtimeMeshStream& FindOrAddDepthOnlyPolyGroups(const FRealtimeMeshBufferLayout& PolyGroupLayout);
		void BindTriangleBuilder(FRealtimeMeshStream& Stream);
		void BindPolyGroupBuilder(FRealtimeMeshStream& Stream);
		void WidenTriangles();
		void WidenPolyGroups();
	};
}
