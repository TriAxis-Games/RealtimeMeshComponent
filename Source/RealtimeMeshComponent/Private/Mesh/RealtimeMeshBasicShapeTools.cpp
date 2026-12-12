// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.


#include "Mesh/RealtimeMeshBasicShapeTools.h"
#include "Mesh/RealtimeMeshBlueprintMeshBuilder.h"
#include "Core/RealtimeMeshDynamicBuilder.h"
#include "Core/RealtimeMeshLayoutDispatch.h"
#include "RealtimeMeshSimple.h"
#include "RealtimeMeshComponentModule.h"

using namespace RealtimeMesh;

namespace
{
	// The most vertices and triangles one shape call adds. Keeps every count and stream size well inside 32 bits.
	constexpr int64 MaxShapeVertices = 1 << 24;
	constexpr int64 MaxShapeTriangles = 1 << 25;

	// False (after logging why) if a shape this size can't be built.
	bool IsShapeSizeAllowed(int64 NumVertices, int64 NumTriangles, const TCHAR* ShapeName)
	{
		if (NumVertices > MaxShapeVertices || NumTriangles > MaxShapeTriangles)
		{
			UE_LOG(LogRealtimeMesh, Error, TEXT("%s: %lld vertices and %lld triangles is more than one shape can have (%lld and %lld); nothing was added."),
				ShapeName, NumVertices, NumTriangles, MaxShapeVertices, MaxShapeTriangles);
			return false;
		}
		return true;
	}

	// Readies StreamSet's triangle indices to reach NumNewVertices more vertices: a triangle stream with one index per
	// row is laid out as three per row, and a missing one is added, in NewTrianglesLayout if given and wide enough. False
	// (after logging why) if they can't.
	bool PrepareTrianglesForNewVertices(FRealtimeMeshStreamSet& StreamSet, int32 NumNewVertices, const TCHAR* CallerName,
		const FRealtimeMeshBufferLayout* NewTrianglesLayout = nullptr)
	{
		const FRealtimeMeshStream* Positions = AsConst(StreamSet).Find(FRealtimeMeshStreams::Position);
		const int64 HighestIndex = static_cast<int64>(Positions ? Positions->Num() : 0) + NumNewVertices - 1;
		auto IsTooNarrow = [HighestIndex](const FRealtimeMeshElementType& IndexType)
		{
			return (IndexType == GetRealtimeMeshDataElementType<uint16>() && HighestIndex > MAX_uint16)
				|| (IndexType == GetRealtimeMeshDataElementType<int16>() && HighestIndex > MAX_int16);
		};

		// An existing Triangles stream keeps its type: retyping it would leave any stream builder held on it reading
		// with the old stride. A new one gets 16-bit indices when they reach every vertex, 32-bit otherwise.
		if (const FRealtimeMeshStream* Triangles = AsConst(StreamSet).Find(FRealtimeMeshStreams::Triangles))
		{
			if (Triangles->GetNumElements() != 3)
			{
				FRealtimeMeshStream& TriangleRows = StreamSet.FindChecked(FRealtimeMeshStreams::Triangles);
				if (!FRealtimeMeshStreamSchema::NormalizeTriangleIndices(TriangleRows))
				{
					UE_LOG(LogRealtimeMesh, Error, TEXT("%s: the stream set's Triangles stream isn't whole triangles (%d indices), so nothing was added."),
						CallerName, TriangleRows.Num() * TriangleRows.GetNumElements());
					return false;
				}
				Triangles = &TriangleRows;
			}
			if (IsTooNarrow(Triangles->GetElementType()))
			{
				UE_LOG(LogRealtimeMesh, Error, TEXT("%s: the stream set's 16-bit triangle indices can't reach vertex %lld, so nothing was added. ")
					TEXT("Give the set a 32-bit Triangles stream (TIndex3<uint32>) before adding to it."), CallerName, HighestIndex);
				return false;
			}
		}
		else if (NewTrianglesLayout && !IsTooNarrow(NewTrianglesLayout->GetElementType()))
		{
			StreamSet.AddStream(FRealtimeMeshStreams::Triangles, *NewTrianglesLayout);
		}
		else
		{
			StreamSet.AddStream(FRealtimeMeshStreams::Triangles, HighestIndex > MAX_uint16 ? GetRealtimeMeshBufferLayout<TIndex3<uint32>>() : GetRealtimeMeshBufferLayout<TIndex3<uint16>>());
		}
		return true;
	}

	// Readies StreamSet to take NumNewVertices more vertices from a shape function. False (after logging why) if it can't.
	bool PrepareStreamSetForShape(FRealtimeMeshStreamSet& StreamSet, int32 NumNewVertices, const TCHAR* ShapeName)
	{
		// The shape's builder links the set's streams, and a stream can be linked to only one builder at a time.
		bool bHasLinkedStream = false;
		AsConst(StreamSet).ForEach([&bHasLinkedStream](const FRealtimeMeshStream& Stream) { bHasLinkedStream |= Stream.IsLinked(); });
		if (bHasLinkedStream)
		{
			UE_LOG(LogRealtimeMesh, Error, TEXT("%s: the stream set is in use by a mesh builder that still exists, so nothing was added. ")
				TEXT("Call %s before creating the builder, or after it goes out of scope."), ShapeName, ShapeName);
			ensureMsgf(false, TEXT("%s called while a mesh builder is bound to the same stream set"), ShapeName);
			return false;
		}
		return PrepareTrianglesForNewVertices(StreamSet, NumNewVertices, ShapeName);
	}

	// Writes one shape into a stream set: positions, normals and tangents through Transform, and triangles
	// wound to face along their vertex normals (front face of (P0, P1, P2): Cross(P2 - P0, P1 - P0)).
	class FShapeWriter
	{
	public:
		FShapeWriter(FRealtimeMeshStreamSet& StreamSet, int32 NumVertices, int32 NumTriangles, const FTransform3f& InTransform,
			int32 InPolyGroup, FColor InColor, const TCHAR* ShapeName)
			: Transform(InTransform)
			, InverseScale(InTransform.GetSafeScaleReciprocal(InTransform.GetScale3D()))
			, bMirrored(InTransform.GetDeterminant() < 0.0f)
			, PolyGroup(InPolyGroup)
			, Color(InColor)
		{
			if (!PrepareStreamSetForShape(StreamSet, NumVertices, ShapeName))
			{
				return;
			}

			// Runtime-typed builder so the shape adapts to whatever stream layouts the target already has.
			FRealtimeMeshDynamicBuilder& Builder = DynamicBuilder.Emplace(StreamSet);
			if (!Builder.HasTangents())
			{
				Builder.EnableTangents();
			}
			if (!Builder.HasVertexColors())
			{
				Builder.EnableColors();
			}
			if (!Builder.HasTexCoords())
			{
				Builder.EnableTexCoords();
			}
			// Without a poly group stream a non-zero group would be dropped (0 is the implicit default).
			if (PolyGroup != 0 && !Builder.HasPolyGroups())
			{
				Builder.EnablePolyGroups(GetRealtimeMeshDataElementType<uint16>());
			}

			StartVertex = Builder.NumVertices();
			Builder.ReserveAdditionalVertices(NumVertices);
			Builder.ReserveAdditionalTriangles(NumTriangles);
		}

		bool IsValid() const { return DynamicBuilder.IsSet(); }

		// Normal and Tangent in the shape's own space; the tangent points along +U, and +V along Normal x Tangent.
		void AddVertex(const FVector3f& Position, const FVector3f& Normal, const FVector3f& Tangent, const FVector2f& UV)
		{
			FRealtimeMeshDynamicBuilder& Builder = DynamicBuilder.GetValue();
			const int32 Row = Builder.AddVertex(Transform.TransformPosition(Position));
			// Normals take the inverse scale, so they stay perpendicular to the surface under non-uniform scale.
			const FVector3f WorldNormal = Transform.TransformVectorNoScale(Normal * InverseScale).GetSafeNormal();
			const FVector3f WorldTangent = Transform.TransformVector(Tangent).GetSafeNormal();
			const FVector3f WorldBinormal = Transform.TransformVector(FVector3f::CrossProduct(Normal, Tangent)).GetSafeNormal();
			Builder.SetTangents(Row, WorldNormal, WorldBinormal, WorldTangent);
			Builder.SetTexCoord(Row, 0, UV);
			Builder.SetColor(Row, Color);
		}

		// Vertex indices relative to the shape's first vertex.
		void AddTriangle(int32 V0, int32 V1, int32 V2)
		{
			FRealtimeMeshDynamicBuilder& Builder = DynamicBuilder.GetValue();
			// A mirroring transform turns every triangle inside out; wind them the other way to keep them facing out.
			if (bMirrored)
			{
				Swap(V1, V2);
			}
			if (Builder.HasPolyGroups())
			{
				Builder.AddTriangle(StartVertex + V0, StartVertex + V1, StartVertex + V2, PolyGroup);
			}
			else
			{
				Builder.AddTriangle(StartVertex + V0, StartVertex + V1, StartVertex + V2);
			}
		}

	private:
		TOptional<FRealtimeMeshDynamicBuilder> DynamicBuilder;
		FTransform3f Transform;
		FVector3f InverseScale;
		bool bMirrored;
		int32 PolyGroup;
		FColor Color;
		int32 StartVertex = 0;
	};
}

void URealtimeMeshBasicShapeTools::AppendBoxMesh(FRealtimeMeshStreamSet& StreamSet, FVector3f BoxRadius, FTransform3f BoxTransform, int32 NewMaterialGroup, FColor Color)
{
	FShapeWriter Writer(StreamSet, 24, 12, BoxTransform, NewMaterialGroup, Color, TEXT("AppendBoxMesh"));
	if (!Writer.IsValid())
	{
		return;
	}

	const FVector3f BoxVerts[8] =
	{
		FVector3f(-BoxRadius.X, BoxRadius.Y, BoxRadius.Z),
		FVector3f(BoxRadius.X, BoxRadius.Y, BoxRadius.Z),
		FVector3f(BoxRadius.X, -BoxRadius.Y, BoxRadius.Z),
		FVector3f(-BoxRadius.X, -BoxRadius.Y, BoxRadius.Z),
		FVector3f(-BoxRadius.X, BoxRadius.Y, -BoxRadius.Z),
		FVector3f(BoxRadius.X, BoxRadius.Y, -BoxRadius.Z),
		FVector3f(BoxRadius.X, -BoxRadius.Y, -BoxRadius.Z),
		FVector3f(-BoxRadius.X, -BoxRadius.Y, -BoxRadius.Z),
	};

	// Per face: its four corners (UVs (0,0), (0,1), (1,1), (1,0)), normal and tangent.
	struct FFace { int32 Corners[4]; FVector3f Normal; FVector3f Tangent; };
	const FFace Faces[6] =
	{
		{ { 0, 1, 2, 3 }, FVector3f(0.0f, 0.0f, 1.0f), FVector3f(0.0f, -1.0f, 0.0f) },
		{ { 4, 0, 3, 7 }, FVector3f(-1.0f, 0.0f, 0.0f), FVector3f(0.0f, -1.0f, 0.0f) },
		{ { 5, 1, 0, 4 }, FVector3f(0.0f, 1.0f, 0.0f), FVector3f(-1.0f, 0.0f, 0.0f) },
		{ { 6, 2, 1, 5 }, FVector3f(1.0f, 0.0f, 0.0f), FVector3f(0.0f, 1.0f, 0.0f) },
		{ { 7, 3, 2, 6 }, FVector3f(0.0f, -1.0f, 0.0f), FVector3f(1.0f, 0.0f, 0.0f) },
		{ { 7, 6, 5, 4 }, FVector3f(0.0f, 0.0f, -1.0f), FVector3f(0.0f, 1.0f, 0.0f) },
	};
	const FVector2f CornerUVs[4] = { FVector2f(0.0f, 0.0f), FVector2f(0.0f, 1.0f), FVector2f(1.0f, 1.0f), FVector2f(1.0f, 0.0f) };

	for (int32 FaceIndex = 0; FaceIndex < 6; FaceIndex++)
	{
		const FFace& Face = Faces[FaceIndex];
		for (int32 Corner = 0; Corner < 4; Corner++)
		{
			Writer.AddVertex(BoxVerts[Face.Corners[Corner]], Face.Normal, Face.Tangent, CornerUVs[Corner]);
		}
		const int32 First = FaceIndex * 4;
		Writer.AddTriangle(First + 0, First + 1, First + 3);
		Writer.AddTriangle(First + 1, First + 2, First + 3);
	}
}

void URealtimeMeshBasicShapeTools::AppendGridMesh(FRealtimeMeshStreamSet& StreamSet, FVector2f GridRadius, FIntPoint NumCells, FTransform3f GridTransform, int32 NewMaterialGroup, FColor Color)
{
	NumCells = NumCells.ComponentMax(FIntPoint(1, 1));
	if (!IsShapeSizeAllowed((NumCells.X + int64(1)) * (NumCells.Y + int64(1)), int64(NumCells.X) * NumCells.Y * 2, TEXT("AppendGridMesh")))
	{
		return;
	}
	const int32 RowLength = NumCells.X + 1;
	const int32 NumVertices = RowLength * (NumCells.Y + 1);
	FShapeWriter Writer(StreamSet, NumVertices, NumCells.X * NumCells.Y * 2, GridTransform, NewMaterialGroup, Color, TEXT("AppendGridMesh"));
	if (!Writer.IsValid())
	{
		return;
	}

	const FVector2f CellSize(2.0f * GridRadius.X / NumCells.X, 2.0f * GridRadius.Y / NumCells.Y);
	for (int32 Y = 0; Y <= NumCells.Y; Y++)
	{
		for (int32 X = 0; X <= NumCells.X; X++)
		{
			const FVector3f Position(X * CellSize.X - GridRadius.X, Y * CellSize.Y - GridRadius.Y, 0.0f);
			const FVector2f UV(static_cast<float>(X) / NumCells.X, static_cast<float>(Y) / NumCells.Y);
			Writer.AddVertex(Position, FVector3f(0.0f, 0.0f, 1.0f), FVector3f(1.0f, 0.0f, 0.0f), UV);
		}
	}

	for (int32 Y = 0; Y < NumCells.Y; Y++)
	{
		for (int32 X = 0; X < NumCells.X; X++)
		{
			const int32 BottomLeft = Y * RowLength + X;
			const int32 BottomRight = BottomLeft + 1;
			const int32 TopLeft = BottomLeft + RowLength;
			const int32 TopRight = TopLeft + 1;
			Writer.AddTriangle(BottomLeft, TopLeft, TopRight);
			Writer.AddTriangle(BottomLeft, TopRight, BottomRight);
		}
	}
}

void URealtimeMeshBasicShapeTools::AppendSphereMesh(FRealtimeMeshStreamSet& StreamSet, float Radius, int32 NumSegments, int32 NumRings, FTransform3f SphereTransform, int32 NewMaterialGroup, FColor Color)
{
	NumSegments = FMath::Max(NumSegments, 3);
	NumRings = FMath::Max(NumRings, 2);
	if (!IsShapeSizeAllowed((NumSegments + int64(1)) * (NumRings + int64(1)), 2 * int64(NumSegments) * (NumRings - 1), TEXT("AppendSphereMesh")))
	{
		return;
	}
	const int32 RowLength = NumSegments + 1;
	const int32 NumVertices = RowLength * (NumRings + 1);
	// The rings at the poles have one triangle per segment, the others two.
	const int32 NumTriangles = 2 * NumSegments * (NumRings - 1);
	FShapeWriter Writer(StreamSet, NumVertices, NumTriangles, SphereTransform, NewMaterialGroup, Color, TEXT("AppendSphereMesh"));
	if (!Writer.IsValid())
	{
		return;
	}

	for (int32 Ring = 0; Ring <= NumRings; Ring++)
	{
		const float Theta = PI * Ring / NumRings;
		const float SinTheta = FMath::Sin(Theta);
		const float CosTheta = FMath::Cos(Theta);
		for (int32 Segment = 0; Segment <= NumSegments; Segment++)
		{
			// Segments run from +X toward -Y: seen from outside, U increases to the right.
			const float Phi = 2.0f * PI * Segment / NumSegments;
			const float SinPhi = FMath::Sin(Phi);
			const float CosPhi = FMath::Cos(Phi);
			const FVector3f Normal(SinTheta * CosPhi, -SinTheta * SinPhi, CosTheta);
			const FVector3f Tangent(-SinPhi, -CosPhi, 0.0f);
			const FVector2f UV(static_cast<float>(Segment) / NumSegments, static_cast<float>(Ring) / NumRings);
			Writer.AddVertex(Normal * Radius, Normal, Tangent, UV);
		}
	}

	for (int32 Ring = 0; Ring < NumRings; Ring++)
	{
		for (int32 Segment = 0; Segment < NumSegments; Segment++)
		{
			const int32 Current = Ring * RowLength + Segment;
			const int32 Next = Current + 1;
			const int32 Below = Current + RowLength;
			const int32 BelowNext = Below + 1;
			// At the poles one of the two triangles would have no area.
			if (Ring > 0)
			{
				Writer.AddTriangle(Current, Below, Next);
			}
			if (Ring < NumRings - 1)
			{
				Writer.AddTriangle(Below, BelowNext, Next);
			}
		}
	}
}

void URealtimeMeshBasicShapeTools::AppendMesh(FRealtimeMeshStreamSet& TargetMeshData, const FRealtimeMeshStreamSet& MeshDataToAdd, const FTransform3f& Transform, bool bSkipMissingStreams)
{
	const FRealtimeMeshStream* SourcePositionStream = MeshDataToAdd.Find(FRealtimeMeshStreams::Position);
	const FRealtimeMeshStream* SourceTriangleStream = MeshDataToAdd.Find(FRealtimeMeshStreams::Triangles);
	
	if (!SourcePositionStream || !SourceTriangleStream)
	{
		UE_LOG(LogRealtimeMesh, Warning, TEXT("Unable to AppendMesh, MeshDataToAdd does not contain a position and triangle stream"));
		return;
	}

	// A source with one index per row is read as whole triangles.
	TOptional<FRealtimeMeshStream> SourceTriangleRows;
	if (SourceTriangleStream->GetNumElements() != 3)
	{
		SourceTriangleRows.Emplace(*SourceTriangleStream);
		if (!FRealtimeMeshStreamSchema::FindChecked(FRealtimeMeshStreams::Triangles).AcceptsLayout(SourceTriangleRows->GetLayout())
			|| !FRealtimeMeshStreamSchema::NormalizeTriangleIndices(*SourceTriangleRows))
		{
			UE_LOG(LogRealtimeMesh, Error, TEXT("AppendMesh: MeshDataToAdd's Triangles stream isn't whole triangles, so nothing was added."));
			return;
		}
		SourceTriangleStream = &SourceTriangleRows.GetValue();
	}

	const bool bTransformed = !Transform.Equals(FTransform3f::Identity);
	const bool bPositionsReadable = SourcePositionStream->IsOfType<FVector3f>() || SourcePositionStream->IsOfType<FVector3d>();
	if (bTransformed && !bPositionsReadable)
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("AppendMesh: a transform needs FVector3f or FVector3d positions, so nothing was added."));
		return;
	}

	const int32 NumVerticesToAdd = SourcePositionStream->Num();
	const FRealtimeMeshBufferLayout SourceTriangleLayout = SourceTriangleStream->GetLayout();
	if (!PrepareTrianglesForNewVertices(TargetMeshData, NumVerticesToAdd, TEXT("AppendMesh"), &SourceTriangleLayout))
	{
		return;
	}

	FRealtimeMeshStream& TargetPositionStream = TargetMeshData.FindOrAdd(FRealtimeMeshStreams::Position, SourcePositionStream->GetLayout());
	const int32 StartVertex = TargetPositionStream.Num();

	if (!bTransformed)
	{
		TargetPositionStream.Append(*SourcePositionStream);
	}
	else
	{
		TLayoutDispatch<FVector3f, FVector3d>::Visit(*SourcePositionStream, [&](auto View)
		{
			using PositionType = std::remove_const_t<typename decltype(View)::ElementType>;
			using RealType = typename PositionType::FReal;
			const UE::Math::TTransform<RealType> SourceTransform(Transform);
			TargetPositionStream.AppendGenerated<PositionType>(NumVerticesToAdd, [&](int32 Index)
			{
				return SourceTransform.TransformPosition(View[Index]);
			});
		});
	}

	
	auto AppendStream = [&TargetMeshData, &MeshDataToAdd, bSkipMissingStreams](int32 StartIndex, int32 NumToAdd, const FRealtimeMeshStreamKey& StreamKey)
	{
		const FRealtimeMeshStream* SourceStream = MeshDataToAdd.Find(StreamKey);
		if (SourceStream && (!bSkipMissingStreams || TargetMeshData.Contains(StreamKey)))
		{
			FRealtimeMeshStream& TargetStream = TargetMeshData.FindOrAdd(StreamKey, SourceStream->GetLayout());

			if (TargetStream.Num() < StartIndex + NumToAdd)
			{
				TargetStream.Reserve(StartIndex + NumToAdd);
			}

			// Zero-fill any gap if the target stream was shorter than StartIndex.
			if (TargetStream.Num() < StartIndex)
			{
				TargetStream.SetNumZeroed(StartIndex);
			}

			if (TargetStream.Num() < StartIndex + NumToAdd)
			{
				TargetStream.SetNumUninitialized(StartIndex + NumToAdd);
			}

			const int32 NumToCopy = FMath::Min(NumToAdd, SourceStream->Num());
			if (NumToCopy > 0)
			{
				TargetStream.SetRange(StartIndex, SourceStream->GetLayout(), SourceStream->GetData(), NumToCopy);
			}

			if (NumToCopy < NumToAdd)
			{
				TargetStream.ZeroRange(StartIndex + NumToCopy, NumToAdd - NumToCopy);
			}

			return NumToCopy;
		}
		return 0;
	};

	const int32 NumCopiedTangents = AppendStream(StartVertex, NumVerticesToAdd, FRealtimeMeshStreams::Tangents);

	if (NumCopiedTangents > 0 && bTransformed)
	{
		// As the shape functions transform them: normals take the inverse scale so they stay perpendicular to the
		// surface, and every vector is renormalized, since the packed formats can't hold longer ones.
		const FVector3f InverseScale = Transform.GetSafeScaleReciprocal(Transform.GetScale3D());
		TRealtimeMeshStreamBuilder<FRealtimeMeshTangentsHighPrecision, void> TangentBuilder(TargetMeshData.FindChecked(FRealtimeMeshStreams::Tangents));

		for (int32 Index = StartVertex; Index < StartVertex + NumCopiedTangents; Index++)
		{
			FRealtimeMeshTangentsHighPrecision Tangent = TangentBuilder[Index];

			const FVector3f Normal = Transform.TransformVectorNoScale(Tangent.GetNormal() * InverseScale).GetSafeNormal();
			const FVector3f Binormal = Transform.TransformVector(Tangent.GetBinormal()).GetSafeNormal();
			const FVector3f TangentX = Transform.TransformVector(Tangent.GetTangent()).GetSafeNormal();
			Tangent.SetTangents(Normal, Binormal, TangentX);

			TangentBuilder[Index] = Tangent;
		}
	}
	
	AppendStream(StartVertex, NumVerticesToAdd, FRealtimeMeshStreams::TexCoords);
	AppendStream(StartVertex, NumVerticesToAdd, FRealtimeMeshStreams::Color);

	// The target's triangles keep their type (checked wide enough above); the source's are converted to it.
	FRealtimeMeshStream& TargetTriangleStream = TargetMeshData.FindChecked(FRealtimeMeshStreams::Triangles);
	const int32 NumTrianglesToAdd = SourceTriangleStream->Num();
	const int32 StartTriangle = TargetTriangleStream.Num();
	TargetTriangleStream.Append(*SourceTriangleStream);

	// A mirroring transform turns every triangle inside out; wind them the other way to keep them facing out.
	const bool bMirrored = Transform.GetDeterminant() < 0.0f;
	TRealtimeMeshStreamBuilder<TIndex3<uint32>, void> TriangleBuilder(TargetTriangleStream);
	for (int32 Index = StartTriangle; Index < StartTriangle + NumTrianglesToAdd; Index++)
	{
		TIndex3<uint32> Triangle = TriangleBuilder[Index];
		Triangle.V0 += StartVertex;
		Triangle.V1 += StartVertex;
		Triangle.V2 += StartVertex;
		if (bMirrored)
		{
			Swap(Triangle.V1, Triangle.V2);
		}
		TriangleBuilder[Index] = Triangle;
	}

	AppendStream(StartTriangle, NumTrianglesToAdd, FRealtimeMeshStreams::PolyGroups);
}

URealtimeMeshStreamSet* URealtimeMeshBasicShapeTools::AppendBoxMesh(URealtimeMeshStreamSet* StreamSet, FVector BoxRadius, FTransform BoxTransform, int32 NewMaterialGroup, FLinearColor Color)
{
	if (IsValid(StreamSet))
	{
		AppendBoxMesh(StreamSet->GetStreamSet(), FVector3f(BoxRadius), FTransform3f(BoxTransform), NewMaterialGroup, Color.ToFColor(false));
	}
	return StreamSet;
}

URealtimeMeshStreamSet* URealtimeMeshBasicShapeTools::AppendGridMesh(URealtimeMeshStreamSet* StreamSet, FVector2D GridRadius, FIntPoint NumCells, FTransform GridTransform, int32 NewMaterialGroup, FLinearColor Color)
{
	if (IsValid(StreamSet))
	{
		AppendGridMesh(StreamSet->GetStreamSet(), FVector2f(GridRadius), NumCells, FTransform3f(GridTransform), NewMaterialGroup, Color.ToFColor(false));
	}
	return StreamSet;
}

URealtimeMeshStreamSet* URealtimeMeshBasicShapeTools::AppendSphereMesh(URealtimeMeshStreamSet* StreamSet, float Radius, int32 NumSegments, int32 NumRings, FTransform SphereTransform, int32 NewMaterialGroup, FLinearColor Color)
{
	if (IsValid(StreamSet))
	{
		AppendSphereMesh(StreamSet->GetStreamSet(), Radius, NumSegments, NumRings, FTransform3f(SphereTransform), NewMaterialGroup, Color.ToFColor(false));
	}
	return StreamSet;
}
