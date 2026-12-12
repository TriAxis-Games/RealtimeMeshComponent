// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Mesh/RealtimeMeshPolyGroupUtils.h"

#include "Algo/StableSort.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Core/RealtimeMeshDataTypes.h"
#include "Core/RealtimeMeshLayoutDispatch.h"
#include <atomic>

using namespace RealtimeMesh;

// Internal helpers for RealtimeMeshPolyGroupUtils.h; deliberately not public.
namespace RealtimeMeshAlgo::Private
{
	// Logged once: a mesh with the problem would log it on every update.
	void WarnPolyGroupHasSeveralRuns(int32 PolyGroupIndex)
	{
		static std::atomic<bool> bWarned(false);
		if (!bWarned.exchange(true, std::memory_order_relaxed))
		{
			UE_LOG(LogRealtimeMeshInterface, Warning, TEXT("Poly group %d's triangles aren't contiguous; its section draws only the first run of them. ")
				TEXT("Sort the triangles by poly group first (OrganizeTrianglesByPolyGroup). Logged once."), PolyGroupIndex);
		}
	}

	// Records the vertex/index range of one polygon-group segment under its group index, unless degenerate. A group
	// that already has a range keeps it: a section draws one range.
	template <typename IndexType>
	void AccumulateStreamRangeForPolyGroup(const FRealtimeMeshPolygonGroupRange& PolyGroup, TConstArrayView<const IndexType> Indices,
	                                       TMap<int32, FRealtimeMeshStreamRange>& OutStreamRanges)
	{
		if (OutStreamRanges.Contains(PolyGroup.PolygonGroupIndex))
		{
			WarnPolyGroupHasSeveralRuns(PolyGroup.PolygonGroupIndex);
			return;
		}

		int32 MinVertexIndex = Indices[PolyGroup.StartIndex * 3];
		int32 MaxVertexIndex = MinVertexIndex;
		const int32 MinTriangleIndex = PolyGroup.StartIndex;
		const int32 MaxTriangleIndex = PolyGroup.StartIndex + PolyGroup.Count;

		for (int32 Index = 0; Index < PolyGroup.Count; Index++)
		{
			const int32 FinalIndex = (PolyGroup.StartIndex + Index) * 3;
			MinVertexIndex = FMath::Min<IndexType>(MinVertexIndex, Indices[FinalIndex + 0]);
			MinVertexIndex = FMath::Min<IndexType>(MinVertexIndex, Indices[FinalIndex + 1]);
			MinVertexIndex = FMath::Min<IndexType>(MinVertexIndex, Indices[FinalIndex + 2]);

			MaxVertexIndex = FMath::Max<IndexType>(MaxVertexIndex, Indices[FinalIndex + 0]);
			MaxVertexIndex = FMath::Max<IndexType>(MaxVertexIndex, Indices[FinalIndex + 1]);
			MaxVertexIndex = FMath::Max<IndexType>(MaxVertexIndex, Indices[FinalIndex + 2]);
		}

		if (MaxVertexIndex != MinVertexIndex && MaxTriangleIndex != MinTriangleIndex)
		{
			OutStreamRanges.Add(PolyGroup.PolygonGroupIndex, FRealtimeMeshStreamRange(MinVertexIndex, MaxVertexIndex + 1, PolyGroup.StartIndex * 3, (PolyGroup.StartIndex + PolyGroup.Count) * 3));
		}
	}

	template <typename PolygonGroupType>
	void GenerateSortedRemapTable(TConstArrayView<const PolygonGroupType> PolygonGroups, TArrayView<uint32> OutRemapTable)
	{
		check(PolygonGroups.Num() == OutRemapTable.Num());

		for (int32 Index = 0; Index < OutRemapTable.Num(); Index++)
		{
			OutRemapTable[Index] = Index;
		}

		// Stable so triangle order within each group is preserved.
		Algo::StableSortBy(OutRemapTable, [&PolygonGroups](int32 Index)
		{
			return PolygonGroups[Index];
		});
	}

	bool GenerateSortedRemapTable(const FRealtimeMeshStream& PolygonGroups, TArrayView<uint32> OutRemapTable)
	{
		return TElementDispatch<uint16, int16, uint32, int32>::Visit(PolygonGroups,
			[&](auto View)
			{
				using T = typename decltype(View)::ElementType;
				GenerateSortedRemapTable(TConstArrayView<const T>(View.GetData(), View.Num()), OutRemapTable);
			});
	}

	// Each remap entry moves RowsPerEntry rows: 3 for a triangle stream with one index per row.
	void ApplyRemapTableToStream(TArrayView<uint32> RemapTable, FRealtimeMeshStream& Stream, int32 RowsPerEntry = 1)
	{
		check(RemapTable.Num() * RowsPerEntry == Stream.Num());
		FRealtimeMeshStream NewData(Stream.GetStreamKey(), Stream.GetLayout());
		NewData.SetNumUninitialized(Stream.Num());

		const SIZE_T EntrySize = static_cast<SIZE_T>(Stream.GetStride()) * RowsPerEntry;
		for (int32 Index = 0; Index < RemapTable.Num(); Index++)
		{
			const SIZE_T OldIndex = RemapTable[Index];
			FMemory::Memcpy(NewData.GetData() + Index * EntrySize, Stream.GetData() + OldIndex * EntrySize, EntrySize);
		}

		Stream = MoveTemp(NewData);
	}

	// Invokes the callback once per contiguous run of the same polygroup index.
	template <typename PolygonGroupType>
	void GatherSegmentsFromPolygonGroupIndices(TConstArrayView<const PolygonGroupType> PolygonGroupIndices,
	                                           const TFunctionRef<void(const FRealtimeMeshPolygonGroupRange& NewSegment)>& OnAddNewSegmentFunction)
	{
		if (PolygonGroupIndices.Num() < 1)
		{
			return;
		}

		FRealtimeMeshPolygonGroupRange NextSegment;
		NextSegment.PolygonGroupIndex = PolygonGroupIndices[0];
		NextSegment.StartIndex = 0;
		for (int32 Index = 1; Index < PolygonGroupIndices.Num(); Index++)
		{
			const int32 CurrentMatIndex = PolygonGroupIndices[Index];

			if (CurrentMatIndex != NextSegment.PolygonGroupIndex)
			{
				NextSegment.Count = Index - NextSegment.StartIndex;
				OnAddNewSegmentFunction(NextSegment);
				NextSegment.PolygonGroupIndex = CurrentMatIndex;
				NextSegment.StartIndex = Index;
			}
		}
		NextSegment.Count = PolygonGroupIndices.Num() - NextSegment.StartIndex;
		OnAddNewSegmentFunction(NextSegment);
	}

	template <typename IndexType>
	void GatherStreamRangesFromPolyGroupRanges(TConstArrayView<const FRealtimeMeshPolygonGroupRange> PolygonGroupSegments, TConstArrayView<const IndexType> Indices,
	                                           TMap<int32, FRealtimeMeshStreamRange>& OutStreamRanges)
	{
		const int32 NumTriangles = Indices.Num() / 3;
		bool bReportedBadSegment = false;
		for (FRealtimeMeshPolygonGroupRange PolyGroup : PolygonGroupSegments)
		{
			if (PolyGroup.Count < 1)
			{
				continue;
			}

			// Segments come from the caller's stream, so they can point past the triangles: those are cut off.
			const int64 End = static_cast<int64>(PolyGroup.StartIndex) + PolyGroup.Count;
			if (PolyGroup.StartIndex < 0 || End > NumTriangles)
			{
				if (!bReportedBadSegment)
				{
					UE_LOG(LogRealtimeMeshInterface, Error, TEXT("Poly group segment (group %d, triangles %d to %lld) is outside the %d triangles; the part outside isn't drawn."),
						PolyGroup.PolygonGroupIndex, PolyGroup.StartIndex, End - 1, NumTriangles);
					bReportedBadSegment = true;
				}
				const int32 Start = FMath::Clamp(PolyGroup.StartIndex, 0, NumTriangles);
				PolyGroup.Count = static_cast<int32>(FMath::Clamp<int64>(End, Start, NumTriangles) - Start);
				PolyGroup.StartIndex = Start;
				if (PolyGroup.Count < 1)
				{
					continue;
				}
			}

			AccumulateStreamRangeForPolyGroup(PolyGroup, Indices, OutStreamRanges);
		}
	}

	void GatherStreamRangesFromPolyGroupRanges(TConstArrayView<const FRealtimeMeshPolygonGroupRange> PolygonGroupSegments,
	                                           const FRealtimeMeshStream& Triangles, TMap<int32, FRealtimeMeshStreamRange>& OutStreamRanges)
	{
		const bool bDispatched = TElementDispatch<uint16, int16, uint32, int32>::Visit(Triangles,
			[&](auto View)
			{
				using T = typename decltype(View)::ElementType;
				GatherStreamRangesFromPolyGroupRanges(PolygonGroupSegments, TConstArrayView<const T>(View.GetData(), View.Num()), OutStreamRanges);
			});
		checkf(bDispatched, TEXT("Unsupported format for Triangles"));
	}

	void GatherStreamRangesFromPolyGroupRanges(const FRealtimeMeshStream& PolygonGroupSegments,
	                                           const FRealtimeMeshStream& Triangles, TMap<int32, FRealtimeMeshStreamRange>& OutStreamRanges)
	{
		const TConstArrayView<const FRealtimeMeshPolygonGroupRange> PolyGroupRanges = PolygonGroupSegments.GetArrayView<FRealtimeMeshPolygonGroupRange>();
		GatherStreamRangesFromPolyGroupRanges(PolyGroupRanges, Triangles, OutStreamRanges);
	}

	template <typename PolygonGroupType, typename IndexType>
	void GatherStreamRangesFromPolyGroupIndices(TConstArrayView<const PolygonGroupType> PolygonGroupIndices, TConstArrayView<const IndexType> Indices,
	                                            TMap<int32, FRealtimeMeshStreamRange>& OutStreamRanges)
	{
		if (PolygonGroupIndices.Num() < 1 || Indices.Num() < 3)
		{
			return;
		}

		// Extra poly group rows (more than there are triangles) have nothing to draw.
		const int32 MaxTriangleCount = FMath::Min(PolygonGroupIndices.Num(), Indices.Num() / 3);

		GatherSegmentsFromPolygonGroupIndices(PolygonGroupIndices.Slice(0, MaxTriangleCount), [&](const FRealtimeMeshPolygonGroupRange& PolyGroup)
		{
			AccumulateStreamRangeForPolyGroup(PolyGroup, Indices, OutStreamRanges);
		});
	}

	template <typename PolygonGroupType>
	void GatherStreamRangesFromPolyGroupIndices(TConstArrayView<const PolygonGroupType> PolygonGroupIndices, const FRealtimeMeshStream& Indices,
	                                            TMap<int32, FRealtimeMeshStreamRange>& OutStreamRanges)
	{
		const bool bDispatched = TElementDispatch<uint16, int16, uint32, int32>::Visit(Indices,
			[&](auto View)
			{
				using T = typename decltype(View)::ElementType;
				GatherStreamRangesFromPolyGroupIndices(PolygonGroupIndices, TConstArrayView<const T>(View.GetData(), View.Num()), OutStreamRanges);
			});
		checkf(bDispatched, TEXT("Unsupported format for Indices"));
	}

	void GatherStreamRangesFromPolyGroupIndices(const FRealtimeMeshStream& PolygonGroupIndices, const FRealtimeMeshStream& Indices,
	                                            TMap<int32, FRealtimeMeshStreamRange>& OutStreamRanges)
	{
		const bool bDispatched = TElementDispatch<uint16, int16, uint32, int32>::Visit(PolygonGroupIndices,
			[&](auto View)
			{
				using T = typename decltype(View)::ElementType;
				GatherStreamRangesFromPolyGroupIndices(TConstArrayView<const T>(View.GetData(), View.Num()), Indices, OutStreamRanges);
			});
		checkf(bDispatched, TEXT("Unsupported format for PolygonGroupIndices"));
	}
}

bool RealtimeMeshAlgo::OrganizeTrianglesByPolyGroup(FRealtimeMeshStream& IndexStream, FRealtimeMeshStream& PolygonGroupStream,
                                                       TArrayView<uint32> OutRemapTable)
{
	// Three indices per row, or one (three rows per triangle).
	const int32 RowsPerTriangle = IndexStream.GetNumElements() == 3 ? 1 : (IndexStream.GetNumElements() == 1 ? 3 : 0);
	if (RowsPerTriangle == 0 || IndexStream.Num() != PolygonGroupStream.Num() * RowsPerTriangle)
	{
		return false;
	}

	if (OutRemapTable.Num() != PolygonGroupStream.Num())
	{
		return false;
	}

	if (Private::GenerateSortedRemapTable(PolygonGroupStream, OutRemapTable))
	{
		Private::ApplyRemapTableToStream(OutRemapTable, IndexStream, RowsPerTriangle);
		Private::ApplyRemapTableToStream(OutRemapTable, PolygonGroupStream);
		return true;
	}
	return false;
}

bool RealtimeMeshAlgo::OrganizeTrianglesByPolyGroup(FRealtimeMeshStreamSet& InStreamSet, const FRealtimeMeshStreamKey& IndexStreamKey,
                                                       const FRealtimeMeshStreamKey& PolygonGroupStreamKey, TArray<uint32>* OutRemapTable)
{
	FRealtimeMeshStream* IndexStream = InStreamSet.Find(IndexStreamKey);
	FRealtimeMeshStream* PolygonGroupStream = InStreamSet.Find(PolygonGroupStreamKey);

	if (!IndexStream || !PolygonGroupStream)
	{
		return false;
	}

	TArray<uint32> Temp;
	TArray<uint32>* RemapTable = OutRemapTable ? OutRemapTable : &Temp;
	RemapTable->SetNumUninitialized(PolygonGroupStream->Num());

	return OrganizeTrianglesByPolyGroup(*IndexStream, *PolygonGroupStream, *RemapTable);
}

TOptional<TMap<int32, FRealtimeMeshStreamRange>> RealtimeMeshAlgo::GetStreamRangesFromPolyGroups(const FRealtimeMeshStreamSet& Streams,
                                                                                                 const FRealtimeMeshStreamKey& TrianglesKey,
                                                                                                 const FRealtimeMeshStreamKey& PolyGroupsKey,
                                                                                                 const FRealtimeMeshStreamKey& PolyGroupSegmentsKey)
{
	if (const auto Triangles = Streams.Find(TrianglesKey))
	{
		if (const auto PolyGroupSegments = Streams.Find(PolyGroupSegmentsKey))
		{
			TMap<int32, FRealtimeMeshStreamRange> Ranges;
			Private::GatherStreamRangesFromPolyGroupRanges(*PolyGroupSegments, *Triangles, Ranges);
			return MoveTemp(Ranges);
		}

		if (const auto PolyGroupIndices = Streams.Find(PolyGroupsKey))
		{
			TMap<int32, FRealtimeMeshStreamRange> Ranges;
			Private::GatherStreamRangesFromPolyGroupIndices(*PolyGroupIndices, *Triangles, Ranges);
			return MoveTemp(Ranges);
		}
	}

	return TOptional<TMap<int32, FRealtimeMeshStreamRange>>();
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
TOptional<TMap<int32, FRealtimeMeshStreamRange>> RealtimeMeshAlgo::GetStreamRangesFromPolyGroupsDepthOnly(const FRealtimeMeshStreamSet& Streams)
{
	return GetStreamRangesFromPolyGroups(Streams, FRealtimeMeshStreams::DepthOnlyTriangles, FRealtimeMeshStreams::DepthOnlyPolyGroups,
	                                     FRealtimeMeshStreams::DepthOnlyPolyGroupSegments);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
