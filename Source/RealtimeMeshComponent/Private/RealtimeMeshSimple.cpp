// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshSimple.h"

#include "RealtimeMeshComponent.h"
#include "RealtimeMeshCore.h"
#include "Core/RealtimeMeshBuilder.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "Async/Async.h"
#include "Core/RealtimeMeshFuture.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "Mesh/RealtimeMeshPolyGroupUtils.h"
#include "Mesh/RealtimeMeshBlueprintMeshBuilder.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "Logging/MessageLog.h"

#define LOCTEXT_NAMESPACE "RealtimeMeshSimple"

using namespace RealtimeMesh;

namespace RealtimeMesh
{
	namespace
	{
		// Poly group sections come from either stream; GetStreamRangesFromPolyGroups prefers the segments.
		bool HasPolyGroupData(const FRealtimeMeshStreamSet& Streams)
		{
			return Streams.Contains(FRealtimeMeshStreams::PolyGroups) || Streams.Contains(FRealtimeMeshStreams::PolyGroupSegments);
		}

		bool IsPolyGroupDataKey(const FRealtimeMeshStreamKey& StreamKey)
		{
			return StreamKey == FRealtimeMeshStreams::PolyGroups || StreamKey == FRealtimeMeshStreams::PolyGroupSegments;
		}
	}

	// -------- FRealtimeMeshBufferSetSimple --------

	void FRealtimeMeshBufferSetSimple::SetPolyGroupSectionHandler(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshPolyGroupConfigHandler& NewHandler)
	{
		if (NewHandler.IsBound())
		{
			ConfigHandler = NewHandler;
		}
		else
		{
			ClearPolyGroupSectionHandler(UpdateContext);
		}
	}

	void FRealtimeMeshBufferSetSimple::ClearPolyGroupSectionHandler(FRealtimeMeshUpdateContext& UpdateContext)
	{
		ConfigHandler = FRealtimeMeshPolyGroupConfigHandler::CreateSP(this, &FRealtimeMeshBufferSetSimple::DefaultPolyGroupSectionHandler);
	}

	void FRealtimeMeshBufferSetSimple::ProcessMeshData(const FRealtimeMeshLockContext& LockContext, TFunctionRef<void(const FRealtimeMeshStreamSet&)> ProcessFunc) const
	{
		ProcessFunc(Streams);
	}

	void FRealtimeMeshBufferSetSimple::RefreshPolyGroupSectionsAfterEdit(FRealtimeMeshUpdateContext& UpdateContext, const TArray<FRealtimeMeshStreamKey>& EditedStreams, int32 NumVerticesBeforeEdit)
	{
		if (!bAutoCreateSectionsForPolygonGroups)
		{
			return;
		}

		const FRealtimeMeshStream* Positions = AsConst(Streams).Find(FRealtimeMeshStreams::Position);
		const bool bVertexCountChanged = (Positions ? Positions->Num() : 0) != NumVerticesBeforeEdit;

		bool bRefresh = false;
		for (const FRealtimeMeshStreamKey& StreamKey : EditedStreams)
		{
			bRefresh |= StreamKey == FRealtimeMeshStreams::Triangles || IsPolyGroupDataKey(StreamKey)
				|| (StreamKey == FRealtimeMeshStreams::Position && bVertexCountChanged);
		}

		if (bRefresh)
		{
			UpdatePolyGroupSections(UpdateContext, false);
		}
	}

	void FRealtimeMeshBufferSetSimple::EditMeshData(FRealtimeMeshUpdateContext& UpdateContext, TFunctionRef<TSet<FRealtimeMeshStreamKey>(FRealtimeMeshStreamSet&)> EditFunc)
	{
		const FRealtimeMeshStream* PositionsBefore = AsConst(Streams).Find(FRealtimeMeshStreams::Position);
		const int32 NumVerticesBefore = PositionsBefore ? PositionsBefore->Num() : 0;
		TSharedPtr<const FRealtimeMeshStream> PositionsForPrevious = SharePositionsForPreviousPositions();

		auto UpdatedStreams = EditFunc(Streams);

		for (const auto& UpdatedStream : UpdatedStreams)
		{
			if (UpdatedStream == FRealtimeMeshStreams::PositionPrev && PositionsForPrevious.IsValid())
			{
				continue; // TakePreviousPositions fills it below
			}
			if (Streams.Contains(UpdatedStream))
			{
				CommitStreamEdit(UpdateContext, UpdatedStream, FInt32Range::Empty());
			}
			else
			{
				FMessageLog("RealtimeMesh").Error(
					FText::Format(LOCTEXT("EditMeshData_InvalidStream", "Unable to update stream {0} in mesh {1}"),
								  FText::FromString(UpdatedStream.ToString()), FText::FromName(Context->GetMeshName())));
			}
		}

		if (PositionsForPrevious.IsValid() && UpdatedStreams.Contains(FRealtimeMeshStreams::Position))
		{
			FRealtimeMeshStream OldPositions;
			TakeStream(MoveTemp(PositionsForPrevious), OldPositions);
			TakePreviousPositions(UpdateContext, MoveTemp(OldPositions), true);
		}

		RefreshPolyGroupSectionsAfterEdit(UpdateContext, UpdatedStreams.Array(), NumVerticesBefore);
	}

	void FRealtimeMeshBufferSetSimple::EditMeshDataRanged(FRealtimeMeshUpdateContext& UpdateContext, TFunctionRef<TMap<FRealtimeMeshStreamKey, FInt32Range>(FRealtimeMeshStreamSet&)> EditFunc)
	{
		const FRealtimeMeshStream* PositionsBefore = AsConst(Streams).Find(FRealtimeMeshStreams::Position);
		const int32 NumVerticesBefore = PositionsBefore ? PositionsBefore->Num() : 0;
		TSharedPtr<const FRealtimeMeshStream> PositionsForPrevious = SharePositionsForPreviousPositions();

		const TMap<FRealtimeMeshStreamKey, FInt32Range> UpdatedStreams = EditFunc(Streams);

		for (const TPair<FRealtimeMeshStreamKey, FInt32Range>& Updated : UpdatedStreams)
		{
			if (Updated.Key == FRealtimeMeshStreams::PositionPrev && PositionsForPrevious.IsValid())
			{
				continue; // TakePreviousPositions fills it below
			}
			if (Streams.Contains(Updated.Key))
			{
				CommitStreamEdit(UpdateContext, Updated.Key, Updated.Value);
			}
			else
			{
				FMessageLog("RealtimeMesh").Error(
					FText::Format(LOCTEXT("EditMeshData_InvalidStream", "Unable to update stream {0} in mesh {1}"),
								  FText::FromString(Updated.Key.ToString()), FText::FromName(Context->GetMeshName())));
			}
		}

		if (PositionsForPrevious.IsValid() && UpdatedStreams.Contains(FRealtimeMeshStreams::Position))
		{
			FRealtimeMeshStream OldPositions;
			TakeStream(MoveTemp(PositionsForPrevious), OldPositions);
			TakePreviousPositions(UpdateContext, MoveTemp(OldPositions), true);
		}

		TArray<FRealtimeMeshStreamKey> EditedKeys;
		UpdatedStreams.GetKeys(EditedKeys);
		RefreshPolyGroupSectionsAfterEdit(UpdateContext, EditedKeys, NumVerticesBefore);
	}

	void FRealtimeMeshBufferSetSimple::CreateOrUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream)
	{
		const FRealtimeMeshStreamKey IncomingKey = Stream.GetStreamKey();
		FRealtimeMeshBufferSetManaged::CreateOrUpdateStream(UpdateContext, MoveTemp(Stream));

		if (bAutoCreateSectionsForPolygonGroups && !bDeferPolyGroupUpdates)
		{
			const bool bShouldCreateSingularSection = ShouldCreateSingularSection();

			if (IncomingKey == FRealtimeMeshStreams::Triangles || (!bShouldCreateSingularSection && IsPolyGroupDataKey(IncomingKey)))
			{
				UpdatePolyGroupSections(UpdateContext, false);
			}
		}
	}

	void FRealtimeMeshBufferSetSimple::SetAllStreams(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStreamSet&& InStreams)
	{
		bool bWantsPolyGroupUpdate = false;
		if (bAutoCreateSectionsForPolygonGroups)
		{
			if (HasPolyGroupData(InStreams) || InStreams.Contains(FRealtimeMeshStreams::Triangles))
			{
				bWantsPolyGroupUpdate = true;
			}
		}

		{
			TGuardValue<bool> Guard(bDeferPolyGroupUpdates, true);
			FRealtimeMeshBufferSetManaged::SetAllStreams(UpdateContext, MoveTemp(InStreams));
		}

		if (bWantsPolyGroupUpdate)
		{
			UpdatePolyGroupSections(UpdateContext, false);
		}
	}

	const FRealtimeMeshSectionKey& FRealtimeMeshBufferSetSimple::GetPolyGroupSectionKey(int32 PolyGroupIndex) const
	{
		if (const FRealtimeMeshSectionKey* Existing = PolyGroupSectionKeyCache.Find(PolyGroupIndex))
		{
			return *Existing;
		}
		return PolyGroupSectionKeyCache.Add(PolyGroupIndex, FRealtimeMeshSectionKey::CreateForPolyGroup(Key, PolyGroupIndex));
	}

	void FRealtimeMeshBufferSetSimple::UpdatePolyGroupSections(FRealtimeMeshUpdateContext& UpdateContext, bool bUpdateDepthOnly)
	{
		// Sections draw the triangles: depth-only streams are stored data and never decide a section's range.
		if (bUpdateDepthOnly)
		{
			return;
		}

		// Data without poly groups collapses back to the single poly-group-0 section.
		if (!HasPolyGroupData(Streams))
		{
			const FRealtimeMeshSectionKey SingularKey = GetPolyGroupSectionKey(0);
			for (const FRealtimeMeshSectionKey& SectionKey : GetSectionKeys(UpdateContext))
			{
				if (SectionKey.IsPolyGroupKey() && SectionKey != SingularKey)
				{
					RemoveSection(UpdateContext, SectionKey);
				}
			}
		}

		if (ShouldCreateSingularSection())
		{
			const FRealtimeMeshSectionKey PolyGroupKey = GetPolyGroupSectionKey(0);

			if (const auto Section = GetSectionAs<FRealtimeMeshSectionManaged>(UpdateContext, PolyGroupKey))
			{
				Section->UpdateStreamRange(UpdateContext, GetValidStreamRange(UpdateContext));
			}
			else
			{
				const FRealtimeMeshSectionConfig SectionConfig = ConfigHandler.IsBound()
					? ConfigHandler.Execute(0)
					: FRealtimeMeshSectionConfig(0);

				CreateOrUpdateSection(UpdateContext, PolyGroupKey, SectionConfig, GetValidStreamRange(UpdateContext));
			}
		}
		else
		{
			auto Result = RealtimeMeshAlgo::GetStreamRangesFromPolyGroups(Streams);

			if (Result)
			{
				TSet<FRealtimeMeshSectionKey> LivePolyGroupSections;
				for (const auto Range : Result.GetValue())
				{
					const FRealtimeMeshSectionKey PolyGroupKey = GetPolyGroupSectionKey(Range.Key);
					LivePolyGroupSections.Add(PolyGroupKey);

					if (const auto Section = GetSectionAs<FRealtimeMeshSectionManaged>(UpdateContext, PolyGroupKey))
					{
						Section->UpdateStreamRange(UpdateContext, Range.Value);
					}
					else
					{
						const FRealtimeMeshSectionConfig SectionConfig = ConfigHandler.IsBound()
							? ConfigHandler.Execute(Range.Key)
							: FRealtimeMeshSectionConfig(Range.Key);
						CreateOrUpdateSection(UpdateContext, PolyGroupKey, SectionConfig, Range.Value);
					}
				}

				for (FRealtimeMeshSectionKey SectionKey : GetSectionKeys(UpdateContext))
				{
					check(Sections.Contains(SectionKey));
					const auto& Section = *Sections.Find(SectionKey);
					// A poly group missing from the data loses its section.
					const bool bStale = !LivePolyGroupSections.Contains(SectionKey);
					if (Section->GetKey(UpdateContext).IsPolyGroupKey() && (bStale || Section->GetStreamRange(UpdateContext).Vertices.IsEmpty() || Section->GetStreamRange(UpdateContext).Indices.IsEmpty()))
					{
						RemoveSection(UpdateContext, SectionKey);
					}
				}
			}
		}
	}

	FRealtimeMeshSectionConfig FRealtimeMeshBufferSetSimple::DefaultPolyGroupSectionHandler(int32 PolyGroupIndex) const
	{
		return FRealtimeMeshSectionConfig(PolyGroupIndex);
	}

	bool FRealtimeMeshBufferSetSimple::ShouldCreateSingularSection() const
	{
		return !HasPolyGroupData(Streams) &&
			(Sections.Num() == 0 || (Sections.Num() == 1 && Sections.Contains(GetPolyGroupSectionKey(0))));
	}


	// -------- FRealtimeMeshSimple --------

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshSimple::CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey,
		const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
	{
		FRealtimeMeshUpdateBuilder UpdateBuilder;

		UpdateBuilder.AddLODTask<FRealtimeMeshLODManaged>(BufferSetKey, [BufferSetKey, InConfig](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODManaged& LOD)
		{
			LOD.CreateOrUpdateBufferSet(UpdateContext, BufferSetKey, InConfig);
		});

		UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
			[bShouldAutoCreateSectionsForPolyGroups](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetSimple& BufferSet)
		{
			BufferSet.SetShouldAutoCreateSectionsForPolyGroups(UpdateContext, bShouldAutoCreateSectionsForPolyGroups);
		});

		return UpdateBuilder.Commit(this->AsShared());
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshSimple::CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData,
		const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
	{
		FRealtimeMeshUpdateBuilder UpdateBuilder;

		UpdateBuilder.AddLODTask<FRealtimeMeshLODManaged>(BufferSetKey, [BufferSetKey, InConfig](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODManaged& LOD)
		{
			LOD.CreateOrUpdateBufferSet(UpdateContext, BufferSetKey, InConfig);
		});

		UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
			[bShouldAutoCreateSectionsForPolyGroups, MeshData = MoveTemp(MeshData)](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetSimple& BufferSet) mutable
		{
			BufferSet.SetShouldAutoCreateSectionsForPolyGroups(UpdateContext, bShouldAutoCreateSectionsForPolyGroups);
			BufferSet.SetAllStreams(UpdateContext, MoveTemp(MeshData));
		});

		return UpdateBuilder.Commit(this->AsShared());
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshSimple::CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData,
		const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
	{
		FRealtimeMeshStreamSet MeshDataCopy(MeshData);
		return CreateBufferSet(BufferSetKey, MoveTemp(MeshDataCopy), InConfig, bShouldAutoCreateSectionsForPolyGroups);
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshSimple::UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData)
	{
		FRealtimeMeshUpdateBuilder UpdateBuilder;

		UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
			[MeshData = MoveTemp(MeshData)](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetSimple& BufferSet) mutable
		{
			BufferSet.SetAllStreams(UpdateContext, MoveTemp(MeshData));
		});

		return UpdateBuilder.Commit(this->AsShared());
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshSimple::UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData)
	{
		FRealtimeMeshStreamSet Copy(MeshData);
		return UpdateBufferSet(BufferSetKey, MoveTemp(Copy));
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshSimple::CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData,
		const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
	{
		FRealtimeMeshUpdateBuilder UpdateBuilder;

		// Both tasks run in one update under the write lock, so the existence check and the write can't be split.
		UpdateBuilder.AddLODTask<FRealtimeMeshLODManaged>(BufferSetKey,
			[BufferSetKey, InConfig, bShouldAutoCreateSectionsForPolyGroups](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODManaged& LOD)
		{
			if (!LOD.GetBufferSet(UpdateContext, BufferSetKey).IsValid())
			{
				LOD.CreateOrUpdateBufferSet(UpdateContext, BufferSetKey, InConfig);
				LOD.GetBufferSetAs<FRealtimeMeshBufferSetSimple>(UpdateContext, BufferSetKey)->SetShouldAutoCreateSectionsForPolyGroups(UpdateContext, bShouldAutoCreateSectionsForPolyGroups);
			}
		});

		UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
			[MeshData = MoveTemp(MeshData)](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetSimple& BufferSet) mutable
		{
			BufferSet.SetAllStreams(UpdateContext, MoveTemp(MeshData));
		});

		return UpdateBuilder.Commit(this->AsShared());
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshSimple::CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData,
		const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
	{
		FRealtimeMeshStreamSet Copy(MeshData);
		return CreateOrUpdateBufferSet(BufferSetKey, MoveTemp(Copy), InConfig, bShouldAutoCreateSectionsForPolyGroups);
	}
}


// -------- URealtimeMeshSimple --------

URealtimeMeshSimple::URealtimeMeshSimple(const FObjectInitializer& ObjectInitializer)
	: URealtimeMeshManaged(ObjectInitializer)
{
	if (!IsTemplate())
	{
		const auto SR = MakeShared<RealtimeMesh::FRealtimeMeshContext>();
		Initialize(SR, MakeShared<RealtimeMesh::FRealtimeMeshSimple>(SR));

		FRealtimeMeshUpdateContext UpdateContext(GetMeshData());
		MeshRef->InitializeLODs(UpdateContext, RealtimeMesh::TFixedLODArray<FRealtimeMeshLODConfig>{FRealtimeMeshLODConfig()});
	}
}

URealtimeMeshSimple* URealtimeMeshSimple::InitializeRealtimeMeshSimple(URealtimeMeshComponent* Owner)
{
	if (IsValid(Owner))
	{
		return Owner->InitializeRealtimeMesh<URealtimeMeshSimple>();
	}
	return nullptr;
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey,
	const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
{
	return GetMeshAs<FRealtimeMeshSimple>()->CreateBufferSet(BufferSetKey, InConfig, bShouldAutoCreateSectionsForPolyGroups);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData,
	const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
{
	return GetMeshAs<FRealtimeMeshSimple>()->CreateBufferSet(BufferSetKey, MoveTemp(MeshData), InConfig, bShouldAutoCreateSectionsForPolyGroups);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData,
	const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
{
	return GetMeshAs<FRealtimeMeshSimple>()->CreateBufferSet(BufferSetKey, MeshData, InConfig, bShouldAutoCreateSectionsForPolyGroups);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData)
{
	return GetMeshAs<FRealtimeMeshSimple>()->UpdateBufferSet(BufferSetKey, MoveTemp(MeshData));
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData)
{
	return GetMeshAs<FRealtimeMeshSimple>()->UpdateBufferSet(BufferSetKey, MeshData);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData,
	const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
{
	return GetMeshAs<FRealtimeMeshSimple>()->CreateOrUpdateBufferSet(BufferSetKey, MoveTemp(MeshData), InConfig, bShouldAutoCreateSectionsForPolyGroups);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData,
	const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups)
{
	return GetMeshAs<FRealtimeMeshSimple>()->CreateOrUpdateBufferSet(BufferSetKey, MeshData, InConfig, bShouldAutoCreateSectionsForPolyGroups);
}

TSharedPtr<FRealtimeMeshBufferSetSimple> URealtimeMeshSimple::GetBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey) const
{
	// WARNING: the lock is released on return, so using the result races with mesh updates. Use it only
	// briefly on the game thread, or prefer ProcessBufferSet()/ProcessMesh()/EditMeshInPlace().
	FRealtimeMeshAccessor Accessor;

	TSharedPtr<FRealtimeMeshBufferSetSimple> FoundBufferSet;

	Accessor.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
	[&FoundBufferSet](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetSimple& BufferSet)
	{
		FoundBufferSet = StaticCastSharedRef<FRealtimeMeshBufferSetSimple, FRealtimeMeshBufferSet>(const_cast<FRealtimeMeshBufferSetSimple&>(BufferSet).AsShared());
	});

	Accessor.Execute(GetMeshData());

	return FoundBufferSet;
}

void URealtimeMeshSimple::ProcessBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, TFunctionRef<void(const FRealtimeMeshBufferSetSimple&)> ProcessFunc) const
{
	FRealtimeMeshAccessor Accessor;

	Accessor.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
	[&ProcessFunc](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetSimple& BufferSet)
	{
		ProcessFunc(BufferSet);
	});

	Accessor.Execute(GetMeshData());
}

void URealtimeMeshSimple::ProcessMesh(const FRealtimeMeshBufferSetKey& BufferSetKey, const TFunctionRef<void(const FRealtimeMeshStreamSet&)>& ProcessFunc) const
{
	FRealtimeMeshAccessor Accessor;

	Accessor.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
	[&ProcessFunc](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetSimple& BufferSet)
	{
		BufferSet.ProcessMeshData(LockContext, ProcessFunc);
	});

	Accessor.Execute(GetMeshData());
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::EditMeshInPlace(const FRealtimeMeshBufferSetKey& BufferSetKey, const TFunctionRef<TSet<FRealtimeMeshStreamKey>(FRealtimeMeshStreamSet&)>& EditFunc)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
	[&EditFunc](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetSimple& BufferSet)
	{
		BufferSet.EditMeshData(UpdateContext, EditFunc);
	});

	return UpdateBuilder.Commit(GetMeshData());
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshSimple::EditMeshInPlaceRanged(const FRealtimeMeshBufferSetKey& BufferSetKey, const TFunctionRef<TMap<FRealtimeMeshStreamKey, FInt32Range>(FRealtimeMeshStreamSet&)>& EditFunc)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
	[&EditFunc](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetSimple& BufferSet)
	{
		BufferSet.EditMeshDataRanged(UpdateContext, EditFunc);
	});

	return UpdateBuilder.Commit(GetMeshData());
}

void URealtimeMeshSimple::CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete)
{
	if (!IsValid(MeshData))
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("CreateBufferSet on %s: MeshData is null, so buffer set %s was not created."), *GetPathName(), *BufferSetKey.ToString());
		(void)OnComplete.ExecuteIfBound(ERealtimeMeshProxyUpdateStatus::NoUpdate);
		return;
	}
	TFuture<ERealtimeMeshProxyUpdateStatus> Continuation = CreateBufferSet(BufferSetKey, MeshData->GetStreamSet());
	Continuation.Next([OnComplete](ERealtimeMeshProxyUpdateStatus Status)
	{
		ensure(IsInGameThread());
		(void)OnComplete.ExecuteIfBound(Status);
	});
}

FRealtimeMeshBufferSetKey URealtimeMeshSimple::CreateBufferSetUnique(const FRealtimeMeshLODKey& LODKey, URealtimeMeshStreamSet* MeshData,
                                                                           const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	// A mesh loaded from an earlier run can hold a slot CreateUnique gives out again.
	FRealtimeMeshBufferSetKey BufferSetKey = FRealtimeMeshBufferSetKey::CreateUnique(LODKey);
	while (HasBufferSet(BufferSetKey))
	{
		BufferSetKey = FRealtimeMeshBufferSetKey::CreateUnique(LODKey);
	}
	CreateBufferSet(BufferSetKey, MeshData, CompletionCallback);
	return BufferSetKey;
}

void URealtimeMeshSimple::UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, URealtimeMeshStreamSet* MeshData,
                                             const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	// Null-MeshData handling intentionally differs from CreateBufferSet; changing either would alter BP behavior.
	if (MeshData)
	{
		UpdateBufferSet(BufferSetKey, MeshData->GetStreamSet()).Next([CompletionCallback](ERealtimeMeshProxyUpdateStatus Status)
		{
			(void)CompletionCallback.ExecuteIfBound(Status);
		});
	}
	else
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("UpdateBufferSet on %s: MeshData is null, so buffer set %s was not updated."), *GetPathName(), *BufferSetKey.ToString());
		FEditorScriptExecutionGuard ScriptGuard;
		if (CompletionCallback.IsBound())
		{
			(void)CompletionCallback.ExecuteIfBound(ERealtimeMeshProxyUpdateStatus::NoUpdate);
		}
	}
}

void URealtimeMeshSimple::CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshBufferSetConfig& Config,
	const FRealtimeMeshManagedCompletionCallback& OnComplete)
{
	if (!IsValid(MeshData))
	{
		UE_LOG(LogRealtimeMesh, Error, TEXT("CreateOrUpdateBufferSet on %s: MeshData is null, so buffer set %s was not changed."), *GetPathName(), *BufferSetKey.ToString());
		(void)OnComplete.ExecuteIfBound(ERealtimeMeshProxyUpdateStatus::NoUpdate);
		return;
	}
	CreateOrUpdateBufferSet(BufferSetKey, MeshData->GetStreamSet(), Config).Next([OnComplete](ERealtimeMeshProxyUpdateStatus Status)
	{
		ensure(IsInGameThread());
		(void)OnComplete.ExecuteIfBound(Status);
	});
}

void URealtimeMeshSimple::SetShouldAutoCreateSectionsForPolyGroups(const FRealtimeMeshBufferSetKey& BufferSetKey, bool bNewValue)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
	[&bNewValue](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetSimple& BufferSet)
	{
		BufferSet.SetShouldAutoCreateSectionsForPolyGroups(UpdateContext, bNewValue);
	});

	UpdateBuilder.Commit(GetMeshData());
}

bool URealtimeMeshSimple::ShouldAutoCreateSectionsForPolyGroups(const FRealtimeMeshBufferSetKey& BufferSetKey) const
{
	bool bShouldAutoCreateSections = true;

	FRealtimeMeshAccessor Accessor;
	Accessor.AddBufferSetTask<FRealtimeMeshBufferSetSimple>(BufferSetKey,
	[&bShouldAutoCreateSections](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetSimple& BufferSet)
	{
		bShouldAutoCreateSections = BufferSet.ShouldAutoCreateSectionsForPolyGroups(LockContext);
	});
	Accessor.Execute(GetMeshData());

	return bShouldAutoCreateSections;
}


#undef LOCTEXT_NAMESPACE

// Deprecated SectionGroup-named UFUNCTION shims

void URealtimeMeshSimple::CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete)
{
	CreateBufferSet(SectionGroupKey, MeshData, OnComplete);
}

FRealtimeMeshBufferSetKey URealtimeMeshSimple::CreateSectionGroupUnique(const FRealtimeMeshLODKey& LODKey, URealtimeMeshStreamSet* MeshData,
	const FRealtimeMeshManagedCompletionCallback& OnComplete)
{
	return CreateBufferSetUnique(LODKey, MeshData, OnComplete);
}

void URealtimeMeshSimple::UpdateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, URealtimeMeshStreamSet* MeshData,
	const FRealtimeMeshManagedCompletionCallback& OnComplete)
{
	UpdateBufferSet(SectionGroupKey, MeshData, OnComplete);
}
