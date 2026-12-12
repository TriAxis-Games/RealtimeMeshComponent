// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Core/RealtimeMeshKeys.h"
#include "Core/RealtimeMeshCollision.h"
#include "Core/RealtimeMeshDataStream.h"
#include "RealtimeMeshCore.h"
#include "Core/RealtimeMeshConfig.h"
#include "Core/RealtimeMeshLODConfig.h"
#include "Core/RealtimeMeshSectionConfig.h"
#include "Core/RealtimeMeshBufferSetConfig.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "RealtimeMeshSerializationGuards.h"

#include <cstddef>

// Pin the struct layouts the field-by-field serializers below depend on. If one fires, update the
// matching operator<< and bump the version.

static_assert(sizeof(FRealtimeMeshSectionConfig) == 8, "FRealtimeMeshSectionConfig layout changed; update its serializer and bump the version");
static_assert(offsetof(FRealtimeMeshSectionConfig, MaterialSlot) == 0, "FRealtimeMeshSectionConfig::MaterialSlot moved; update its serializer");
static_assert(offsetof(FRealtimeMeshSectionConfig, bIsVisible) == 4, "FRealtimeMeshSectionConfig::bIsVisible moved; update its serializer");
static_assert(offsetof(FRealtimeMeshSectionConfig, bCastsShadow) == 5, "FRealtimeMeshSectionConfig::bCastsShadow moved; update its serializer");
static_assert(offsetof(FRealtimeMeshSectionConfig, bIsMainPassRenderable) == 6, "FRealtimeMeshSectionConfig::bIsMainPassRenderable moved; update its serializer");
static_assert(offsetof(FRealtimeMeshSectionConfig, bForceOpaque) == 7, "FRealtimeMeshSectionConfig::bForceOpaque moved; update its serializer");

static_assert(sizeof(FRealtimeMeshBufferSetConfig) == 4, "FRealtimeMeshBufferSetConfig layout changed; update its serializer and bump the version");
static_assert(offsetof(FRealtimeMeshBufferSetConfig, DrawType) == 0, "FRealtimeMeshBufferSetConfig::DrawType moved; update its serializer");
static_assert(offsetof(FRealtimeMeshBufferSetConfig, bComputeWritable) == 1, "FRealtimeMeshBufferSetConfig::bComputeWritable moved; update its serializer");
static_assert(offsetof(FRealtimeMeshBufferSetConfig, bGenerateRayTracingGeometry) == 2, "FRealtimeMeshBufferSetConfig::bGenerateRayTracingGeometry moved; update its serializer");
static_assert(offsetof(FRealtimeMeshBufferSetConfig, bCPUWritable) == 3, "FRealtimeMeshBufferSetConfig::bCPUWritable moved; update its serializer");

// Meshes is private, so pin the single-member layout by size rather than offsetof.
static_assert(sizeof(FRealtimeMeshComplexGeometry) == sizeof(FSimpleShapeSet<FRealtimeMeshCollisionMesh>),
	"FRealtimeMeshComplexGeometry is no longer exactly one FSimpleShapeSet<FRealtimeMeshCollisionMesh>; update its serializer");

FArchive& operator<<(FArchive& Ar, FRealtimeMeshLODKey& Key)
{		
	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < RealtimeMesh::FRealtimeMeshVersion::DataRestructure)
	{
		uint8 OldLODIndex;
		Ar << OldLODIndex;
		Key.LODIndex = OldLODIndex;
	}
	else
	{
		Ar << Key.LODIndex;
	}
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshBufferSetKey& Key)
{
	// Formats:
	//  - Pre-DataRestructure: uint8 LODIndex + uint8 GroupIndex; SlotIndex derived from the legacy name's CRC.
	//  - Before SerializeSectionGroupKeySlotIndex: LODIndex + GroupName; SlotIndex derived from the name's CRC
	//    (groups sharing a name, like "PMC", collapse to one key in these assets).
	//  - Current: LODIndex + GroupName + SlotIndex.
	const bool bHasDirectSlotIndex =
		Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::SerializeSectionGroupKeySlotIndex;

	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < RealtimeMesh::FRealtimeMeshVersion::DataRestructure)
	{
		uint8 OldLODIndex;
		Ar << OldLODIndex;
		Key.LODIndex = OldLODIndex;
		uint8 OldGroupIndex;
		Ar << OldGroupIndex;
		Key.SlotName = FName("RM-Legacy-Group", OldGroupIndex);
	}
	else if (!bHasDirectSlotIndex)
	{
		Ar << Key.LODIndex;
		Ar << Key.SlotName;
	}
	else
	{
		Ar << Key.LODIndex;
		Ar << Key.SlotName;
		Ar << Key.SlotIndex;
	}

	if (Ar.IsLoading() && !bHasDirectSlotIndex)
	{
		const FString NameString = Key.SlotName.ToString();
		Key.SlotIndex = static_cast<int32>(FCrc::StrCrc32(*NameString));
	}

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshSectionKey& Key)
{
	// Formats:
	//  - Pre-DataRestructure: uint8 LODIndex + uint8 GroupIndex + uint16 SectionIndex; BufferSetSlotIndex
	//    derived from the legacy group name's CRC.
	//  - Before SerializeSectionKeyBufferSlotAndStreamType: LODIndex + GroupName + SectionName. GroupName was
	//    usually saved as NAME_None (giving INDEX_NONE), but a real stored name is still honored.
	//  - Current: LODIndex + SectionName + BufferSetSlotIndex.
	const bool bHasDirectBufferSlot =
		Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::SerializeSectionKeyBufferSlotAndStreamType;

	FName LegacyGroupName = NAME_None;
	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < RealtimeMesh::FRealtimeMeshVersion::DataRestructure)
	{
		uint8 OldLODIndex;
		Ar << OldLODIndex;
		Key.LODIndex = OldLODIndex;
		uint8 OldGroupIndex;
		Ar << OldGroupIndex;
		LegacyGroupName = FName("RM-Legacy-Group", OldGroupIndex);
		uint16 OldSectionIndex;
		Ar << OldSectionIndex;
		Key.SlotName = FName("RM-Legacy-Section", OldSectionIndex);
	}
	else if (!bHasDirectBufferSlot)
	{
		Ar << Key.LODIndex;
		Ar << LegacyGroupName;
		Ar << Key.SlotName;
	}
	else
	{
		Ar << Key.LODIndex;
		Ar << Key.SlotName;
		Ar << Key.BufferSetSlotIndex;
	}

	if (Ar.IsLoading())
	{
		const FString SlotNameString = Key.SlotName.ToString();
		Key.SlotIndex = static_cast<int32>(FCrc::StrCrc32(*SlotNameString));

		if (!bHasDirectBufferSlot)
		{
			const FString GroupNameString = LegacyGroupName.ToString();
			Key.BufferSetSlotIndex = LegacyGroupName != NAME_None
				? static_cast<int32>(FCrc::StrCrc32(*GroupNameString))
				: INDEX_NONE;
		}
	}

	return Ar;
}


	
FArchive& operator<<(FArchive& Ar, FRealtimeMeshSectionConfig& Config)
{		
	Ar << Config.MaterialSlot;
	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < RealtimeMesh::FRealtimeMeshVersion::DrawTypeMovedToSectionGroup)
	{
		ERealtimeMeshSectionDrawType DrawType;
		Ar << DrawType;
	}
	Ar << Config.bIsVisible;
	Ar << Config.bCastsShadow;
	Ar << Config.bIsMainPassRenderable;
	Ar << Config.bForceOpaque;
	return Ar;
}
	
FArchive& operator<<(FArchive& Ar, FRealtimeMeshBufferSetConfig& Config)
{
	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::DrawTypeMovedToSectionGroup)
	{
		Ar << Config.DrawType;
	}
	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::SectionGroupComputeWritable)
	{
		Ar << Config.bComputeWritable;
	}
	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::BufferSetRayTracingOptOut)
	{
		Ar << Config.bGenerateRayTracingGeometry;
	}
	else if (Ar.IsLoading())
	{
		Config.bGenerateRayTracingGeometry = true;
	}
	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::BufferSetCPUWritable)
	{
		Ar << Config.bCPUWritable;
	}
	else if (Ar.IsLoading())
	{
		Config.bCPUWritable = false;
	}
	return Ar;
}
	
FArchive& operator<<(FArchive& Ar, FRealtimeMeshLODConfig& Config)
{		
	Ar << Config.bIsVisible;
	Ar << Config.ScreenSize;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshConfig& Config)
{		
	Ar << Config.ForcedLOD;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionConfiguration& Config)
{
	Ar << Config.bUseComplexAsSimpleCollision;
	Ar << Config.bUseAsyncCook;
	Ar << Config.bShouldFastCookMeshes;

	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::CollisionUpdateFlowRestructure)
	{
		Ar << Config.bFlipNormals;
		Ar << Config.bDeformableMesh;
	}

	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::CollisionOverhaul)
	{
		Ar << Config.bMergeAllMeshes;
	}
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionShape& Shape)
{
	Ar << Shape.Name;
	Ar << Shape.Center;
	Ar << Shape.Rotation;
	Ar << Shape.bContributesToMass;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionSphere& Shape)
{
	Ar << static_cast<FRealtimeMeshCollisionShape&>(Shape);
	Ar << Shape.Radius;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionBox& Shape)
{
	Ar << static_cast<FRealtimeMeshCollisionShape&>(Shape);
	Ar << Shape.Extents;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionCapsule& Shape)
{
	Ar << static_cast<FRealtimeMeshCollisionShape&>(Shape);
	Ar << Shape.Radius;
	Ar << Shape.Length;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionTaperedCapsule& Shape)
{
	Ar << static_cast<FRealtimeMeshCollisionShape&>(Shape);
	Ar << Shape.RadiusA;
	Ar << Shape.RadiusB;
	Ar << Shape.Length;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionConvex& Shape)
{
	Ar << static_cast<FRealtimeMeshCollisionShape&>(Shape);
	RealtimeMesh::SerializationGuards::SerializeArrayChecked(Ar, Shape.Vertices, 12);
	Ar << Shape.BoundingBox;
	if (Ar.IsLoading())
	{
		// Older saves carry an uninitialized box; derive it from the vertices instead.
		Shape.OnVerticesChanged();
	}
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshSimpleGeometry& SimpleGeometry)
{
	// Smallest wire size of each shape: a 4 byte name, center and rotation as floats, a 4 byte bool,
	// then the shape's own fields (a convex adds its vertex count and bounding box).
	using RealtimeMesh::SerializationGuards::SerializeArrayChecked;
	constexpr int32 ShapeBytes = 4 + 12 + 12 + 4;
	SerializeArrayChecked(Ar, SimpleGeometry.Spheres.Shapes, ShapeBytes + 4);
	SerializeArrayChecked(Ar, SimpleGeometry.Boxes.Shapes, ShapeBytes + 12);
	SerializeArrayChecked(Ar, SimpleGeometry.Capsules.Shapes, ShapeBytes + 8);
	SerializeArrayChecked(Ar, SimpleGeometry.TaperedCapsules.Shapes, ShapeBytes + 12);
	SerializeArrayChecked(Ar, SimpleGeometry.ConvexHulls.Shapes, ShapeBytes + 4 + 25);

	if (Ar.IsLoading())
	{
		SimpleGeometry.Spheres.RebuildNameMap();
		SimpleGeometry.Boxes.RebuildNameMap();
		SimpleGeometry.Capsules.RebuildNameMap();
		SimpleGeometry.TaperedCapsules.RebuildNameMap();
		SimpleGeometry.ConvexHulls.RebuildNameMap();
	}

	return Ar;
}


// The engine only provides this with editor-only data.
#if !WITH_EDITORONLY_DATA
static FArchive& operator<<(FArchive& Ar, FTriIndices& Indices)
{
	Ar << Indices.v0 << Indices.v1 << Indices.v2;
	return Ar;
}
#endif

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionMeshCookedUVData& UVInfo)
{
	Ar << UVInfo.Triangles;
	Ar << UVInfo.Positions;
	Ar << UVInfo.TexCoords;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionMesh& MeshData)
{
	Ar << MeshData.Vertices;
	Ar << MeshData.Triangles;
	Ar << MeshData.Materials;

	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) < RealtimeMesh::FRealtimeMeshVersion::CollisionOverhaul)
	{
		check(Ar.IsLoading()); // This should only be for updating old data
		TArray<TArray<FVector2D>> UVData;
		Ar << UVData;

		MeshData.TexCoords.SetNum(UVData.Num());

		for (int32 ChannelId = 0; ChannelId < UVData.Num(); ++ChannelId)
		{
			MeshData.TexCoords[ChannelId].SetNumUninitialized(UVData[ChannelId].Num());
			for (int32 UVId = 0; UVId < UVData[ChannelId].Num(); ++UVId)
			{
				MeshData.TexCoords[ChannelId][UVId] = FVector2f(UVData[ChannelId][UVId]);
			}
		}
		
		MeshData.bFlipNormals = true;
	}
	else
	{
		Ar << MeshData.TexCoords;
		Ar << MeshData.bFlipNormals;
	}

	if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::SerializeCollisionMeshName)
	{
		Ar << MeshData.Name;
	}
	
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshComplexGeometry& ComplexGeometry)
{
	// Saves older than SerializeCollisionMeshName load with unnamed meshes.
	Ar << ComplexGeometry.Meshes.Shapes;

	if (Ar.IsLoading())
	{
		ComplexGeometry.Meshes.RebuildNameMap();
	}

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRealtimeMeshCollisionInfo& CollisionInfo)
{
	Ar << CollisionInfo.Configuration;
	Ar << CollisionInfo.SimpleGeometry;
	Ar << CollisionInfo.ComplexGeometry;
	return Ar;
}


namespace RealtimeMesh
{
	FArchive& operator<<(FArchive& Ar, FRealtimeMeshStream& Stream)
	{
		// Loading into a linked stream works like assigning to it: the stream loads on its own, then
		// rejoins its linkage, which converts its default row to the loaded layout and fits the
		// loaded rows to the linkage's row count.
		FRealtimeMeshStreamLinkage* const KeptLinkage = Ar.IsLoading() ? Stream.DetachForAssign() : nullptr;

		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) >= FRealtimeMeshVersion::StreamsNowHoldEntireKey)
		{
			Ar << Stream.StreamKey;
		}
		else
		{
			// Legacy key format is load-only; saves always use the latest version.
			checkf(Ar.IsLoading(), TEXT("Cannot save FRealtimeMeshStream at a pre-StreamsNowHoldEntireKey version"));

			FName StreamName;
			Ar << StreamName;
			Stream.StreamKey = FRealtimeMeshStreamKey(ERealtimeMeshStreamType::Unknown, StreamName);
		}

		Ar << Stream.Layout;
		Stream.CacheStrides();
			
		if (Ar.IsLoading())
		{
			if (Ar.CustomVer(FRealtimeMeshVersion::GUID) < FRealtimeMeshVersion::StreamsNowHoldEntireKey)
			{
				ERealtimeMeshStreamType StreamType =
				(Stream.Layout == GetRealtimeMeshBufferLayout<uint32>() ||
					Stream.Layout == GetRealtimeMeshBufferLayout<int32>() ||
					Stream.Layout == GetRealtimeMeshBufferLayout<uint16>())
					? ERealtimeMeshStreamType::Index
					: ERealtimeMeshStreamType::Vertex;
				Stream.StreamKey = FRealtimeMeshStreamKey(StreamType, Stream.StreamKey.GetName());
			}
		}

		Stream.CountBytes(Ar);

		FRealtimeMeshStream::SizeType SerializedNum = Ar.IsLoading() ? 0 : Stream.ArrayNum;
		Ar << SerializedNum;

		if (SerializedNum > 0)
		{
			const int64 TotalBytes = static_cast<int64>(SerializedNum) * Stream.GetStride();

			// In an untrusted load, a count the input can't hold is refused before allocating for it.
			{
				const int64 Remaining = SerializationGuards::UntrustedRemainingBytes(Ar);
				if (Remaining != INDEX_NONE && TotalBytes > Remaining)
				{
					Ar.SetError();
					Stream.Empty();
					return Ar;
				}
			}

			Stream.ArrayNum = 0;

			if (SerializedNum && Ar.IsLoading())
			{
				// Always reallocate: the allocation was sized for the stride before the layout loaded.
				Stream.Allocator.ResizeAllocation(0, SerializedNum, Stream.Stride, Stream.Alignment);
				Stream.ArrayMax = SerializedNum;
			}

			// Byte-swapping archives need each datum reversed. On save, swap, write, then swap back
			// so the live stream isn't left corrupted.

			if (Ar.IsByteSwapping() && TotalBytes > 0)
			{
				// RGB10A2 is one packed 32-bit datum, so it swaps as a whole.
				const int32 DatumSize = FRealtimeMeshBufferLayoutUtilities::GetRealtimeMeshDatumTypeSize(Stream.GetLayout().GetElementType().GetDatumType());

				auto SwapDatumsInPlace = [DatumSize, TotalBytes](uint8* Bytes)
				{
					if (DatumSize <= 1)
					{
						return; // single-byte datums (e.g. FColor channels) need no swapping
					}
					for (int64 ByteOffset = 0; ByteOffset + DatumSize <= TotalBytes; ByteOffset += DatumSize)
					{
						for (int32 Low = 0, High = DatumSize - 1; Low < High; ++Low, --High)
						{
							Swap(Bytes[ByteOffset + Low], Bytes[ByteOffset + High]);
						}
					}
				};

				uint8* DataBytes = reinterpret_cast<uint8*>(Stream.GetData());
				if (Ar.IsLoading())
				{
					Ar.Serialize(DataBytes, TotalBytes);
					SwapDatumsInPlace(DataBytes);
				}
				else
				{
					SwapDatumsInPlace(DataBytes);
					Ar.Serialize(DataBytes, TotalBytes);
					SwapDatumsInPlace(DataBytes);
				}
			}
			else
			{
				Ar.Serialize(Stream.GetData(), TotalBytes);
			}

			Stream.ArrayNum = SerializedNum;
		}
		else if (Ar.IsLoading())
		{
			Stream.Empty();
		}

		Stream.ReattachAfterAssign(KeptLinkage);
		return Ar;
	}

	FArchive& operator<<(FArchive& Ar, FRealtimeMeshStreamSet& StreamSet)
	{
		int32 NumStreams = StreamSet.Num();
		Ar << NumStreams;

		if (Ar.IsLoading())
		{
			StreamSet.Streams.Empty();
			for (int32 Index = 0; Index < NumStreams; Index++)
			{
				FRealtimeMeshStreamKey StreamKey;
				Ar << StreamKey;
				FRealtimeMeshStream Stream;
				Ar << Stream;
				if (Ar.IsError())
				{
					break;
				}
				Stream.SetStreamKey(StreamKey);
					
				StreamSet.AddStream(MoveTemp(Stream));
			}
		}
		else
		{
			StreamSet.ForEach([&Ar](FRealtimeMeshStream& Stream)
			{					
				FRealtimeMeshStreamKey StreamKey = Stream.GetStreamKey();
				Ar << StreamKey;
				Ar << Stream;
			});
		}

		return Ar;
	}
	
	FArchive& operator<<(FArchive& Ar, FRealtimeMeshElementType& ElementType)
	{
		Ar << ElementType.Type;

		uint8 TempNumDatums = ElementType.NumDatums;
		Ar << TempNumDatums;
		ElementType.NumDatums = TempNumDatums;

		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) < FRealtimeMeshVersion::ImprovingDataTypes)
		{
			bool bTempNormalized = false;
			Ar << bTempNormalized;

			bool bTempShouldConvertToFloat = false;
			Ar << bTempShouldConvertToFloat;

			if (Ar.IsLoading())
			{
				if (bTempNormalized && bTempShouldConvertToFloat && ElementType.Type == ERealtimeMeshDatumType::Int8)
				{
					ElementType.Type = ERealtimeMeshDatumType::Int8Float;
				}
			}
		}

		return Ar;
	}

	FArchive& operator<<(FArchive& Ar, FRealtimeMeshBufferLayout& Layout)
	{
		Ar << Layout.ElementType;

		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) < FRealtimeMeshVersion::RemovedNamedStreamElements)
		{
			TArray<FName, TInlineAllocator<REALTIME_MESH_MAX_STREAM_ELEMENTS>> Elements;
			Ar << Elements;
		}
		Ar << Layout.NumElements;
		return Ar;
	}

	
}