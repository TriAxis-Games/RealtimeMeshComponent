// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Mesh/RealtimeMeshTangentUtils.h"

#include "Core/RealtimeMeshBuilder.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Core/RealtimeMeshDataTypes.h"
#include "Core/RealtimeMeshDataConversion.h"
#include "Core/RealtimeMeshLayoutDispatch.h"
#include "RealtimeMeshComponentModule.h"

using namespace RealtimeMesh;

void RealtimeMeshAlgo::GenerateTangents(RealtimeMesh::FRealtimeMeshStreamSet& StreamSet, bool bComputeSmoothNormals)
{
	if (!StreamSet.Contains(FRealtimeMeshStreams::Triangles) || !StreamSet.Contains(FRealtimeMeshStreams::Position))
	{
		return;
	}

	// Read through the const set: the mutable accessors copy a stream something else (such as an upload) still shares.
	const FRealtimeMeshStream& PosStream = AsConst(StreamSet).FindChecked(FRealtimeMeshStreams::Position);
	const FRealtimeMeshStream& TriStream = AsConst(StreamSet).FindChecked(FRealtimeMeshStreams::Triangles);

	// The algorithm runs in single precision; FVector3d positions are converted.
	const uint32 NumVertices = PosStream.Num();
	if (NumVertices == 0)
	{
		return;
	}

	TArray<FVector3f> Positions;
	Positions.SetNumUninitialized(NumVertices);
	const bool bGotPositions = TLayoutDispatch<FVector3f, FVector3d>::Visit(PosStream,
		[&](auto View)
		{
			for (uint32 i = 0; i < NumVertices; ++i) Positions[i] = FVector3f(View[i]);
		});
	if (!bGotPositions)
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("GenerateTangents: the Position stream must hold FVector3f or FVector3d (it has %s); tangents were not generated."),
			*PosStream.GetLayout().ToString());
		return;
	}

	// Flatten indices (uint16/int16/uint32/int32) to uint32. The flat count comes from the stream, so a row
	// that isn't three indices can't overrun; any trailing partial triangle is ignored.
	TArray<uint32> Indices;
	const bool bGotIndices = TElementDispatch<uint16, int16, uint32, int32>::Visit(TriStream,
		[&](auto View)
		{
			Indices.SetNumUninitialized(View.Num());
			for (int32 i = 0; i < View.Num(); ++i) Indices[i] = static_cast<uint32>(View[i]);
		});
	if (!bGotIndices)
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("GenerateTangents: the Triangles stream must hold 16 or 32 bit integers (it has %s); tangents were not generated."),
			*TriStream.GetLayout().ToString());
		return;
	}

	TOptional<TRealtimeMeshStridedStreamBuilder<const FVector2f, void>> TexCoords;
	if (const FRealtimeMeshStream* TexCoordStream = AsConst(StreamSet).Find(FRealtimeMeshStreams::TexCoords))
	{
		// The builder asserts on a layout it can't convert, and UVs are looked up by vertex index.
		const FRealtimeMeshElementType UVElementType = GetRealtimeMeshBufferLayout<FVector2f>().GetElementType();
		const FRealtimeMeshElementType StreamElementType = TexCoordStream->GetLayout().GetElementType();
		if (!FRealtimeMeshTypeConversionUtilities::CanConvert(StreamElementType, UVElementType)
			|| !FRealtimeMeshTypeConversionUtilities::CanConvert(UVElementType, StreamElementType))
		{
			UE_LOG(LogRealtimeMesh, Warning, TEXT("GenerateTangents: the TexCoords stream's layout (%s) can't be read as UVs; tangents are generated without them."),
				*TexCoordStream->GetLayout().ToString());
		}
		else if (TexCoordStream->Num() < static_cast<int32>(NumVertices))
		{
			UE_LOG(LogRealtimeMesh, Warning, TEXT("GenerateTangents: the TexCoords stream has %d rows for %u vertices; tangents are generated without UVs."),
				TexCoordStream->Num(), NumVertices);
		}
		else
		{
			TexCoords.Emplace(*TexCoordStream, 0);
		}
	}

	StreamSet.Remove(FRealtimeMeshStreams::Tangents);
	TRealtimeMeshStreamBuilder<FRealtimeMeshTangentsNormalPrecision> Tangents(StreamSet.AddStream<FRealtimeMeshTangentsNormalPrecision>(FRealtimeMeshStreams::Tangents));
	Tangents.SetNumZeroed(NumVertices);

	// Writes the full basis (normal Z, binormal Y, tangent X), preserving this overload's binormal-handedness sign.
	TFunction<FVector2f(int32)> UVGetter;
	if (TexCoords.IsSet())
	{
		UVGetter = [&TexCoords](int32 Index) { return TexCoords->GetValue(Index); };
	}

	RealtimeMeshAlgo::GenerateTangentsImpl<uint32>(
		TConstArrayView<const uint32>(Indices),
		TConstArrayView<const FVector3f>(Positions),
		UVGetter,
		[&Tangents](int32 VertIdx, FVector3f TangentX, FVector3f TangentY, FVector3f TangentZ)
		{
			Tangents.Set(VertIdx, FRealtimeMeshTangentsNormalPrecision(TangentZ, TangentY, TangentX));
		},
		bComputeSmoothNormals);
}
