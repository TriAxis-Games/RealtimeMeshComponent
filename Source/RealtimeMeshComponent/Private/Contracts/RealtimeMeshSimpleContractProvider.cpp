// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.
//
// Provider for the RealtimeMesh Simple soft-linkage contract (RealtimeMeshSimpleContract_v1.h).
// Consumers reach it through IModularFeatures with no link dependency.

#include "Contracts/RealtimeMeshSimpleContract_v1.h"

#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "RealtimeMeshComponent.h"
#include "RealtimeMeshSimple.h"
#include "Core/RealtimeMeshDataConversion.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Core/RealtimeMeshModularFeatures.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshUpdateBuilder.h"

namespace RealtimeMesh::ContractsPrivate
{
	namespace TA = TriAxis::RealtimeMesh;

	// Contract groups take slots from the top half of the slot range, which hand-picked slots
	// don't reach, and skip any slot already in use on the mesh, so a group never replaces a
	// buffer set the contract didn't create.
	constexpr int32 FirstContractSlot = 1 << 30;

	// Maps a portable datum enum to the real one. A switch (not a cast) so a
	// future reorder on either side breaks loudly here instead of corrupting data.
	ERealtimeMeshDatumType MapDatumType(TA::EMeshDatumType_V1 Datum)
	{
		switch (Datum)
		{
		case TA::EMeshDatumType_V1::UInt8:     return ERealtimeMeshDatumType::UInt8;
		case TA::EMeshDatumType_V1::Int8:      return ERealtimeMeshDatumType::Int8;
		case TA::EMeshDatumType_V1::UInt16:    return ERealtimeMeshDatumType::UInt16;
		case TA::EMeshDatumType_V1::Int16:     return ERealtimeMeshDatumType::Int16;
		case TA::EMeshDatumType_V1::UInt32:    return ERealtimeMeshDatumType::UInt32;
		case TA::EMeshDatumType_V1::Int32:     return ERealtimeMeshDatumType::Int32;
		case TA::EMeshDatumType_V1::Half:      return ERealtimeMeshDatumType::Half;
		case TA::EMeshDatumType_V1::Float:     return ERealtimeMeshDatumType::Float;
		case TA::EMeshDatumType_V1::Double:    return ERealtimeMeshDatumType::Double;
		case TA::EMeshDatumType_V1::Int8Float: return ERealtimeMeshDatumType::Int8Float;
		case TA::EMeshDatumType_V1::RGB10A2:   return ERealtimeMeshDatumType::RGB10A2;
		default:                               return ERealtimeMeshDatumType::Unknown;
		}
	}

	// Null for a semantic from a newer contract copy.
	const FRealtimeMeshStreamKey* MapSemantic(TA::EMeshStream_V1 Semantic)
	{
		switch (Semantic)
		{
		case TA::EMeshStream_V1::Position:   return &FRealtimeMeshStreams::Position;
		case TA::EMeshStream_V1::Tangents:   return &FRealtimeMeshStreams::Tangents;
		case TA::EMeshStream_V1::TexCoords:  return &FRealtimeMeshStreams::TexCoords;
		case TA::EMeshStream_V1::Color:      return &FRealtimeMeshStreams::Color;
		case TA::EMeshStream_V1::Triangles:  return &FRealtimeMeshStreams::Triangles;
		case TA::EMeshStream_V1::PolyGroups: return &FRealtimeMeshStreams::PolyGroups;
		default:                             return nullptr;
		}
	}

	// Reads one datum of a tightly packed 16- or 32-bit index blob.
	uint32 ReadIndexDatum(const void* Data, bool b16Bit, int32 DatumIndex)
	{
		return b16Bit
			? static_cast<uint32>(static_cast<const uint16*>(Data)[DatumIndex])
			: static_cast<const uint32*>(Data)[DatumIndex];
	}

	// One declared stream, mapped and format-checked but not yet range-validated.
	struct FMappedStream
	{
		TA::FMeshStreamDesc_V1 Desc;
		const void* Data = nullptr;
		// The caller's declared format, which the data blob is in.
		FRealtimeMeshBufferLayout Layout = FRealtimeMeshBufferLayout::Invalid;
		// The format the stream is stored in: the caller's format when it is native for
		// the semantic, otherwise the semantic's canonical format.
		FRealtimeMeshBufferLayout TargetLayout = FRealtimeMeshBufferLayout::Invalid;
	};

	// Validity and storage follow FRealtimeMeshStreamSchema: native formats are copied
	// as-is, convertible formats are converted to the stream's canonical GPU format.
	bool BuildStreamSet(const TA::IMeshStreamSource_V1& Source, FRealtimeMeshStreamSet& OutStreamSet)
	{
		TMap<TA::EMeshStream_V1, FMappedStream> Streams;

		const int32 NumStreams = Source.GetNumStreams();
		for (int32 Index = 0; Index < NumStreams; Index++)
		{
			FMappedStream Mapped;
			if (!Source.GetStreamDesc(Index, Mapped.Desc) || Mapped.Desc.StructVersion < 1)
			{
				return false;
			}
			const TA::FMeshStreamDesc_V1& Desc = Mapped.Desc;

			const FRealtimeMeshElementType ElementType(MapDatumType(Desc.DatumType), Desc.NumDatums);
			if (!ElementType.IsValid() || Desc.NumDatums < 1 || Desc.NumDatums > 4
				|| Desc.NumElements < 1 || Desc.NumElements > REALTIME_MESH_MAX_STREAM_ELEMENTS
				|| Desc.NumRows <= 0)
			{
				return false;
			}
			Mapped.Layout = FRealtimeMeshBufferLayout(ElementType, Desc.NumElements);

			Mapped.Data = Source.GetStreamData(Index);
			if (Mapped.Data == nullptr)
			{
				return false;
			}

			// An unknown semantic from a newer contract copy is rejected rather than
			// silently dropping data the consumer expected to matter.
			const FRealtimeMeshStreamKey* StreamKey = MapSemantic(Desc.Semantic);
			if (!StreamKey || Streams.Contains(Desc.Semantic))
			{
				return false;
			}
			const FRealtimeMeshStreamSchema& Schema = FRealtimeMeshStreamSchema::FindChecked(*StreamKey);

			if (Schema.Domain == ERealtimeMeshStreamRowDomain::TriangleIndices)
			{
				// v1 defines a Triangles row as one triangle: three index datums however the
				// caller factors them. Stored as scalar x3 (TIndex3), the shape the poly-group
				// and render paths dispatch on.
				if (Desc.NumDatums * Desc.NumElements != 3)
				{
					return false;
				}
				Mapped.Layout = FRealtimeMeshBufferLayout(FRealtimeMeshElementType(ElementType.GetDatumType(), 1), 3);
			}

			if (!Schema.AcceptsLayout(Mapped.Layout))
			{
				return false;
			}
			Mapped.TargetLayout = Schema.GetStorageLayout(Mapped.Layout);
			Streams.Add(Desc.Semantic, Mapped);
		}

		const FMappedStream* Position = Streams.Find(TA::EMeshStream_V1::Position);
		const FMappedStream* Triangles = Streams.Find(TA::EMeshStream_V1::Triangles);
		if (!Position || !Triangles)
		{
			return false;
		}
		const int32 NumVertices = Position->Desc.NumRows;
		const int32 NumTriangles = Triangles->Desc.NumRows;

		// Cross-stream shape checks: per-vertex streams match Position, per-triangle
		// streams match Triangles.
		for (const TPair<TA::EMeshStream_V1, FMappedStream>& Pair : Streams)
		{
			const bool bPerTriangle = FRealtimeMeshStreamSchema::FindChecked(*MapSemantic(Pair.Key)).Domain != ERealtimeMeshStreamRowDomain::Vertex;
			if (Pair.Value.Desc.NumRows != (bPerTriangle ? NumTriangles : NumVertices))
			{
				return false;
			}
		}

		// Index range check (16- or 32-bit datums).
		{
			const bool b16Bit = Triangles->Layout.GetElementType().GetDatumType() == ERealtimeMeshDatumType::UInt16
				|| Triangles->Layout.GetElementType().GetDatumType() == ERealtimeMeshDatumType::Int16;
			for (int32 DatumIndex = 0; DatumIndex < NumTriangles * 3; DatumIndex++)
			{
				if (ReadIndexDatum(Triangles->Data, b16Bit, DatumIndex) >= static_cast<uint32>(NumVertices))
				{
					return false;
				}
			}
		}

		// RMC streams are tightly packed like the consumer's rows, so each copies with one memcpy.
		for (const TPair<TA::EMeshStream_V1, FMappedStream>& Pair : Streams)
		{
			const FMappedStream& Mapped = Pair.Value;

			FRealtimeMeshStream Stream(*MapSemantic(Pair.Key), Mapped.Layout);
			const int32 Stride = Stream.GetStride();
			Stream.SetNumUninitialized(Mapped.Desc.NumRows);
			FMemory::Memcpy(Stream.GetData(), Mapped.Data, static_cast<SIZE_T>(Stride) * Mapped.Desc.NumRows);
			if (!Stream.ConvertTo(Mapped.TargetLayout))
			{
				return false;
			}
			OutStreamSet.AddStream(MoveTemp(Stream));
		}
		return true;
	}

	TSet<FRealtimeMeshBufferSetKey> GetBufferSetKeys(URealtimeMeshSimple& Simple, const FRealtimeMeshLODKey& LODKey)
	{
		TSet<FRealtimeMeshBufferSetKey> Keys;
		FRealtimeMeshAccessor Accessor;
		Accessor.AddLODTask<FRealtimeMeshLOD>(LODKey,
			[&Keys](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshLOD& LOD)
			{
				Keys = LOD.GetBufferSetKeys(LockContext);
			});
		Accessor.Execute(Simple.GetMeshData());
		return Keys;
	}

	// An unknown id is a normal outcome here, so a missing buffer set isn't logged (a missing LOD is).
	bool BufferSetExists(URealtimeMeshSimple& Simple, const FRealtimeMeshBufferSetKey& Key)
	{
		bool bExists = false;
		FRealtimeMeshAccessor Accessor;
		Accessor.AddLODTask<FRealtimeMeshLOD>(Key.LOD(),
			[&bExists, &Key](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshLOD& LOD)
			{
				bExists = LOD.GetBufferSet(LockContext, Key).IsValid();
			});
		Accessor.Execute(Simple.GetMeshData());
		return bExists;
	}

	FRealtimeMeshBufferSetKey AllocateGroupKey(URealtimeMeshSimple& Simple, int32 GroupId)
	{
		const FRealtimeMeshLODKey LODKey(0);
		const TSet<FRealtimeMeshBufferSetKey> Used = GetBufferSetKeys(Simple, LODKey);
		const FName Name(*FString::Printf(TEXT("TriAxisSimpleContract_%d"), GroupId));
		int32 Slot = FirstContractSlot + GroupId % (MAX_int32 - FirstContractSlot);
		while (Used.Contains(FRealtimeMeshBufferSetKey::Create(LODKey, Slot)))
		{
			Slot = Slot == MAX_int32 ? FirstContractSlot : Slot + 1;
		}
		return FRealtimeMeshBufferSetKey::Create(LODKey, Slot, Name);
	}

	// Validates the borrowed component pointer and resolves the Simple mesh on it.
	URealtimeMeshSimple* ResolveSimpleMesh(UMeshComponent* Mesh)
	{
		URealtimeMeshComponent* Component = Cast<URealtimeMeshComponent>(Mesh);
		if (!IsValid(Component))
		{
			return nullptr;
		}
		return Cast<URealtimeMeshSimple>(Component->GetRealtimeMesh());
	}

	class FRealtimeMeshSimpleContractProvider final : public TA::IRealtimeMeshSimple_V1
	{
	public:
		virtual int32 GetRevision() const override
		{
			return TA::SimpleContractRevision_V1;
		}

		virtual UMeshComponent* CreateSimpleMeshComponent(AActor* Owner, const TCHAR* DebugName) override
		{
			check(IsInGameThread());
			if (!IsValid(Owner))
			{
				return nullptr;
			}

			const FName ComponentName = MakeUniqueObjectName(Owner, URealtimeMeshComponent::StaticClass(),
				DebugName ? FName(DebugName) : FName(TEXT("TriAxisRealtimeMesh")));
			URealtimeMeshComponent* Component = NewObject<URealtimeMeshComponent>(Owner, ComponentName);
			if (!Component)
			{
				return nullptr;
			}

			if (USceneComponent* Root = Owner->GetRootComponent())
			{
				Component->SetupAttachment(Root);
			}
			Component->RegisterComponent();

			if (!URealtimeMeshSimple::InitializeRealtimeMeshSimple(Component))
			{
				Component->DestroyComponent();
				return nullptr;
			}
			return Component;
		}

		virtual int32 CreateSectionGroup(UMeshComponent* Mesh, const TA::FMeshSectionGroupConfig_V1& Config,
			const TA::IMeshStreamSource_V1& Streams) override
		{
			check(IsInGameThread());
			URealtimeMeshSimple* Simple = ResolveSimpleMesh(Mesh);
			if (!Simple || Config.StructVersion < 1)
			{
				return -1;
			}

			FRealtimeMeshStreamSet StreamSet;
			if (!BuildStreamSet(Streams, StreamSet))
			{
				return -1;
			}

			// Drop groups whose mesh is gone.
			for (auto It = Groups.CreateIterator(); It; ++It)
			{
				if (!It->Value.Mesh.IsValid())
				{
					It.RemoveCurrent();
				}
			}

			const int32 GroupId = ++NextGroupId;
			const FRealtimeMeshBufferSetKey Key = AllocateGroupKey(*Simple, GroupId);
			Groups.Add(GroupId, FGroup{ Simple, Key });

			const ERealtimeMeshSectionDrawType DrawType = Config.DrawType == TA::EMeshDrawType_V1::Dynamic
				? ERealtimeMeshSectionDrawType::Dynamic
				: ERealtimeMeshSectionDrawType::Static;
			Simple->CreateBufferSet(Key, MoveTemp(StreamSet),
				FRealtimeMeshBufferSetConfig(DrawType), Config.bAutoSectionsFromPolyGroups != 0);
			return GroupId;
		}

		virtual bool UpdateSectionGroup(UMeshComponent* Mesh, int32 GroupId, const TA::IMeshStreamSource_V1& Streams) override
		{
			check(IsInGameThread());
			URealtimeMeshSimple* Simple = ResolveSimpleMesh(Mesh);
			const FRealtimeMeshBufferSetKey* Key = Simple ? FindOwnGroup(*Simple, GroupId) : nullptr;
			if (!Key)
			{
				return false;
			}

			FRealtimeMeshStreamSet StreamSet;
			if (!BuildStreamSet(Streams, StreamSet))
			{
				return false;
			}
			Simple->UpdateBufferSet(*Key, MoveTemp(StreamSet));
			return true;
		}

		virtual bool RemoveSectionGroup(UMeshComponent* Mesh, int32 GroupId) override
		{
			check(IsInGameThread());
			URealtimeMeshSimple* Simple = ResolveSimpleMesh(Mesh);
			const FRealtimeMeshBufferSetKey* Key = Simple ? FindOwnGroup(*Simple, GroupId) : nullptr;
			if (!Key)
			{
				return false;
			}
			Simple->RemoveBufferSet(*Key);
			Groups.Remove(GroupId);
			return true;
		}

		virtual bool SetMaterialSlot(UMeshComponent* Mesh, int32 SlotIndex, const TCHAR* SlotName,
			UMaterialInterface* Material) override
		{
			check(IsInGameThread());
			URealtimeMeshSimple* Simple = ResolveSimpleMesh(Mesh);
			if (!Simple || SlotIndex < 0)
			{
				return false;
			}
			const FName ResolvedName = SlotName
				? FName(SlotName)
				: FName(*FString::Printf(TEXT("Slot_%d"), SlotIndex));
			Simple->SetupMaterialSlot(SlotIndex, ResolvedName, Material);
			return true;
		}

	private:
		// The key of a group this provider created on Simple and that still exists, or null.
		const FRealtimeMeshBufferSetKey* FindOwnGroup(URealtimeMeshSimple& Simple, int32 GroupId)
		{
			const FGroup* Group = Groups.Find(GroupId);
			if (!Group || Group->Mesh.Get() != &Simple || !BufferSetExists(Simple, Group->Key))
			{
				return nullptr;
			}
			return &Group->Key;
		}

		struct FGroup
		{
			TWeakObjectPtr<URealtimeMeshSimple> Mesh;
			FRealtimeMeshBufferSetKey Key;
		};

		// Game thread only, like every contract call.
		TMap<int32, FGroup> Groups;
		int32 NextGroupId = 0;   // ids start at 1; 0/negatives never valid
	};

	// Registers at module load, unregisters at unload.
	TRealtimeMeshModularFeatureRegistration<FRealtimeMeshSimpleContractProvider> GSimpleContractProviderRegistration;
}
