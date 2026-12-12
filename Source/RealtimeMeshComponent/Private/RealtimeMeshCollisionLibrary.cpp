// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.


#include "RealtimeMeshCollisionLibrary.h"

#include "RealtimeMeshComponent.h"
#include "RealtimeMeshComponentModule.h"
#include "Core/RealtimeMeshBuilder.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "Chaos/ImplicitObjectScaled.h"
#include "Chaos/ImplicitObjectTransformed.h"
#include "RealtimeMeshUpdateDiagnostics.h"
#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"


bool URealtimeMeshCollisionTools::FindCollisionUVRealtimeMesh(const FHitResult& Hit, int32 UVChannel, FVector2D& UV)
{
	bool bSuccess = false;
	
	if (UPhysicsSettings::Get()->bSupportUVFromHitResults)
	{
		if (URealtimeMeshComponent* HitComp = Cast<URealtimeMeshComponent>(Hit.Component.Get()))
		{
			const UBodySetup* BodySetup = HitComp->GetBodySetup();
			const URealtimeMesh* RealtimeMesh = HitComp->GetRealtimeMesh();
			const FBodyInstance* BodyInstance = HitComp->GetBodyInstance();
			if (BodySetup && RealtimeMesh && BodyInstance)
			{
				// The hit's ElementIndex is the shape's index in the physics body, which holds simple shapes before the
				// triangle meshes, and the shapes of welded bodies too: find which of this body setup's meshes it is.
				int32 TriangleMeshIndex = INDEX_NONE;
				FPhysicsInterface::ExecuteRead(BodyInstance->GetActorReferenceWithWelding(), [&](const FPhysicsActorHandle& Actor)
				{
					TArray<FPhysicsShapeHandle> Shapes;
					FPhysicsInterface::GetAllShapes_AssumedLocked(Actor, Shapes);
					if (Shapes.IsValidIndex(Hit.ElementIndex))
					{
						const Chaos::FImplicitObject* Geometry = &Shapes[Hit.ElementIndex].GetGeometry();
						if (const Chaos::TImplicitObjectTransformed<Chaos::FReal, 3>* Transformed = Geometry->template GetObject<Chaos::TImplicitObjectTransformed<Chaos::FReal, 3>>())
						{
							Geometry = Transformed->GetTransformedObject();
						}
						Chaos::FVec3 Scale;
						Chaos::FReal Margin;
						const Chaos::FTriangleMeshImplicitObject* TriangleMesh = Geometry ? Chaos::UnwrapImplicit<Chaos::FTriangleMeshImplicitObject>(*Geometry, Scale, Margin) : nullptr;
						TriangleMeshIndex = TriangleMesh ? BodySetup->TriMeshGeometries.IndexOfByPredicate([TriangleMesh](const Chaos::FTriangleMeshImplicitObjectPtr& Mesh) { return Mesh.GetReference() == TriangleMesh; }) : INDEX_NONE;
					}
				});

				const FVector LocalHitPos = HitComp->GetComponentToWorld().InverseTransformPosition(Hit.Location);
				bSuccess = TriangleMeshIndex != INDEX_NONE && RealtimeMesh->CalcTexCoordAtLocationOnTriangleMesh(LocalHitPos, TriangleMeshIndex, Hit.FaceIndex, UVChannel, UV);
			}
		}
	}

	return bSuccess;
}

void URealtimeMeshCollisionTools::CookConvexHull(FRealtimeMeshCollisionConvex& ConvexHull)
{
	if (!ConvexHull.NeedsCook())
	{
		return;
	}

	// Chaos never applies a convex element's transform, so bake it into the hull as UBodySetup's own cook does.
	FTransform ElementTransform(ConvexHull.Rotation.Quaternion(), ConvexHull.Center);
	if (!ElementTransform.IsValid())
	{
		UE_LOG(LogRealtimeMesh, Warning, TEXT("Convex hull '%s' has an invalid Center/Rotation; cooking it untransformed."), *ConvexHull.Name.ToString());
		ElementTransform = FTransform::Identity;
	}

	Chaos::FConvexPtr CookedHull;
	const int32 NumHullVerts = ConvexHull.Vertices.Num();
	if (NumHullVerts > 0)
	{
		TArray<Chaos::FConvex::FVec3Type> ConvexVertices;
		ConvexVertices.SetNumUninitialized(NumHullVerts);
		for (int32 VertIndex = 0; VertIndex < NumHullVerts; ++VertIndex)
		{
			ConvexVertices[VertIndex] = Chaos::FConvex::FVec3Type(ElementTransform.TransformPosition(ConvexHull.Vertices[VertIndex]));
		}

		// Margin is always zero on convex shapes - they are intended to be instanced
		CookedHull = Chaos::FConvexPtr(new Chaos::FConvex(ConvexVertices, 0.0f));
	}

	ConvexHull.Cooked = MakeShared<FRealtimeMeshCookedConvexMeshData>(CookedHull, ConvexHull.Center, ConvexHull.Rotation);
}

void URealtimeMeshCollisionTools::ShareCookedMesh(const FRealtimeMeshCollisionMesh& Source, const FRealtimeMeshCollisionMesh& Target)
{
	Target.Cooked = Source.Cooked;
}

void URealtimeMeshCollisionTools::ShareCookedMesh(const FRealtimeMeshCollisionConvex& Source, const FRealtimeMeshCollisionConvex& Target)
{
	Target.Cooked = Source.Cooked;
}

void URealtimeMeshCollisionTools::SetCookedMesh(const FRealtimeMeshCollisionMesh& CollisionMesh, const TSharedPtr<FRealtimeMeshCookedTriMeshData>& Cooked)
{
	CollisionMesh.Cooked = Cooked;
}

void URealtimeMeshCollisionTools::CookComplexMesh(FRealtimeMeshCollisionMesh& CollisionMesh)
{
	if(CollisionMesh.Vertices.Num() == 0)
	{
		CollisionMesh.Cooked = MakeShared<FRealtimeMeshCookedTriMeshData>();
		return;
	}

	RealtimeMesh::Diagnostics::CountCollisionEvent(RealtimeMesh::Diagnostics::ECollisionEvent::TriangleMeshCooked);

	TArray<FVector3f> FinalVerts = CollisionMesh.Vertices;

	TArray<int32> FinalIndices;
	FinalIndices.Reserve(CollisionMesh.Triangles.Num() * 3);
	for(const RealtimeMesh::TIndex3<int32>& Tri : CollisionMesh.Triangles)
	{
		// Winding is flipped here to the physics convention: CW in left-handed coordinates (CCW in RH),
		// the opposite of most of the engine.
		FinalIndices.Add(CollisionMesh.bFlipNormals ? Tri.V1 : Tri.V0);
		FinalIndices.Add(CollisionMesh.bFlipNormals ? Tri.V0 : Tri.V1);
		FinalIndices.Add(Tri.V2);
	}

	Chaos::FTriangleMeshImplicitObject::ParticlesType TriMeshParticles;
	TriMeshParticles.AddParticles(FinalVerts.Num());

	const int32 NumVerts = FinalVerts.Num();
	for(int32 VertIndex = 0; VertIndex < NumVerts; ++VertIndex)
	{
		TriMeshParticles.SetX(VertIndex, FinalVerts[VertIndex]);
	}

	TArray<int32> OutVertexRemap;
	TArray<int32> OutFaceRemap;

	auto LambdaHelper = [&CollisionMesh, &FinalVerts, &FinalIndices, &TriMeshParticles, &OutFaceRemap, &OutVertexRemap](auto& Triangles)
	{
		const int32 NumTriangles = FinalIndices.Num() / 3;
		bool bHasMaterials = CollisionMesh.Materials.Num() > 0;
		TArray<uint16> MaterialIndices;

		if(bHasMaterials)
		{
			MaterialIndices.Reserve(NumTriangles);
		}

		// Need to rebuild face remap array, in case there are any invalid triangles
		TArray<int32> OldFaceRemap = MoveTemp(OutFaceRemap);
		OutFaceRemap.Reserve(OldFaceRemap.Num());

		Triangles.Reserve(NumTriangles);
		for(int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
		{
			const int32 BaseIndex = TriangleIndex * 3;
			const bool bIsValidTriangle = Chaos::FConvexBuilder::IsValidTriangle(
				FinalVerts[FinalIndices[BaseIndex]],
				FinalVerts[FinalIndices[BaseIndex + 1]],
				FinalVerts[FinalIndices[BaseIndex + 2]]);

			if(bIsValidTriangle)
			{
				Triangles.Add(Chaos::TVector<int32, 3>(FinalIndices[BaseIndex], FinalIndices[BaseIndex + 1], FinalIndices[BaseIndex + 2]));
				OutFaceRemap.Add(OldFaceRemap.IsEmpty()? TriangleIndex : OldFaceRemap[TriangleIndex]);

				if(bHasMaterials)
				{
					{
						if(ensure(CollisionMesh.Materials.IsValidIndex(TriangleIndex)))
						{
							MaterialIndices.Add(CollisionMesh.Materials[TriangleIndex]);
						}
						else
						{
							MaterialIndices.Empty();
							bHasMaterials = false;
						}
					}
				}
			}
		}

		TUniquePtr<TArray<int32>> OutFaceRemapPtr = MakeUnique<TArray<int32>>(OutFaceRemap);
		TUniquePtr<TArray<int32>> OutVertexRemapPtr = Chaos::TriMeshPerPolySupport ? MakeUnique<TArray<int32>>(OutVertexRemap) : nullptr;
		
		
		auto* RawMesh = new Chaos::FTriangleMeshImplicitObject(MoveTemp(TriMeshParticles), MoveTemp(Triangles), MoveTemp(MaterialIndices), MoveTemp(OutFaceRemapPtr), MoveTemp(OutVertexRemapPtr));
		auto CookedMesh = Chaos::FTriangleMeshImplicitObjectPtr(RawMesh);
		
		// Propagate remapped indices from the FTriangleMeshImplicitObject back to the remap array
		for (int32 TriangleIndex = 0; TriangleIndex < OutFaceRemap.Num(); TriangleIndex++)
		{
			OutFaceRemap[TriangleIndex] = CookedMesh->GetExternalFaceIndexFromInternal(TriangleIndex);
		}
		
		FRealtimeMeshCollisionMeshCookedUVData UVInfo;
		if (UPhysicsSettings::Get()->bSupportUVFromHitResults)
		{
			UVInfo.FillFromTriMesh(CollisionMesh);
		}
		
		CollisionMesh.Cooked = MakeShared<FRealtimeMeshCookedTriMeshData>(CookedMesh,
			MoveTemp(OutVertexRemap), MoveTemp(OutFaceRemap), MoveTemp(UVInfo));
	};

	if(FinalVerts.Num() < TNumericLimits<uint16>::Max())
	{
		TArray<Chaos::TVector<uint16, 3>> TrianglesSmallIdx;
		LambdaHelper(TrianglesSmallIdx);
	}
	else
	{
		TArray<Chaos::TVector<int32, 3>> TrianglesLargeIdx;
		LambdaHelper(TrianglesLargeIdx);
	}	
}

void URealtimeMeshCollisionTools::CopySimpleGeometryToBodySetup(const FRealtimeMeshSimpleGeometry& SimpleGeom, UBodySetup* BodySetup)
{
	for (const auto& Sphere : SimpleGeom.Spheres)
	{
		auto& BodySphere = BodySetup->AggGeom.SphereElems.AddDefaulted_GetRef();
		BodySphere.Radius = Sphere.Radius;
		BodySphere.Center = Sphere.Center;
		BodySphere.SetContributeToMass(Sphere.bContributesToMass);
		BodySphere.SetName(Sphere.Name);
	}

	for (const auto& Box : SimpleGeom.Boxes)
	{
		auto& BodyBox = BodySetup->AggGeom.BoxElems.AddDefaulted_GetRef();
		BodyBox.X = Box.Extents.X;
		BodyBox.Y = Box.Extents.Y;
		BodyBox.Z = Box.Extents.Z;
		BodyBox.Center = Box.Center;
		BodyBox.Rotation = Box.Rotation;
		BodyBox.SetContributeToMass(Box.bContributesToMass);
		BodyBox.SetName(Box.Name);
	}

	for (const auto& Capsule : SimpleGeom.Capsules)
	{
		auto& BodyCapsule = BodySetup->AggGeom.SphylElems.AddDefaulted_GetRef();
		BodyCapsule.Radius = Capsule.Radius;
		BodyCapsule.Length = Capsule.Length;
		BodyCapsule.Center = Capsule.Center;
		BodyCapsule.Rotation = Capsule.Rotation;
		BodyCapsule.SetContributeToMass(Capsule.bContributesToMass);
		BodyCapsule.SetName(Capsule.Name);
	}

	for (const auto& TaperedCapsule : SimpleGeom.TaperedCapsules)
	{
		auto& BodyTaperedCapsule = BodySetup->AggGeom.TaperedCapsuleElems.AddDefaulted_GetRef();
		BodyTaperedCapsule.Radius0 = TaperedCapsule.RadiusA;
		BodyTaperedCapsule.Radius1 = TaperedCapsule.RadiusB;
		BodyTaperedCapsule.Length = TaperedCapsule.Length;
		BodyTaperedCapsule.Center = TaperedCapsule.Center;
		BodyTaperedCapsule.Rotation = TaperedCapsule.Rotation;
		BodyTaperedCapsule.SetContributeToMass(TaperedCapsule.bContributesToMass);
		BodyTaperedCapsule.SetName(TaperedCapsule.Name);
	}

	for (const auto& Convex : SimpleGeom.ConvexHulls)
	{
		if (Convex.GetVertices().Num() == 0)
		{
			UE_LOG(LogRealtimeMesh, Warning, TEXT("Skipping convex hull '%s': it has no vertices."), *Convex.Name.ToString());
			continue;
		}

		auto& BodyConvex = BodySetup->AggGeom.ConvexElems.AddDefaulted_GetRef();
		BodyConvex.VertexData = Convex.GetVertices();
		BodyConvex.SetTransform(FTransform(Convex.Rotation.Quaternion(), Convex.Center));
		BodyConvex.UpdateElemBox();
		BodyConvex.SetContributeToMass(Convex.bContributesToMass);
		BodyConvex.SetName(Convex.Name);

		if (Convex.HasCookedMesh())
		{
			const auto CookedMeshData = Convex.GetCooked();
			auto MeshData = CookedMeshData->GetNonMirrored();
			BodyConvex.SetConvexMeshObject(MoveTemp(MeshData));
		}
	}
}

void URealtimeMeshCollisionTools::CopyComplexGeometryToBodySetup(const FRealtimeMeshComplexGeometry& ComplexGeom, UBodySetup* BodySetup, TArray<FRealtimeMeshCollisionMeshCookedUVData>& OutUVData)
{
	for (const auto& Mesh : ComplexGeom.Meshes)
	{
		if (Mesh.HasCookedMesh())
		{
			const auto CookedMeshData = Mesh.GetCooked();
			auto MeshData = CookedMeshData->GetMesh();

			BodySetup->TriMeshGeometries.Add(MeshData);
			BodySetup->bCreatedPhysicsMeshes = true;

			OutUVData.Add(CookedMeshData->GetUVInfo());
		}
	}	
}

namespace
{
	// Finds the position/triangle/texcoord streams. Returns false (with a warning) if the set can't be used for collision.
	bool ValidateCollisionAppendStreams(const RealtimeMesh::FRealtimeMeshStreamSet& Streams,
		const RealtimeMesh::FRealtimeMeshStream*& OutPositionStream,
		const RealtimeMesh::FRealtimeMeshStream*& OutTriangleStream,
		const RealtimeMesh::FRealtimeMeshStream*& OutTexCoordsStream)
	{
		using namespace RealtimeMesh;

		OutPositionStream = Streams.Find(FRealtimeMeshStreams::Position);
		OutTriangleStream = Streams.Find(FRealtimeMeshStreams::Triangles);
		OutTexCoordsStream = Streams.Find(FRealtimeMeshStreamKey(FRealtimeMeshStreams::TexCoords));

		if (!OutPositionStream || !OutTriangleStream)
		{
			UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Unable to append collision vertices: missing position or triangle stream."));
			return false;
		}

		if (OutPositionStream->Num() < 3 || (OutTriangleStream->Num() * OutTriangleStream->GetNumElements()) < 3)
		{
			UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Unable to append collision vertices: not enough elements in streams."));
			return false;
		}

		if (!OutPositionStream->CanConvertTo<FVector3f>())
		{
			UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Unable to append collision vertices: position stream not convertible to FVector3f"));
			return false;
		}

		return true;
	}
}

namespace
{
	// A triangle index stream read as one flat array of indices: three per row and one per row lay
	// out the same, so only the index width matters.
	struct FFlatIndexView
	{
		const void* Data = nullptr;
		int64 NumIndices = 0;
		bool b32Bit = true;
		// int16 indices are read signed, so a negative one is out of range rather than a large index.
		bool bSigned16 = false;
	};

	// Index streams hold 16 or 32-bit indices (FRealtimeMeshStreamSchema). Anything else is converted
	// into Converted, which then backs the view.
	bool GetFlatIndices(const RealtimeMesh::FRealtimeMeshStream& Stream, TOptional<RealtimeMesh::FRealtimeMeshStream>& Converted, FFlatIndexView& OutView)
	{
		using namespace RealtimeMesh;

		const FRealtimeMeshElementType ElementType = Stream.GetElementType();
		const RealtimeMesh::FRealtimeMeshStream* Source = &Stream;
		if (ElementType == GetRealtimeMeshDataElementType<uint16>() || ElementType == GetRealtimeMeshDataElementType<int16>())
		{
			OutView.b32Bit = false;
			OutView.bSigned16 = ElementType == GetRealtimeMeshDataElementType<int16>();
		}
		else if (ElementType != GetRealtimeMeshDataElementType<uint32>() && ElementType != GetRealtimeMeshDataElementType<int32>())
		{
			Converted.Emplace(Stream);
			if (!Converted->ConvertTo(FRealtimeMeshBufferLayout(GetRealtimeMeshDataElementType<uint32>(), Stream.GetNumElements())))
			{
				UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Unable to append collision triangles: the triangle stream's indices can't be read as integers."));
				return false;
			}
			Source = &Converted.GetValue();
		}
		OutView.Data = Source->GetData();
		OutView.NumIndices = static_cast<int64>(Source->Num()) * Source->GetNumElements();
		return true;
	}

	template <typename IndexType, typename FuncType>
	void ForEachTriangle(const FFlatIndexView& View, int64 FirstTriangle, int64 NumTriangles, FuncType&& Func)
	{
		const IndexType* Indices = static_cast<const IndexType*>(View.Data) + FirstTriangle * 3;
		for (int64 Triangle = 0; Triangle < NumTriangles; ++Triangle, Indices += 3)
		{
			Func(static_cast<uint32>(Indices[0]), static_cast<uint32>(Indices[1]), static_cast<uint32>(Indices[2]));
		}
	}

	template <typename FuncType>
	void ForEachTriangle(const FFlatIndexView& View, int64 FirstTriangle, int64 NumTriangles, FuncType&& Func)
	{
		if (View.b32Bit)
		{
			ForEachTriangle<uint32>(View, FirstTriangle, NumTriangles, Forward<FuncType>(Func));
		}
		else if (View.bSigned16)
		{
			ForEachTriangle<int16>(View, FirstTriangle, NumTriangles, Forward<FuncType>(Func));
		}
		else
		{
			ForEachTriangle<uint16>(View, FirstTriangle, NumTriangles, Forward<FuncType>(Func));
		}
	}

	// Reads UV channel Channel of source vertex Vertex.
	struct FTexCoordReader
	{
		const uint8* Data = nullptr;
		int32 Stride = 0;
		int32 ChannelOffset = 0;
		int32 NumRows = 0;
		bool bHalf = false;
		TOptional<RealtimeMesh::FRealtimeMeshStream> Converted;

		FTexCoordReader(const RealtimeMesh::FRealtimeMeshStream& Stream, int32 Channel)
		{
			using namespace RealtimeMesh;
			const RealtimeMesh::FRealtimeMeshStream* Source = &Stream;
			const FRealtimeMeshElementType ElementType = Stream.GetElementType();
			bHalf = ElementType == GetRealtimeMeshDataElementType<FVector2DHalf>();
			if (!bHalf && ElementType != GetRealtimeMeshDataElementType<FVector2f>())
			{
				Converted.Emplace(Stream);
				if (!Converted->ConvertTo(FRealtimeMeshBufferLayout(GetRealtimeMeshDataElementType<FVector2f>(), Stream.GetNumElements())))
				{
					return;
				}
				Source = &Converted.GetValue();
			}
			Data = static_cast<const uint8*>(Source->GetData());
			Stride = Source->GetStride();
			ChannelOffset = Source->GetElementStride() * Channel;
			NumRows = Source->Num();
		}

		FVector2f Read(int32 Vertex) const
		{
			if (Vertex >= NumRows || !Data)
			{
				return FVector2f::ZeroVector;
			}
			const uint8* Row = Data + static_cast<int64>(Vertex) * Stride + ChannelOffset;
			if (bHalf)
			{
				FVector2DHalf Value;
				FMemory::Memcpy(&Value, Row, sizeof(Value));
				return FVector2f(Value);
			}
			FVector2f Value;
			FMemory::Memcpy(&Value, Row, sizeof(Value));
			return Value;
		}
	};

	// Sizes every UV channel of CollisionMesh to its vertex count (new entries zero), adding channels up
	// to the source's count, or one channel when the source has none.
	void ConformCollisionTexCoords(TArray<TArray<FVector2f>>& TexCoords, int32 NumVertices, const RealtimeMesh::FRealtimeMeshStream* TexCoordsStream)
	{
		const int32 NumChannels = FMath::Max3(TexCoords.Num(), TexCoordsStream ? TexCoordsStream->GetNumElements() : 0, 1);
		TexCoords.SetNum(NumChannels);
		for (TArray<FVector2f>& Channel : TexCoords)
		{
			Channel.SetNumZeroed(NumVertices);
		}
	}
}

bool URealtimeMeshCollisionTools::AppendStreamsToCollisionMesh(FRealtimeMeshCollisionMesh& CollisionMesh, const RealtimeMesh::FRealtimeMeshStreamSet& Streams, int32 MaterialIndex)
{
	using namespace RealtimeMesh;

	const FRealtimeMeshStream* PositionStream = nullptr;
	const FRealtimeMeshStream* TriangleStream = nullptr;
	const FRealtimeMeshStream* TexCoordsStream = nullptr;
	if (!ValidateCollisionAppendStreams(Streams, PositionStream, TriangleStream, TexCoordsStream))
	{
		return false;
	}

	TOptional<FRealtimeMeshStream> ConvertedIndices;
	FFlatIndexView Indices;
	if (!GetFlatIndices(*TriangleStream, ConvertedIndices, Indices))
	{
		return false;
	}

	CollisionMesh.ReleaseCooked();
	
	const int32 StartVertexIndex = CollisionMesh.Vertices.Num();

	PositionStream->CopyTo(CollisionMesh.Vertices);

	if (UPhysicsSettings::Get()->bSupportUVFromHitResults)
	{
		ConformCollisionTexCoords(CollisionMesh.TexCoords, CollisionMesh.Vertices.Num(), TexCoordsStream);
		if (TexCoordsStream)
		{
			// Vertices append at StartVertexIndex, so source vertex V is collision vertex StartVertexIndex + V.
			const int32 NumUVsToCopy = FMath::Min(TexCoordsStream->Num(), PositionStream->Num());
			for (int32 ChannelIndex = 0; ChannelIndex < TexCoordsStream->GetNumElements(); ChannelIndex++)
			{
				const FTexCoordReader UVData(*TexCoordsStream, ChannelIndex);
				TArray<FVector2f>& CollisionUVChannel = CollisionMesh.TexCoords[ChannelIndex];
				for (int32 Vertex = 0; Vertex < NumUVsToCopy; Vertex++)
				{
					CollisionUVChannel[StartVertexIndex + Vertex] = UVData.Read(Vertex);
				}
			}
		}
	}

	const int64 NumTriangles = Indices.NumIndices / 3;
	CollisionMesh.Triangles.Reserve(CollisionMesh.Triangles.Num() + static_cast<int32>(NumTriangles));
	CollisionMesh.Materials.Reserve(CollisionMesh.Triangles.Num() + static_cast<int32>(NumTriangles));

	// Materials are per triangle, so pad any existing triangles that have none.
	CollisionMesh.Materials.SetNumZeroed(CollisionMesh.Triangles.Num());

	const uint32 NumSourceVertices = static_cast<uint32>(PositionStream->Num());
	int32 NumSkippedTriangles = 0;
	ForEachTriangle(Indices, 0, NumTriangles, [&](uint32 V0, uint32 V1, uint32 V2)
	{
		if (V0 >= NumSourceVertices || V1 >= NumSourceVertices || V2 >= NumSourceVertices)
		{
			NumSkippedTriangles++;
			return;
		}
		CollisionMesh.Triangles.Add(TIndex3<int32>(V0 + StartVertexIndex, V1 + StartVertexIndex, V2 + StartVertexIndex));
		CollisionMesh.Materials.Add(MaterialIndex);
	});

	if (NumSkippedTriangles > 0)
	{
		UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("AppendStreamsToCollisionMesh: skipped %d triangle(s) with a vertex index past the %u vertices in the stream."),
			NumSkippedTriangles, NumSourceVertices);
	}
	RealtimeMesh::Diagnostics::CountTrianglesExtracted(NumTriangles - NumSkippedTriangles);

	return true;
}

bool URealtimeMeshCollisionTools::AppendStreamsToCollisionMesh(FRealtimeMeshCollisionMesh& CollisionMesh, const RealtimeMesh::FRealtimeMeshStreamSet& Streams, int32 MaterialIndex,
	int32 FirstTriangle, int32 TriangleCount)
{
	return AppendTrianglesToCollisionMesh(CollisionMesh, Streams, MaterialIndex, FirstTriangle, TriangleCount);
}

bool URealtimeMeshCollisionTools::AppendStreamsToCollisionMesh(FRealtimeMeshCollisionMesh& CollisionMesh, const RealtimeMesh::FRealtimeMeshStreamSet& Streams, int32 MaterialIndex,
	const FRealtimeMeshStreamRange& StreamRange)
{
	const int32 FirstIndex = StreamRange.GetMinIndex();
	return AppendTrianglesToCollisionMesh(CollisionMesh, Streams, MaterialIndex, FirstIndex / REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE,
		StreamRange.NumPrimitives(REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE));
}

bool URealtimeMeshCollisionTools::AppendTrianglesToCollisionMesh(FRealtimeMeshCollisionMesh& CollisionMesh, const RealtimeMesh::FRealtimeMeshStreamSet& Streams, int32 MaterialIndex,
	int32 FirstTriangle, int32 TriangleCount)
{
	using namespace RealtimeMesh;

	const FRealtimeMeshStream* PositionStream = nullptr;
	const FRealtimeMeshStream* TriangleStream = nullptr;
	const FRealtimeMeshStream* TexCoordsStream = nullptr;
	if (!ValidateCollisionAppendStreams(Streams, PositionStream, TriangleStream, TexCoordsStream))
	{
		return false;
	}

	TOptional<FRealtimeMeshStream> ConvertedIndices;
	FFlatIndexView Indices;
	if (!GetFlatIndices(*TriangleStream, ConvertedIndices, Indices))
	{
		return false;
	}

	CollisionMesh.ReleaseCooked();

	// Clamp the requested range to the stream.
	const int64 NumAvailableTriangles = Indices.NumIndices / 3;
	if (FirstTriangle < 0 || TriangleCount < 0 || FirstTriangle > NumAvailableTriangles || TriangleCount > NumAvailableTriangles - FirstTriangle)
	{
		UE_LOG(LogRealtimeMeshInterface, Warning,
			TEXT("AppendStreamsToCollisionMesh: triangle range [%d, %d) out of bounds for stream of %lld triangles; clamping."),
			FirstTriangle, FirstTriangle + TriangleCount, NumAvailableTriangles);
	}
	const int64 WindowStart = FMath::Clamp<int64>(FirstTriangle, 0, NumAvailableTriangles);
	const int64 WindowEnd = FMath::Clamp<int64>(static_cast<int64>(FirstTriangle) + FMath::Max(TriangleCount, 0), WindowStart, NumAvailableTriangles);
	const int64 NumWindowTriangles = WindowEnd - WindowStart;

	// Collision keeps only the vertices the triangles use, in source order.
	const int32 NumSourceVertices = PositionStream->Num();
	auto IsValidTriangle = [NumSourceVertices](uint32 V0, uint32 V1, uint32 V2)
	{
		return V0 < static_cast<uint32>(NumSourceVertices) && V1 < static_cast<uint32>(NumSourceVertices) && V2 < static_cast<uint32>(NumSourceVertices);
	};

	// The span of vertices the triangles use.
	int32 NumSkippedTriangles = 0;
	uint32 MinUsed = MAX_uint32;
	uint32 MaxUsed = 0;
	ForEachTriangle(Indices, WindowStart, NumWindowTriangles, [&](uint32 V0, uint32 V1, uint32 V2)
	{
		if (!IsValidTriangle(V0, V1, V2))
		{
			NumSkippedTriangles++;
			return;
		}
		MinUsed = FMath::Min3(MinUsed, V0, FMath::Min(V1, V2));
		MaxUsed = FMath::Max3(MaxUsed, V0, FMath::Max(V1, V2));
	});
	const int64 NumValidTriangles = NumWindowTriangles - NumSkippedTriangles;

	if (NumSkippedTriangles > 0)
	{
		UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("AppendStreamsToCollisionMesh: skipped %d triangle(s) with a vertex index past the %d vertices in the stream."),
			NumSkippedTriangles, NumSourceVertices);
	}

	// Materials are per triangle, so pad any existing triangles that have none.
	CollisionMesh.Materials.SetNumZeroed(CollisionMesh.Triangles.Num());

	const int32 OriginalVertexCount = CollisionMesh.Vertices.Num();
	const int32 DomainMin = NumValidTriangles > 0 ? static_cast<int32>(MinUsed) : 0;
	const int64 DomainNum = NumValidTriangles > 0 ? static_cast<int64>(MaxUsed) - MinUsed + 1 : 0;

	// Which vertices in the span are used: a bit per vertex when the span is near the number of indices, else the
	// sorted indices themselves, so a few triangles spread over a large stream cost what they use.
	const bool bDense = DomainNum <= NumValidTriangles * 3 * 4 + 64;
	TArray<int32> UsedVertices;
	int32 NumUsed = 0;
	TArray<uint32> UsedBits;
	if (bDense && DomainNum > 0)
	{
		UsedBits.SetNumZeroed(static_cast<int32>((DomainNum + 31) / 32));
		auto Mark = [&](uint32 Vertex)
		{
			const uint32 Local = Vertex - static_cast<uint32>(DomainMin);
			uint32& Word = UsedBits[Local >> 5];
			const uint32 Bit = 1u << (Local & 31);
			NumUsed += (Word & Bit) ? 0 : 1;
			Word |= Bit;
		};
		ForEachTriangle(Indices, WindowStart, NumWindowTriangles, [&](uint32 V0, uint32 V1, uint32 V2)
		{
			if (IsValidTriangle(V0, V1, V2))
			{
				Mark(V0);
				Mark(V1);
				Mark(V2);
			}
		});
	}
	else if (DomainNum > 0)
	{
		UsedVertices.Reserve(static_cast<int32>(NumValidTriangles * 3));
		ForEachTriangle(Indices, WindowStart, NumWindowTriangles, [&](uint32 V0, uint32 V1, uint32 V2)
		{
			if (IsValidTriangle(V0, V1, V2))
			{
				UsedVertices.Add(static_cast<int32>(V0));
				UsedVertices.Add(static_cast<int32>(V1));
				UsedVertices.Add(static_cast<int32>(V2));
			}
		});
		UsedVertices.Sort();
		UsedVertices.SetNum(Algo::Unique(UsedVertices));
		NumUsed = UsedVertices.Num();
	}
	const bool bContiguous = NumUsed > 0 && DomainNum == NumUsed;

	// Source vertex to collision vertex: an offset when the used vertices are contiguous, a table over the span when
	// dense, a binary search of the sorted used vertices otherwise.
	TArray<int32> Remap;
	if (bDense && NumUsed > 0 && !bContiguous)
	{
		Remap.SetNumUninitialized(static_cast<int32>(DomainNum));
		UsedVertices.Reserve(NumUsed);
		for (int32 Local = 0; Local < DomainNum; ++Local)
		{
			if (UsedBits[Local >> 5] & (1u << (Local & 31)))
			{
				Remap[Local] = OriginalVertexCount + UsedVertices.Num();
				UsedVertices.Add(DomainMin + Local);
			}
		}
	}
	auto RemapVertex = [&](uint32 Vertex) -> int32
	{
		if (bContiguous)
		{
			return static_cast<int32>(Vertex) - DomainMin + OriginalVertexCount;
		}
		if (bDense)
		{
			return Remap[static_cast<int32>(Vertex) - DomainMin];
		}
		return OriginalVertexCount + static_cast<int32>(Algo::LowerBound(UsedVertices, static_cast<int32>(Vertex)));
	};

	CollisionMesh.Vertices.SetNumUninitialized(OriginalVertexCount + NumUsed);
	FVector3f* OutPositions = CollisionMesh.Vertices.GetData() + OriginalVertexCount;
	if (bContiguous && PositionStream->IsOfType<FVector3f>())
	{
		FMemory::Memcpy(OutPositions, PositionStream->GetData<FVector3f>() + DomainMin, sizeof(FVector3f) * NumUsed);
	}
	else if (NumUsed > 0)
	{
		TRealtimeMeshStreamBuilder<const FVector3f, void> Positions(*PositionStream);
		for (int32 Index = 0; Index < NumUsed; ++Index)
		{
			OutPositions[Index] = Positions[bContiguous ? DomainMin + Index : UsedVertices[Index]];
		}
	}

	CollisionMesh.Triangles.Reserve(CollisionMesh.Triangles.Num() + static_cast<int32>(NumValidTriangles));
	CollisionMesh.Materials.Reserve(CollisionMesh.Triangles.Num() + static_cast<int32>(NumValidTriangles));
	ForEachTriangle(Indices, WindowStart, NumWindowTriangles, [&](uint32 V0, uint32 V1, uint32 V2)
	{
		if (IsValidTriangle(V0, V1, V2))
		{
			CollisionMesh.Triangles.Add(TIndex3<int32>(RemapVertex(V0), RemapVertex(V1), RemapVertex(V2)));
			CollisionMesh.Materials.Add(MaterialIndex);
		}
	});
	RealtimeMesh::Diagnostics::CountTrianglesExtracted(NumValidTriangles);

	if (UPhysicsSettings::Get()->bSupportUVFromHitResults)
	{
		ConformCollisionTexCoords(CollisionMesh.TexCoords, CollisionMesh.Vertices.Num(), TexCoordsStream);
		if (TexCoordsStream && TexCoordsStream->Num() > 0)
		{
			for (int32 ChannelIndex = 0; ChannelIndex < TexCoordsStream->GetNumElements(); ChannelIndex++)
			{
				const FTexCoordReader UVData(*TexCoordsStream, ChannelIndex);
				FVector2f* OutUVs = CollisionMesh.TexCoords[ChannelIndex].GetData() + OriginalVertexCount;
				for (int32 Index = 0; Index < NumUsed; ++Index)
				{
					OutUVs[Index] = UVData.Read(bContiguous ? DomainMin + Index : UsedVertices[Index]);
				}
			}
		}
	}

	return true;
}


// Sphere Functions

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::AddSphere(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                   const FRealtimeMeshCollisionSphere& InSphere, int32& OutIndex)
{
	OutIndex = SimpleGeometry.Spheres.Add(InSphere);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::InsertSphere(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                      int32 Index, const FRealtimeMeshCollisionSphere& InSphere, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Spheres.Insert(Index, InSphere);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::GetSphereByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                         FName SphereName, bool& OutSuccess, FRealtimeMeshCollisionSphere& OutSphere)
{
	OutSuccess = SimpleGeometry.Spheres.GetByName(SphereName, OutSphere);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::UpdateSphere(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                      int32 Index, const FRealtimeMeshCollisionSphere& InSphere, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Spheres.Update(Index, InSphere);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveSphere(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                      int32 Index, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Spheres.Remove(Index);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveSphereByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                            FName SphereName, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Spheres.Remove(SphereName);
	return SimpleGeometry;
}


// Box Functions

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::AddBox(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                const FRealtimeMeshCollisionBox& InBox, int32& OutIndex)
{
	OutIndex = SimpleGeometry.Boxes.Add(InBox);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::InsertBox(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                   int32 Index, const FRealtimeMeshCollisionBox& InBox, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Boxes.Insert(Index, InBox);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::GetBoxByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                      FName BoxName, bool& OutSuccess, FRealtimeMeshCollisionBox& OutBox)
{
	OutSuccess = SimpleGeometry.Boxes.GetByName(BoxName, OutBox);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::UpdateBox(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                   int32 Index, const FRealtimeMeshCollisionBox& InBox, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Boxes.Update(Index, InBox);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveBox(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                   int32 Index, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Boxes.Remove(Index);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveBoxByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                         FName BoxName, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Boxes.Remove(BoxName);
	return SimpleGeometry;
}


// Capsule Functions

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::AddCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                    const FRealtimeMeshCollisionCapsule& InCapsule, int32& OutIndex)
{
	OutIndex = SimpleGeometry.Capsules.Add(InCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::InsertCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                       int32 Index, const FRealtimeMeshCollisionCapsule& InCapsule, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Capsules.Insert(Index, InCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::GetCapsuleByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                          FName CapsuleName, bool& OutSuccess, FRealtimeMeshCollisionCapsule& OutCapsule)
{
	OutSuccess = SimpleGeometry.Capsules.GetByName(CapsuleName, OutCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::UpdateCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                       int32 Index, const FRealtimeMeshCollisionCapsule& InCapsule, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Capsules.Update(Index, InCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                       int32 Index, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Capsules.Remove(Index);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveCapsuleByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                             FName CapsuleName, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.Capsules.Remove(CapsuleName);
	return SimpleGeometry;
}


// Tapered Capsule Functions

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::AddTaperedCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                           const FRealtimeMeshCollisionTaperedCapsule& InTaperedCapsule, int32& OutIndex)
{
	OutIndex = SimpleGeometry.TaperedCapsules.Add(InTaperedCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::InsertTaperedCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                              int32 Index, const FRealtimeMeshCollisionTaperedCapsule& InTaperedCapsule,
                                                                                              bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.TaperedCapsules.Insert(Index, InTaperedCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::GetTaperedCapsuleByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                                 FName TaperedCapsuleName, bool& OutSuccess,
                                                                                                 FRealtimeMeshCollisionTaperedCapsule& OutTaperedCapsule)
{
	OutSuccess = SimpleGeometry.TaperedCapsules.GetByName(TaperedCapsuleName, OutTaperedCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::UpdateTaperedCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                              int32 Index, const FRealtimeMeshCollisionTaperedCapsule& InTaperedCapsule,
                                                                                              bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.TaperedCapsules.Update(Index, InTaperedCapsule);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveTaperedCapsule(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                              int32 Index, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.TaperedCapsules.Remove(Index);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveTaperedCapsuleByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                                    FName TaperedCapsuleName, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.TaperedCapsules.Remove(TaperedCapsuleName);
	return SimpleGeometry;
}


// Convex Functions

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::AddConvex(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                   const FRealtimeMeshCollisionConvex& InConvex, int32& OutIndex)
{
	OutIndex = SimpleGeometry.ConvexHulls.Add(InConvex);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::InsertConvex(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                      int32 Index, const FRealtimeMeshCollisionConvex& InConvex, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.ConvexHulls.Insert(Index, InConvex);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::GetConvexByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                         FName ConvexName, bool& OutSuccess, FRealtimeMeshCollisionConvex& OutConvex)
{
	OutSuccess = SimpleGeometry.ConvexHulls.GetByName(ConvexName, OutConvex);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::UpdateConvex(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                      int32 Index, const FRealtimeMeshCollisionConvex& InConvex, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.ConvexHulls.Update(Index, InConvex);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveConvex(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                      int32 Index, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.ConvexHulls.Remove(Index);
	return SimpleGeometry;
}

FRealtimeMeshSimpleGeometry& URealtimeMeshSimpleGeometryFunctionLibrary::RemoveConvexByName(FRealtimeMeshSimpleGeometry& SimpleGeometry,
                                                                                            FName ConvexName, bool& OutSuccess)
{
	OutSuccess = SimpleGeometry.ConvexHulls.Remove(ConvexName);
	return SimpleGeometry;
}


