// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshProcedural.h"

#include "RealtimeMeshComponent.h"
#include "RealtimeMeshCore.h"
#include "Core/RealtimeMeshBuilder.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "Core/RealtimeMeshFuture.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "Core/RealtimeMeshCollision.h"

using namespace RealtimeMesh;

namespace
{
	// 4 UV channels, matching PMC's LinearColor variants.
	using FProceduralBuilder = TRealtimeMeshBuilderLocal<uint32, FPackedNormal, FVector2DHalf, 4, uint16>;

	static const FName GProceduralGroupSlotName(TEXT("PMC"));

	// Keeps only the first NumChannels channels of the TexCoords stream.
	void TrimTexCoordChannels(FRealtimeMeshStreamSet& Streams, int32 NumChannels)
	{
		const FRealtimeMeshStream* Stream = Streams.Find(FRealtimeMeshStreams::TexCoords);
		if (!Stream || NumChannels <= 0 || Stream->GetLayout().GetNumElements() <= NumChannels)
		{
			return;
		}

		FRealtimeMeshStream Trimmed(FRealtimeMeshStreams::TexCoords, FRealtimeMeshBufferLayout(Stream->GetLayout().GetElementType(), NumChannels));
		Trimmed.SetNumUninitialized(Stream->Num());
		for (int32 Row = 0; Row < Stream->Num(); ++Row)
		{
			FMemory::Memcpy(Trimmed.GetDataRawAtVertex(Row), Stream->GetDataRawAtVertex(Row), Trimmed.GetStride());
		}
		Streams.AddStream(MoveTemp(Trimmed));
	}

	// Writes whichever input arrays are non-empty into OutStreams. The update path passes empty Triangles.
	//
	// bEnsureTangents / bEnsureColors create those streams even without data (create wants a complete
	// layout); update passes false so unsupplied attributes keep their existing streams. Normals and
	// tangents share one packed stream, so supplying either rewrites the whole basis (the missing half
	// falls back to its default).
	void PopulateProceduralStreams(
		FRealtimeMeshStreamSet& OutStreams,
		const TArray<FVector>& Vertices,
		TArrayView<const int32> Triangles,
		const TArray<FVector>& Normals,
		const TArray<FRealtimeMeshProceduralTangent>& Tangents,
		const TArray<FColor>& Colors,
		const TArray<FVector2D>& UV0,
		const TArray<FVector2D>& UV1,
		const TArray<FVector2D>& UV2,
		const TArray<FVector2D>& UV3,
		bool bEnsureTangents = true,
		bool bEnsureColors = true)
	{
		int32 NumActiveUVChannels = 0;
		if (UV3.Num() > 0) { NumActiveUVChannels = 4; }
		else if (UV2.Num() > 0) { NumActiveUVChannels = 3; }
		else if (UV1.Num() > 0) { NumActiveUVChannels = 2; }
		else if (UV0.Num() > 0) { NumActiveUVChannels = 1; }

		{
			FProceduralBuilder Builder(OutStreams);

			if (bEnsureTangents || Normals.Num() > 0 || Tangents.Num() > 0)
			{
				Builder.EnableTangents();
			}
			if (bEnsureColors || Colors.Num() > 0)
			{
				Builder.EnableColors();
			}

			// The fixed layout enables all 4 UV channels at once; the unsupplied ones are trimmed below.
			if (NumActiveUVChannels > 0)
			{
				Builder.EnableTexCoords();
			}

			const int32 NumVerts = Vertices.Num();
			Builder.ReserveNumVertices(NumVerts);

			for (int32 i = 0; i < NumVerts; ++i)
			{
				const int32 Row = Builder.AddVertex(FVector3f(Vertices[i])).GetIndex();

				if (i < Normals.Num())
				{
					if (i < Tangents.Num())
					{
						Builder.SetNormalAndTangent(Row, FVector3f(Normals[i]), FVector3f(Tangents[i].TangentX), Tangents[i].bFlipTangentY);
					}
					else
					{
						Builder.SetNormal(Row, FVector3f(Normals[i]));
					}
				}
				else if (i < Tangents.Num())
				{
					Builder.SetTangent(Row, FVector3f(Tangents[i].TangentX));
				}

				if (i < Colors.Num())
				{
					Builder.SetColor(Row, Colors[i]);
				}

				if (NumActiveUVChannels >= 1 && i < UV0.Num()) { Builder.SetTexCoord(Row, 0, FVector2f(UV0[i])); }
				if (NumActiveUVChannels >= 2 && i < UV1.Num()) { Builder.SetTexCoord(Row, 1, FVector2f(UV1[i])); }
				if (NumActiveUVChannels >= 3 && i < UV2.Num()) { Builder.SetTexCoord(Row, 2, FVector2f(UV2[i])); }
				if (NumActiveUVChannels >= 4 && i < UV3.Num()) { Builder.SetTexCoord(Row, 3, FVector2f(UV3[i])); }
			}

			const int32 NumTriIndices = Triangles.Num();
			const int32 NumTris = NumTriIndices / 3;
			Builder.ReserveNumTriangles(NumTris);
			for (int32 Tri = 0; Tri < NumTris; ++Tri)
			{
				const int32 Base = Tri * 3;
				Builder.AddTriangle(
					static_cast<uint32>(Triangles[Base]),
					static_cast<uint32>(Triangles[Base + 1]),
					static_cast<uint32>(Triangles[Base + 2]));
			}
		}

		// Store only the UV channels up to the last one supplied.
		TrimTexCoordChannels(OutStreams, NumActiveUVChannels);
	}

	TArray<FColor> ConvertLinearColors(const TArray<FLinearColor>& In, bool bSRGB)
	{
		TArray<FColor> Out;
		Out.SetNumUninitialized(In.Num());
		for (int32 i = 0; i < In.Num(); ++i)
		{
			Out[i] = In[i].ToFColor(bSRGB);
		}
		return Out;
	}

	// Shared by CreateMeshSection and CreateMeshSection_LinearColor; callers prepare colors and UVs.
	void BuildAndCommitProceduralCreate(
		const TSharedRef<FRealtimeMeshProcedural>& MeshData,
		const FRealtimeMeshBufferSetKey& GroupKey,
		const FRealtimeMeshSectionKey& SectionKey,
		const TArray<FVector>& Vertices,
		const TArray<int32>& Triangles,
		const TArray<FVector>& Normals,
		const TArray<FColor>& VertexColors,
		const TArray<FVector2D>& UV0,
		const TArray<FVector2D>& UV1,
		const TArray<FVector2D>& UV2,
		const TArray<FVector2D>& UV3,
		const TArray<FRealtimeMeshProceduralTangent>& Tangents,
		bool bCreateCollision,
		int32 MaterialSlot)
	{
		FRealtimeMeshStreamSet StreamSet;
		PopulateProceduralStreams(StreamSet, Vertices, Triangles, Normals, Tangents, VertexColors, UV0, UV1, UV2, UV3);

		FRealtimeMeshUpdateBuilder UpdateBuilder;

		UpdateBuilder.AddLODTask<FRealtimeMeshLODManaged>(GroupKey, [GroupKey](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODManaged& LOD)
		{
			// Dynamic keeps per-frame UpdateMeshSection off the reallocating, proxy-recreating path.
			LOD.CreateOrUpdateBufferSet(UpdateContext, GroupKey, FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Dynamic));
		});

		UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetManaged>(GroupKey,
			[Streams = MoveTemp(StreamSet), SectionKey, MaterialSlot](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetManaged& BufferSet) mutable
		{
			BufferSet.SetAllStreams(UpdateContext, MoveTemp(Streams));
			BufferSet.CreateOrUpdateSection(UpdateContext, SectionKey, FRealtimeMeshSectionConfig(MaterialSlot), BufferSet.GetValidStreamRange(UpdateContext));
		});

		UpdateBuilder.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
			[bCreateCollision](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSectionManaged& Section)
		{
			Section.SetShouldCreateCollision(UpdateContext, bCreateCollision);
		});

		UpdateBuilder.Commit(MeshData);
	}

	// Shared by UpdateMeshSection and UpdateMeshSection_LinearColor.
	void BuildAndCommitProceduralUpdate(
		const TSharedRef<FRealtimeMeshProcedural>& MeshData,
		const FRealtimeMeshBufferSetKey& GroupKey,
		const TArray<FVector>& Vertices,
		const TArray<FVector>& Normals,
		const TArray<FColor>& VertexColors,
		const TArray<FVector2D>& UV0,
		const TArray<FVector2D>& UV1,
		const TArray<FVector2D>& UV2,
		const TArray<FVector2D>& UV3,
		const TArray<FRealtimeMeshProceduralTangent>& Tangents)
	{
		const int32 NewVertexCount = Vertices.Num();

		FRealtimeMeshStreamSet StreamSet;
		const TArray<int32> EmptyTris;
		PopulateProceduralStreams(StreamSet, Vertices, EmptyTris, Normals, Tangents, VertexColors, UV0, UV1, UV2, UV3,
			/*bEnsureTangents*/ false, /*bEnsureColors*/ false);

		// Drop the empty Triangles stream the builder may have created so we don't stomp the topology.
		StreamSet.Remove(FRealtimeMeshStreams::Triangles);

		FRealtimeMeshUpdateBuilder UpdateBuilder;
		UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetManaged>(GroupKey,
			[Streams = MoveTemp(StreamSet), NewVertexCount](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetManaged& BufferSet) mutable
		{
			// Triangles are retained, so a different vertex count would leave indices dangling.
			// Like PMC, silently no-op unless the vertex count is unchanged.
			const FRealtimeMeshStream* ExistingPosition = BufferSet.GetStream(UpdateContext, FRealtimeMeshStreams::Position);
			if (!ExistingPosition || ExistingPosition->Num() != NewVertexCount)
			{
				return;
			}

			// Supplied UV channels replace the existing ones; channels past them keep their values.
			FRealtimeMeshStream* NewTexCoords = Streams.Find(FRealtimeMeshStreams::TexCoords);
			const FRealtimeMeshStream* OldTexCoords = BufferSet.GetStream(UpdateContext, FRealtimeMeshStreams::TexCoords);
			if (NewTexCoords && OldTexCoords && OldTexCoords->Num() == NewTexCoords->Num()
				&& OldTexCoords->GetLayout().GetElementType() == NewTexCoords->GetLayout().GetElementType()
				&& OldTexCoords->GetLayout().GetNumElements() > NewTexCoords->GetLayout().GetNumElements())
			{
				FRealtimeMeshStream Merged(*OldTexCoords);
				const int32 SuppliedBytes = NewTexCoords->GetStride();
				for (int32 Row = 0; Row < Merged.Num(); ++Row)
				{
					FMemory::Memcpy(Merged.GetDataRawAtVertex(Row), NewTexCoords->GetDataRawAtVertex(Row), SuppliedBytes);
				}
				*NewTexCoords = MoveTemp(Merged);
			}

			// Existing streams with an unchanged count and layout take the in-place fast path (no GPU
			// realloc, no publish); anything else falls back to the reallocating update.
			Streams.ForEach([&](FRealtimeMeshStream& Stream)
			{
				const FRealtimeMeshStream* Existing = BufferSet.GetStream(UpdateContext, Stream.GetStreamKey());
				if (Existing && Existing->Num() == Stream.Num() && Existing->GetLayout() == Stream.GetLayout())
				{
					BufferSet.FastUpdateStream(UpdateContext, MoveTemp(Stream), FInt32Range::Empty());
				}
				else
				{
					BufferSet.CreateOrUpdateStream(UpdateContext, MoveTemp(Stream));
				}
			});
		});

		UpdateBuilder.Commit(MeshData);
	}
}


URealtimeMeshProcedural::URealtimeMeshProcedural(const FObjectInitializer& ObjectInitializer)
	: URealtimeMeshManaged(ObjectInitializer)
{
	if (!IsTemplate())
	{
		const auto SR = MakeShared<RealtimeMesh::FRealtimeMeshContext>();
		Initialize(SR, MakeShared<RealtimeMesh::FRealtimeMeshProcedural>(SR));

		FRealtimeMeshUpdateContext UpdateContext(GetMesh());
		MeshRef->InitializeLODs(UpdateContext, RealtimeMesh::TFixedLODArray<FRealtimeMeshLODConfig>{FRealtimeMeshLODConfig()});
	}
}

URealtimeMeshProcedural* URealtimeMeshProcedural::InitializeRealtimeMeshProcedural(URealtimeMeshComponent* Owner)
{
	if (IsValid(Owner))
	{
		return Owner->InitializeRealtimeMesh<URealtimeMeshProcedural>();
	}
	return nullptr;
}


FRealtimeMeshBufferSetKey URealtimeMeshProcedural::AllocateOrGetGroupKey(int32 SectionIndex)
{
	if (const FRealtimeMeshBufferSetKey* Existing = BufferSetByIndex.Find(SectionIndex))
	{
		return *Existing;
	}

	const FRealtimeMeshBufferSetKey NewKey = FRealtimeMeshBufferSetKey::Create(FRealtimeMeshLODKey(0), SectionIndex, GProceduralGroupSlotName);
	BufferSetByIndex.Add(SectionIndex, NewKey);
	if (SectionIndex + 1 > MaxAllocatedIndex)
	{
		MaxAllocatedIndex = SectionIndex + 1;
	}
	return NewKey;
}

bool URealtimeMeshProcedural::TryGetGroupKey(int32 SectionIndex, FRealtimeMeshBufferSetKey& OutKey) const
{
	if (const FRealtimeMeshBufferSetKey* Existing = BufferSetByIndex.Find(SectionIndex))
	{
		OutKey = *Existing;
		return true;
	}
	return false;
}

void URealtimeMeshProcedural::EnsureMaterialSlotForSection(int32 SectionIndex)
{
	// As in PMC, section N draws with material N. Existing slots (and their materials) are kept.
	if (GetNumMaterials() <= SectionIndex)
	{
		SetNumMaterialSlots(SectionIndex + 1);
	}
}

FRealtimeMeshSectionKey URealtimeMeshProcedural::MakeSectionKey(const FRealtimeMeshBufferSetKey& GroupKey) const
{
	// Section-key equality is (LOD, SlotIndex) only, so every section needs a distinct SlotIndex or
	// sections in different groups collide (and clearing one corrupts another). Using the group's
	// index guarantees that; this overload also records BufferSetSlotIndex so IsPartOf still passes.
	return FRealtimeMeshSectionKey::Create(GroupKey, GroupKey.Index());
}


void URealtimeMeshProcedural::CreateMeshSection(int32 SectionIndex,
	const TArray<FVector>& Vertices,
	const TArray<int32>& Triangles,
	const TArray<FVector>& Normals,
	const TArray<FVector2D>& UV0,
	const TArray<FColor>& VertexColors,
	const TArray<FRealtimeMeshProceduralTangent>& Tangents,
	bool bCreateCollision)
{
	if (SectionIndex < 0 || Vertices.Num() == 0 || Triangles.Num() % 3 != 0)
	{
		return;
	}

	const FRealtimeMeshBufferSetKey GroupKey = AllocateOrGetGroupKey(SectionIndex);
	const FRealtimeMeshSectionKey SectionKey = MakeSectionKey(GroupKey);

	EnsureMaterialSlotForSection(SectionIndex);

	const TArray<FVector2D> Empty2D;
	BuildAndCommitProceduralCreate(GetProceduralMeshData(), GroupKey, SectionKey,
		Vertices, Triangles, Normals, VertexColors, UV0, Empty2D, Empty2D, Empty2D, Tangents, bCreateCollision, SectionIndex);
}


void URealtimeMeshProcedural::CreateMeshSection_LinearColor(int32 SectionIndex,
	const TArray<FVector>& Vertices,
	const TArray<int32>& Triangles,
	const TArray<FVector>& Normals,
	const TArray<FVector2D>& UV0,
	const TArray<FVector2D>& UV1,
	const TArray<FVector2D>& UV2,
	const TArray<FVector2D>& UV3,
	const TArray<FLinearColor>& VertexColors,
	const TArray<FRealtimeMeshProceduralTangent>& Tangents,
	bool bCreateCollision,
	bool bSRGBConversion)
{
	if (SectionIndex < 0 || Vertices.Num() == 0 || Triangles.Num() % 3 != 0)
	{
		return;
	}

	const FRealtimeMeshBufferSetKey GroupKey = AllocateOrGetGroupKey(SectionIndex);
	const FRealtimeMeshSectionKey SectionKey = MakeSectionKey(GroupKey);

	EnsureMaterialSlotForSection(SectionIndex);

	const TArray<FColor> Colors = ConvertLinearColors(VertexColors, bSRGBConversion);
	BuildAndCommitProceduralCreate(GetProceduralMeshData(), GroupKey, SectionKey,
		Vertices, Triangles, Normals, Colors, UV0, UV1, UV2, UV3, Tangents, bCreateCollision, SectionIndex);
}


void URealtimeMeshProcedural::UpdateMeshSection(int32 SectionIndex,
	const TArray<FVector>& Vertices,
	const TArray<FVector>& Normals,
	const TArray<FVector2D>& UV0,
	const TArray<FColor>& VertexColors,
	const TArray<FRealtimeMeshProceduralTangent>& Tangents)
{
	FRealtimeMeshBufferSetKey GroupKey;
	if (!TryGetGroupKey(SectionIndex, GroupKey))
	{
		return;
	}

	const TArray<FVector2D> Empty2D;
	BuildAndCommitProceduralUpdate(GetProceduralMeshData(), GroupKey,
		Vertices, Normals, VertexColors, UV0, Empty2D, Empty2D, Empty2D, Tangents);
}


void URealtimeMeshProcedural::UpdateMeshSection_LinearColor(int32 SectionIndex,
	const TArray<FVector>& Vertices,
	const TArray<FVector>& Normals,
	const TArray<FVector2D>& UV0,
	const TArray<FVector2D>& UV1,
	const TArray<FVector2D>& UV2,
	const TArray<FVector2D>& UV3,
	const TArray<FLinearColor>& VertexColors,
	const TArray<FRealtimeMeshProceduralTangent>& Tangents,
	bool bSRGBConversion)
{
	FRealtimeMeshBufferSetKey GroupKey;
	if (!TryGetGroupKey(SectionIndex, GroupKey))
	{
		return;
	}

	const TArray<FColor> Colors = ConvertLinearColors(VertexColors, bSRGBConversion);
	BuildAndCommitProceduralUpdate(GetProceduralMeshData(), GroupKey,
		Vertices, Normals, Colors, UV0, UV1, UV2, UV3, Tangents);
}


void URealtimeMeshProcedural::ClearMeshSection(int32 SectionIndex)
{
	FRealtimeMeshBufferSetKey GroupKey;
	if (!TryGetGroupKey(SectionIndex, GroupKey))
	{
		return;
	}

	FRealtimeMeshUpdateBuilder UpdateBuilder;
	UpdateBuilder.AddLODTask<FRealtimeMeshLODManaged>(GroupKey,
		[GroupKey](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODManaged& LOD)
	{
		LOD.RemoveBufferSet(UpdateContext, GroupKey);
	});

	UpdateBuilder.Commit(GetProceduralMeshData());

	BufferSetByIndex.Remove(SectionIndex);
	// MaxAllocatedIndex intentionally not decremented (PMC hole semantics).
}


void URealtimeMeshProcedural::ClearAllMeshSections()
{
	TArray<int32> Indices;
	BufferSetByIndex.GetKeys(Indices);

	// One commit (one publish) for all removals, rather than one per section.
	FRealtimeMeshUpdateBuilder UpdateBuilder;
	for (int32 Index : Indices)
	{
		FRealtimeMeshBufferSetKey GroupKey;
		if (!TryGetGroupKey(Index, GroupKey))
		{
			continue;
		}

		UpdateBuilder.AddLODTask<FRealtimeMeshLODManaged>(GroupKey,
			[GroupKey](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODManaged& LOD)
		{
			LOD.RemoveBufferSet(UpdateContext, GroupKey);
		});

		BufferSetByIndex.Remove(Index);
	}

	UpdateBuilder.Commit(GetProceduralMeshData());

	MaxAllocatedIndex = 0;
}


void URealtimeMeshProcedural::SetMeshSectionVisible(int32 SectionIndex, bool bNewVisibility)
{
	FRealtimeMeshBufferSetKey GroupKey;
	if (!TryGetGroupKey(SectionIndex, GroupKey))
	{
		return;
	}
	SetSectionVisibility(MakeSectionKey(GroupKey), bNewVisibility);
}


bool URealtimeMeshProcedural::IsMeshSectionVisible(int32 SectionIndex) const
{
	FRealtimeMeshBufferSetKey GroupKey;
	if (!TryGetGroupKey(SectionIndex, GroupKey))
	{
		return false;
	}
	return IsSectionVisible(MakeSectionKey(GroupKey));
}


int32 URealtimeMeshProcedural::GetNumSections() const
{
	return MaxAllocatedIndex;
}


bool URealtimeMeshProcedural::GetMeshSection(int32 SectionIndex,
	TArray<FVector>& Vertices,
	TArray<int32>& Triangles,
	TArray<FVector>& Normals,
	TArray<FVector2D>& UV0,
	TArray<FVector2D>& UV1,
	TArray<FVector2D>& UV2,
	TArray<FVector2D>& UV3,
	TArray<FColor>& VertexColors,
	TArray<FRealtimeMeshProceduralTangent>& Tangents) const
{
	Vertices.Reset();
	Triangles.Reset();
	Normals.Reset();
	UV0.Reset();
	UV1.Reset();
	UV2.Reset();
	UV3.Reset();
	VertexColors.Reset();
	Tangents.Reset();

	FRealtimeMeshBufferSetKey GroupKey;
	if (!TryGetGroupKey(SectionIndex, GroupKey))
	{
		return false;
	}

	bool bFound = false;

	FRealtimeMeshAccessor Accessor;
	Accessor.AddBufferSetTask<FRealtimeMeshBufferSetManaged>(GroupKey,
		[&](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetManaged& BufferSet)
	{
		if (!BufferSet.HasStreams(LockContext))
		{
			return;
		}

		// Local copy: the reader builder needs a mutable set, and decodes packed tangents/half UVs for us.
		FRealtimeMeshStreamSet LocalStreams;
		for (const FRealtimeMeshStreamKey& Key : BufferSet.GetStreamKeys(LockContext))
		{
			if (const FRealtimeMeshStream* Stream = BufferSet.GetStream(LockContext, Key))
			{
				LocalStreams.AddStream(*Stream);
			}
		}

		// UVs are read from the stream as stored (it may hold fewer than the builder's 4 channels).
		TOptional<FRealtimeMeshStream> TexCoordStream;
		if (FRealtimeMeshStream* Stored = LocalStreams.Find(FRealtimeMeshStreams::TexCoords))
		{
			TexCoordStream.Emplace(MoveTemp(*Stored));
			LocalStreams.Remove(FRealtimeMeshStreams::TexCoords);
		}
		TArray<TRealtimeMeshStridedStreamBuilder<FVector2f, void>, TInlineAllocator<4>> UVReaders;
		const int32 NumUVChannels = TexCoordStream.IsSet() ? FMath::Min(TexCoordStream->GetLayout().GetNumElements(), 4) : 0;
		for (int32 Channel = 0; Channel < NumUVChannels; ++Channel)
		{
			UVReaders.Emplace(*TexCoordStream, Channel);
		}

		FProceduralBuilder Reader(LocalStreams);

		const int32 NumVerts = Reader.NumVertices();
		const bool bHasNormalsAndTangents = Reader.HasTangents();
		const bool bHasColors = Reader.HasVertexColors();

		Vertices.SetNumUninitialized(NumVerts);
		if (bHasNormalsAndTangents)
		{
			Normals.SetNumUninitialized(NumVerts);
			Tangents.SetNumUninitialized(NumVerts);
		}
		if (bHasColors)
		{
			VertexColors.SetNumUninitialized(NumVerts);
		}
		if (NumUVChannels >= 1) { UV0.SetNumUninitialized(NumVerts); }
		if (NumUVChannels >= 2) { UV1.SetNumUninitialized(NumVerts); }
		if (NumUVChannels >= 3) { UV2.SetNumUninitialized(NumVerts); }
		if (NumUVChannels >= 4) { UV3.SetNumUninitialized(NumVerts); }

		for (int32 i = 0; i < NumVerts; ++i)
		{
			Vertices[i] = FVector(Reader.GetPosition(i));

			if (bHasNormalsAndTangents)
			{
				Normals[i] = FVector(Reader.GetNormal(i));
				Tangents[i] = FRealtimeMeshProceduralTangent(FVector(Reader.GetTangent(i)), false);
			}
			if (bHasColors)
			{
				VertexColors[i] = Reader.GetColor(i);
			}
			if (NumUVChannels >= 1) { UV0[i] = FVector2D(UVReaders[0].GetValue(i)); }
			if (NumUVChannels >= 2) { UV1[i] = FVector2D(UVReaders[1].GetValue(i)); }
			if (NumUVChannels >= 3) { UV2[i] = FVector2D(UVReaders[2].GetValue(i)); }
			if (NumUVChannels >= 4) { UV3[i] = FVector2D(UVReaders[3].GetValue(i)); }
		}

		const int32 NumTris = Reader.NumTriangles();
		Triangles.Reserve(NumTris * 3);
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			const TIndex3<uint32> Indices = Reader.GetTriangle(Tri);
			Triangles.Add(static_cast<int32>(Indices.V0));
			Triangles.Add(static_cast<int32>(Indices.V1));
			Triangles.Add(static_cast<int32>(Indices.V2));
		}

		bFound = true;
	});
	Accessor.Execute(GetProceduralMeshData());

	return bFound;
}


void URealtimeMeshProcedural::AddCollisionConvexMesh(const TArray<FVector>& ConvexVerts)
{
	if (ConvexVerts.Num() < 4)
	{
		return;
	}
	FRealtimeMeshSimpleGeometry Geo = GetSimpleGeometry();
	FRealtimeMeshCollisionConvex Convex;
	Convex.SetVertices(ConvexVerts);
	Geo.ConvexHulls.Add(Convex);
	SetSimpleGeometry(Geo);
}


void URealtimeMeshProcedural::ClearCollisionConvexMeshes()
{
	FRealtimeMeshSimpleGeometry Geo = GetSimpleGeometry();
	Geo.ConvexHulls = FSimpleShapeSet<FRealtimeMeshCollisionConvex>();
	SetSimpleGeometry(Geo);
}


bool URealtimeMeshProcedural::GetUseComplexAsSimpleCollision() const
{
	return GetCollisionConfig().bUseComplexAsSimpleCollision;
}


void URealtimeMeshProcedural::SetUseComplexAsSimpleCollision(bool bNewUseComplexAsSimpleCollision)
{
	FRealtimeMeshCollisionConfiguration Config = GetCollisionConfig();
	if (Config.bUseComplexAsSimpleCollision != bNewUseComplexAsSimpleCollision)
	{
		Config.bUseComplexAsSimpleCollision = bNewUseComplexAsSimpleCollision;
		SetCollisionConfig(Config);
	}
}


void URealtimeMeshProcedural::Reset()
{
	Super::Reset();
	BufferSetByIndex.Reset();
	MaxAllocatedIndex = 0;
}


void URealtimeMeshProcedural::PostLoad()
{
	// Base PostLoad kicks off the committed collision rebuild.
	Super::PostLoad();

	// BufferSetByIndex / MaxAllocatedIndex are Transient (the group-key USTRUCT has no UPROPERTY
	// members), so rebuild them from the loaded buffer sets. AllocateOrGetGroupKey creates each group
	// as Create(LODKey(0), SectionIndex, "PMC"), so GroupKey.Index() == SectionIndex.
	//
	// Relies on the group-key SlotIndex round-tripping (FRealtimeMeshVersion::SerializeSectionGroupKeySlotIndex);
	// older versions re-derived it from CRC32("PMC"), collapsing every group to one key.
	BufferSetByIndex.Reset();
	MaxAllocatedIndex = 0;

	if (IsTemplate())
	{
		return;
	}

	const TArray<FRealtimeMeshBufferSetKey> Groups = GetBufferSets(FRealtimeMeshLODKey(0));
	for (const FRealtimeMeshBufferSetKey& GroupKey : Groups)
	{
		if (GroupKey.Name() == GProceduralGroupSlotName)
		{
			const int32 SectionIndex = GroupKey.Index();
			BufferSetByIndex.Add(SectionIndex, GroupKey);
			if (SectionIndex + 1 > MaxAllocatedIndex)
			{
				MaxAllocatedIndex = SectionIndex + 1;
			}
		}
	}
}
