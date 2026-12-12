// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Templates/Tuple.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Matrix.h"
#include "Math/Plane.h"

namespace RealtimeMesh
{
	struct FRealtimeMeshStreamSet;
}

/**
 * CPU normal/tangent generation for runtime mesh data. The RealtimeMeshAlgo
 * namespace name is kept for source compatibility.
 *
 * NOTE: this is a simple accumulation generator, not mikktspace, so output won't
 * exactly match editor-imported tangents. Fine for procedural geometry.
 */
namespace RealtimeMeshAlgo
{
	namespace Private
	{
		struct FRealtimeMeshVertexSortElement
		{
			float Value;
			uint32 Index;

			FRealtimeMeshVertexSortElement()
				: Value(0.0f)
				  , Index(INDEX_NONE)
			{
			}

			FRealtimeMeshVertexSortElement(uint32 InIndex, const FVector3f& InVector)
			{
				Value = 0.30f * InVector.X + 0.33f * InVector.Y + 0.37f * InVector.Z;
				Index = InIndex;
			}
		};

		struct FRuntimeMeshVertexSortingFunction
		{
			FORCEINLINE bool operator()(FRealtimeMeshVertexSortElement const& Left, FRealtimeMeshVertexSortElement const& Right) const
			{
				return Left.Value < Right.Value;
			}
		};
	}

	// Shared core behind both GenerateTangents overloads. The setter receives the full
	// basis (TangentX, TangentY = binormal, TangentZ = normal).
	template <typename TriangleType>
	void GenerateTangentsImpl(TConstArrayView<const TriangleType> Triangles, TConstArrayView<const FVector3f> Vertices,
	                          const TFunction<FVector2f(int32)>& UVGetter,
	                          const TFunctionRef<void(int32, FVector3f, FVector3f, FVector3f)>& TangentsSetter, bool bComputeSmoothNormals)
	{
		const uint32 NumIndices = Triangles.Num();
		const uint32 NumVertices = Vertices.Num();

		if (NumVertices == 0)
		{
			// Required: with triangles present, the unsigned `NumVertices - 1` clamp below would wrap.
			return;
		}

		const uint32 NumTris = NumIndices / 3;

		// Each corner's vertex, clamped to the vertex range.
		TArray<uint32> Corners;
		Corners.SetNumUninitialized(NumTris * 3);
		for (uint32 Index = 0; Index < NumTris * 3; Index++)
		{
			Corners[Index] = FMath::Min(uint32(Triangles[Index]), NumVertices - 1);
		}
		// A vertex is counted once per triangle, at its first corner there.
		const auto IsFirstUse = [&Corners](uint32 TriIdx, int32 CornerIdx)
		{
			const uint32* Tri = &Corners[TriIdx * 3];
			return (CornerIdx < 1 || Tri[0] != Tri[CornerIdx]) && (CornerIdx < 2 || Tri[1] != Tri[CornerIdx]);
		};

		// The triangles using each vertex, ascending: VertTris[VertTriStart[V] .. VertTriStart[V + 1]).
		TArray<uint32> VertTriStart;
		VertTriStart.SetNumZeroed(NumVertices + 1);
		for (uint32 TriIdx = 0; TriIdx < NumTris; TriIdx++)
		{
			for (int32 CornerIdx = 0; CornerIdx < 3; CornerIdx++)
			{
				if (IsFirstUse(TriIdx, CornerIdx))
				{
					VertTriStart[Corners[TriIdx * 3 + CornerIdx] + 1]++;
				}
			}
		}
		for (uint32 Index = 0; Index < NumVertices; Index++)
		{
			VertTriStart[Index + 1] += VertTriStart[Index];
		}
		TArray<uint32> VertTris;
		VertTris.SetNumUninitialized(VertTriStart[NumVertices]);
		{
			TArray<uint32> Fill(VertTriStart.GetData(), NumVertices);
			for (uint32 TriIdx = 0; TriIdx < NumTris; TriIdx++)
			{
				for (int32 CornerIdx = 0; CornerIdx < 3; CornerIdx++)
				{
					if (IsFirstUse(TriIdx, CornerIdx))
					{
						VertTris[Fill[Corners[TriIdx * 3 + CornerIdx]]++] = TriIdx;
					}
				}
			}
		}

		// Only with smooth normals: without duplicates, smoothing happens only across faces sharing a vertex index, not a
		// position. Each vertex's duplicates are listed in the order the search below finds them.
		TArray<uint32> DupStart;
		TArray<uint32> Dups;
		if (bComputeSmoothNormals)
		{
			using namespace Private;

			TArray<FRealtimeMeshVertexSortElement> VertexSorter;
			VertexSorter.Empty(NumVertices);
			for (uint32 Index = 0; Index < NumVertices; Index++)
			{
				new(VertexSorter)FRealtimeMeshVertexSortElement(Index, Vertices[Index]);
			}

			VertexSorter.Sort(FRuntimeMeshVertexSortingFunction());

			TArray<TPair<uint32, uint32>> DupPairs;
			for (uint32 Index = 0; Index < NumVertices; Index++)
			{
				uint32 SrcVertIdx = VertexSorter[Index].Index;
				float Value = VertexSorter[Index].Value;

				// Search forward adding pairs both ways; the sort key bounds how far a duplicate can be.
				for (uint32 SubIndex = Index + 1; SubIndex < NumVertices; SubIndex++)
				{
					if (FMath::Abs(VertexSorter[SubIndex].Value - Value) > THRESH_POINTS_ARE_SAME * 4.01f)
					{
						break;
					}

					uint32 OtherVertIdx = VertexSorter[SubIndex].Index;
					if (Vertices[SrcVertIdx].Equals(Vertices[OtherVertIdx]))
					{
						DupPairs.Emplace(SrcVertIdx, OtherVertIdx);
						DupPairs.Emplace(OtherVertIdx, SrcVertIdx);
					}
				}
			}

			if (DupPairs.Num() > 0)
			{
				DupStart.SetNumZeroed(NumVertices + 1);
				for (const TPair<uint32, uint32>& Pair : DupPairs)
				{
					DupStart[Pair.Key + 1]++;
				}
				for (uint32 Index = 0; Index < NumVertices; Index++)
				{
					DupStart[Index + 1] += DupStart[Index];
				}
				Dups.SetNumUninitialized(DupPairs.Num());
				TArray<uint32> Fill(DupStart.GetData(), NumVertices);
				for (const TPair<uint32, uint32>& Pair : DupPairs)
				{
					Dups[Fill[Pair.Key]++] = Pair.Value;
				}
			}
		}
		const bool bHasDuplicates = Dups.Num() > 0;

		// With duplicates, the triangles a vertex's normal averages: its own and its duplicates' triangles, listed in
		// the order they are first reached while walking the triangles (Smooth[SmoothStart[V] .. + SmoothNum[V])).
		// Without duplicates that is just VertTris.
		TArray<uint32> SmoothStart;
		TArray<uint32> SmoothNum;
		TArray<uint32> Smooth;
		const auto AddSmooth = [&SmoothStart, &SmoothNum, &Smooth](uint32 VertIdx, uint32 TriIdx)
		{
			uint32* List = Smooth.GetData() + SmoothStart[VertIdx];
			uint32& Num = SmoothNum[VertIdx];
			for (uint32 Index = 0; Index < Num; Index++)
			{
				if (List[Index] == TriIdx)
				{
					return;
				}
			}
			List[Num++] = TriIdx;
		};
		if (bHasDuplicates)
		{
			SmoothStart.SetNumZeroed(NumVertices + 1);
			for (uint32 VertIdx = 0; VertIdx < NumVertices; VertIdx++)
			{
				uint32 Capacity = VertTriStart[VertIdx + 1] - VertTriStart[VertIdx];
				for (uint32 DupIdx = DupStart[VertIdx]; DupIdx < DupStart[VertIdx + 1]; DupIdx++)
				{
					Capacity += VertTriStart[Dups[DupIdx] + 1] - VertTriStart[Dups[DupIdx]];
				}
				SmoothStart[VertIdx + 1] = SmoothStart[VertIdx] + Capacity;
			}
			SmoothNum.SetNumZeroed(NumVertices);
			Smooth.SetNumUninitialized(SmoothStart[NumVertices]);

			// Number of each vertex's triangles already walked, so VertTris[VertTriStart[V] .. + Walked[V]) are the
			// ones before the current triangle.
			TArray<uint32> Walked;
			Walked.SetNumZeroed(NumVertices);
			for (uint32 TriIdx = 0; TriIdx < NumTris; TriIdx++)
			{
				const uint32* Tri = &Corners[TriIdx * 3];
				for (int32 CornerIdx = 0; CornerIdx < 3; CornerIdx++)
				{
					const uint32 VertIndex = Tri[CornerIdx];
					AddSmooth(VertIndex, TriIdx);

					// Triangles on overlapping verts (same position, different UV) also contribute to this vert's normal.
					// Latest first: duplicates in reverse order found, triangles in descending order.
					for (uint32 DupIdx = DupStart[VertIndex + 1]; DupIdx-- > DupStart[VertIndex];)
					{
						const uint32 OverlapVertIdx = Dups[DupIdx];
						AddSmooth(OverlapVertIdx, TriIdx);

						if ((CornerIdx > 0 && Tri[0] == OverlapVertIdx) || (CornerIdx > 1 && Tri[1] == OverlapVertIdx))
						{
							AddSmooth(VertIndex, TriIdx);
						}
						for (uint32 Index = Walked[OverlapVertIdx]; Index-- > 0;)
						{
							AddSmooth(VertIndex, VertTris[VertTriStart[OverlapVertIdx] + Index]);
						}
					}
				}
				for (int32 CornerIdx = 0; CornerIdx < 3; CornerIdx++)
				{
					if (IsFirstUse(TriIdx, CornerIdx))
					{
						Walked[Tri[CornerIdx]]++;
					}
				}
			}
		}

		TArray<FVector3f> FaceTangentX, FaceTangentY, FaceTangentZ;
		FaceTangentX.AddUninitialized(NumTris);
		FaceTangentY.AddUninitialized(NumTris);
		FaceTangentZ.AddUninitialized(NumTris);

		for (uint32 TriIdx = 0; TriIdx < NumTris; TriIdx++)
		{
			uint32 CornerIndex[3];
			FVector3f P[3];

			for (int32 CornerIdx = 0; CornerIdx < 3; CornerIdx++)
			{
				CornerIndex[CornerIdx] = Corners[TriIdx * 3 + CornerIdx];
				P[CornerIdx] = Vertices[CornerIndex[CornerIdx]];
			}

			const FVector3f Edge21 = P[1] - P[2];
			const FVector3f Edge20 = P[0] - P[2];
			const FVector3f TriNormal = (Edge21 ^ Edge20).GetSafeNormal();

			if (UVGetter)
			{
				const FVector2f T1 = UVGetter(CornerIndex[0]);
				const FVector2f T2 = UVGetter(CornerIndex[1]);
				const FVector2f T3 = UVGetter(CornerIndex[2]);

				FMatrix44f ParameterToLocal(
					FPlane4f(P[1].X - P[0].X, P[1].Y - P[0].Y, P[1].Z - P[0].Z, 0),
					FPlane4f(P[2].X - P[0].X, P[2].Y - P[0].Y, P[2].Z - P[0].Z, 0),
					FPlane4f(P[0].X, P[0].Y, P[0].Z, 0),
					FPlane4f(0, 0, 0, 1)
				);

				FMatrix44f ParameterToTexture(
					FPlane4f(T2.X - T1.X, T2.Y - T1.Y, 0, 0),
					FPlane4f(T3.X - T1.X, T3.Y - T1.Y, 0, 0),
					FPlane4f(T1.X, T1.Y, 1, 0),
					FPlane4f(0, 0, 0, 1)
				);

				const FMatrix44f TextureToLocal = ParameterToTexture.Inverse() * ParameterToLocal;

				FaceTangentX[TriIdx] = TextureToLocal.TransformVector(FVector3f(1, 0, 0)).GetSafeNormal();
				FaceTangentY[TriIdx] = TextureToLocal.TransformVector(FVector3f(0, 1, 0)).GetSafeNormal();
			}
			else
			{
				FaceTangentX[TriIdx] = Edge20.GetSafeNormal();
				FaceTangentY[TriIdx] = (FaceTangentX[TriIdx] ^ TriNormal).GetSafeNormal();
			}

			FaceTangentZ[TriIdx] = TriNormal;
		}


		TArray<FVector3f> VertexTangentXSum, VertexTangentYSum, VertexTangentZSum;
		VertexTangentXSum.AddZeroed(NumVertices);
		VertexTangentYSum.AddZeroed(NumVertices);
		VertexTangentZSum.AddZeroed(NumVertices);

		// Latest triangle first. Normals use the smoothing set; tangents only the triangles sharing this vertex index.
		for (uint32 VertxIdx = 0; VertxIdx < NumVertices; VertxIdx++)
		{
			if (bHasDuplicates)
			{
				for (uint32 Index = SmoothNum[VertxIdx]; Index-- > 0;)
				{
					VertexTangentZSum[VertxIdx] += FaceTangentZ[Smooth[SmoothStart[VertxIdx] + Index]];
				}
			}
			else
			{
				for (uint32 Index = VertTriStart[VertxIdx + 1]; Index-- > VertTriStart[VertxIdx];)
				{
					VertexTangentZSum[VertxIdx] += FaceTangentZ[VertTris[Index]];
				}
			}

			for (uint32 Index = VertTriStart[VertxIdx + 1]; Index-- > VertTriStart[VertxIdx];)
			{
				const uint32 TriIdx = VertTris[Index];
				VertexTangentXSum[VertxIdx] += FaceTangentX[TriIdx];
				VertexTangentYSum[VertxIdx] += FaceTangentY[TriIdx];
			}
		}

		for (uint32 VertxIdx = 0; VertxIdx < NumVertices; VertxIdx++)
		{
			FVector3f& TangentX = VertexTangentXSum[VertxIdx];
			FVector3f& TangentY = VertexTangentYSum[VertxIdx];
			FVector3f& TangentZ = VertexTangentZSum[VertxIdx];

			TangentX.Normalize();
			TangentZ.Normalize();

			// Gram-Schmidt: make X orthonormal to Z.
			TangentX -= TangentZ * (TangentZ | TangentX);
			TangentX.Normalize();
			TangentY.Normalize();

			TangentsSetter(VertxIdx, TangentX, TangentY, TangentZ);
		}
	}


	// Array-view entry point. The setter receives (tangent X, normal Z); the binormal is dropped.
	template <typename TriangleType>
	void GenerateTangents(TConstArrayView<const TriangleType> Triangles, TConstArrayView<const FVector3f> Vertices,
	                      const TFunction<FVector2f(int32)>& UVGetter, const TFunctionRef<void(int32, FVector3f, FVector3f)>& TangentsSetter, bool bComputeSmoothNormals = true)
	{
		GenerateTangentsImpl<TriangleType>(Triangles, Vertices, UVGetter,
			[&TangentsSetter](int32 VertIdx, FVector3f TangentX, FVector3f /*TangentY*/, FVector3f TangentZ)
			{
				TangentsSetter(VertIdx, TangentX, TangentZ);
			},
			bComputeSmoothNormals);
	}

	// Reads Position/Triangles (+ optional TexCoords) and replaces the Tangents stream with normal-precision tangents.
	REALTIMEMESHCOMPONENT_API void GenerateTangents(RealtimeMesh::FRealtimeMeshStreamSet& StreamSet, bool bComputeSmoothNormals = true);
}
