// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshLODProxy.h"

#include "Data/RealtimeMeshShared.h"
#include "Core/RealtimeMeshLODConfig.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshSectionProxy.h"

namespace RealtimeMesh
{
	FRealtimeMeshLODProxy::FRealtimeMeshLODProxy(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshLODKey& InKey)
		: Context(InContext)
		  , Key(InKey)
		  , BufferSetMap(MakeShared<FBufferSetMap>())
		  , SectionMap(MakeShared<FSectionMap>())
		  , RenderLists(MakeShared<const FRenderLists>())
	{
	}

	FRealtimeMeshLODProxy::~FRealtimeMeshLODProxy()
	{
		check(IsInRenderingThread());
		Reset();
	}

	TSharedRef<FRealtimeMeshLODProxy> FRealtimeMeshLODProxy::Clone() const
	{
		const TSharedRef<FRealtimeMeshLODProxy> Cloned = Context->CreateLODProxy(Key);
		Cloned->Config = Config;
		Cloned->DrawMask = DrawMask;
		Cloned->BufferSets = BufferSets;
		Cloned->BufferSetMap = BufferSetMap;
		Cloned->Sections = Sections;
		Cloned->SectionMap = SectionMap;
		Cloned->RenderLists = RenderLists;
		return Cloned;
	}

	FRealtimeMeshLODProxy::FBufferSetMap& FRealtimeMeshLODProxy::MutableBufferSetMap()
	{
		if (!BufferSetMap.IsUnique())
		{
			BufferSetMap = MakeShared<FBufferSetMap>(*BufferSetMap);
		}
		return *BufferSetMap;
	}

	FRealtimeMeshLODProxy::FSectionMap& FRealtimeMeshLODProxy::MutableSectionMap()
	{
		if (!SectionMap.IsUnique())
		{
			SectionMap = MakeShared<FSectionMap>(*SectionMap);
		}
		return *SectionMap;
	}

	FRealtimeMeshBufferSetProxy* FRealtimeMeshLODProxy::FindMutableBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey)
	{
		const uint32* IndexPtr = BufferSetMap->Find(BufferSetKey);
		if (!IndexPtr)
		{
			return nullptr;
		}
		const int32 Index = static_cast<int32>(*IndexPtr);
		TCowPtr<FRealtimeMeshBufferSetProxy>& Slot = BufferSets[Index];
		const bool bWasShared = !Slot.IsUnique();
		FRealtimeMeshBufferSetProxy& BS = Slot.Write();
		if (bWasShared)
		{
			// Point the copy's section forwarders at this LOD.
			BS.SetParentLOD(StaticCastSharedRef<FRealtimeMeshLODProxy>(AsShared()));
		}
		TouchedBufferSetIndices.Add(Index);
		return &BS;
	}

	FRealtimeMeshBufferSetProxy* FRealtimeMeshLODProxy::FindUniqueBufferSetForInPlace(const FRealtimeMeshBufferSetKey& BufferSetKey)
	{
		const uint32* IndexPtr = BufferSetMap->Find(BufferSetKey);
		if (!IndexPtr)
		{
			return nullptr;
		}

		TCowPtr<FRealtimeMeshBufferSetProxy>& Slot = BufferSets[static_cast<int32>(*IndexPtr)];

		// Shared with a published snapshot: an in-place write would corrupt it.
		if (!Slot.IsUnique())
		{
			return nullptr;
		}

		// GetUniqueUnchecked, not Write(): a game-thread reference appearing after IsUnique() must not
		// trigger a copy-and-rebind. Not marked touched; in-place updates need no UpdateCachedState.
		return Slot.GetUniqueUnchecked();
	}

	FRealtimeMeshSectionProxy* FRealtimeMeshLODProxy::FindMutableSection(const FRealtimeMeshSectionKey& SectionKey)
	{
		const uint32* IndexPtr = SectionMap->Find(SectionKey);
		if (!IndexPtr)
		{
			return nullptr;
		}
		const int32 Index = static_cast<int32>(*IndexPtr);
		TCowPtr<FRealtimeMeshSectionProxy>& Slot = Sections[Index];
		FRealtimeMeshSectionProxy& Section = Slot.Write();
		TouchedSectionIndices.Add(Index);
		// Re-evaluate the owning buffer set. Cheap for config-only edits: the vertex factory is only
		// rebuilt when streams change, and the BLAS only when its build signature changes.
		const int32 BufferSetArrayIdx = BufferSetSlotToArrayIndex(Section.GetBufferSetIndex());
		if (BufferSetArrayIdx != INDEX_NONE)
		{
			TouchedBufferSetIndices.Add(BufferSetArrayIdx);
		}
		return &Section;
	}

	FRealtimeMeshBufferSetProxyConstPtr FRealtimeMeshLODProxy::GetBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey) const
	{
		check(BufferSetKey.IsPartOf(Key));

		if (const uint32* Index = BufferSetMap->Find(BufferSetKey))
		{
			return BufferSets[*Index].ToSharedPtrConst();
		}
		return FRealtimeMeshBufferSetProxyConstPtr();
	}

	FRealtimeMeshSectionProxyConstPtr FRealtimeMeshLODProxy::GetSection(const FRealtimeMeshSectionKey& SectionKey) const
	{
		if (const uint32* Index = SectionMap->Find(SectionKey))
		{
			return Sections[*Index].ToSharedPtrConst();
		}
		return FRealtimeMeshSectionProxyConstPtr();
	}

	void FRealtimeMeshLODProxy::UpdateConfig(const FRealtimeMeshLODConfig& NewConfig)
	{
		bLayoutChanged |= !(Config == NewConfig);
		Config = NewConfig;
	}

	void FRealtimeMeshLODProxy::CreateBufferSetIfNotExists(const FRealtimeMeshBufferSetKey& BufferSetKey)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshLODProxy::CreateBufferSetIfNotExists);

		check(BufferSetKey.IsPartOf(Key));

		if (!BufferSetMap->Contains(BufferSetKey))
		{
			const TSharedRef<FRealtimeMeshBufferSetProxy> NewSG = Context->CreateBufferSetProxy(BufferSetKey);
			NewSG->SetParentLOD(StaticCastSharedRef<FRealtimeMeshLODProxy>(AsShared()));
			const int32 BufferSetArrayIdx = BufferSets.Add(TCowPtr<FRealtimeMeshBufferSetProxy>(NewSG));
			MutableBufferSetMap().Add(BufferSetKey, BufferSetArrayIdx);
			TouchedBufferSetIndices.Add(BufferSetArrayIdx);
			bLayoutChanged = true;
		}
	}

	void FRealtimeMeshLODProxy::RemoveBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshLODProxy::RemoveBufferSet);

		check(BufferSetKey.IsPartOf(Key));

		// Tombstone now, compact in UpdateCachedState (CompactPendingRemovals) so other indices stay valid.
		if (const uint32* IndexPtr = BufferSetMap->Find(BufferSetKey))
		{
			PendingRemovedBufferSetIndices.Add(static_cast<int32>(*IndexPtr));
			MutableBufferSetMap().Remove(BufferSetKey);
		}

		// Also drop sections bound to it. Match on the current binding, not the key: sections can be rebound.
		for (int32 Index = 0; Index < Sections.Num(); ++Index)
		{
			if (PendingRemovedSectionIndices.Contains(Index))
			{
				continue;
			}
			if (Sections[Index]->GetBufferSetIndex() == BufferSetKey.Index())
			{
				MutableSectionMap().Remove(Sections[Index]->GetKey());
				PendingRemovedSectionIndices.Add(Index);
			}
		}
	}

	void FRealtimeMeshLODProxy::CreateSectionIfNotExists(const FRealtimeMeshSectionKey& SectionKey, int32 BufferSetIndex)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshLODProxy::CreateSectionIfNotExists);

		check(SectionKey.LOD() == Key);

		int32 SectionIndex = INDEX_NONE;
		bLayoutChanged = true;
		if (!SectionMap->Contains(SectionKey))
		{
			const TSharedRef<FRealtimeMeshSectionProxy> NewSection = Context->CreateSectionProxy(SectionKey);
			if (BufferSetIndex != INDEX_NONE)
			{
				NewSection->SetBufferSetIndex(BufferSetIndex);
			}
			SectionIndex = Sections.Add(TCowPtr<FRealtimeMeshSectionProxy>(NewSection));
			MutableSectionMap().Add(SectionKey, SectionIndex);
		}
		else
		{
			SectionIndex = (*SectionMap)[SectionKey];
			FRealtimeMeshSectionProxy& Section = Sections[SectionIndex].Write();
			// The buffer set it leaves loses it from its active sections.
			const int32 PreviousBufferSetArrayIdx = BufferSetSlotToArrayIndex(Section.GetBufferSetIndex());
			if (PreviousBufferSetArrayIdx != INDEX_NONE)
			{
				TouchedBufferSetIndices.Add(PreviousBufferSetArrayIdx);
			}
			Section.Reset();
			if (BufferSetIndex != INDEX_NONE)
			{
				Section.SetBufferSetIndex(BufferSetIndex);
			}
		}
		TouchedSectionIndices.Add(SectionIndex);
		// The buffer set's active sections changed. BufferSetIndex is a slot index; touched sets use array indices.
		const int32 BufferSetArrayIdx = BufferSetSlotToArrayIndex(BufferSetIndex);
		if (BufferSetArrayIdx != INDEX_NONE)
		{
			TouchedBufferSetIndices.Add(BufferSetArrayIdx);
		}
	}

	void FRealtimeMeshLODProxy::RemoveSection(const FRealtimeMeshSectionKey& SectionKey)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshLODProxy::RemoveSection);

		const uint32* IndexPtr = SectionMap->Find(SectionKey);
		if (!IndexPtr)
		{
			return;
		}
		const int32 SectionIndex = static_cast<int32>(*IndexPtr);

		if (Sections.IsValidIndex(SectionIndex))
		{
			const int32 BufferSetArrayIdx = BufferSetSlotToArrayIndex(Sections[SectionIndex]->GetBufferSetIndex());
			if (BufferSetArrayIdx != INDEX_NONE)
			{
				TouchedBufferSetIndices.Add(BufferSetArrayIdx);
			}
		}

		// Tombstone now, compact in UpdateCachedState (CompactPendingRemovals).
		MutableSectionMap().Remove(SectionKey);
		PendingRemovedSectionIndices.Add(SectionIndex);
	}

#if RHI_RAYTRACING
	FRayTracingGeometry* FRealtimeMeshLODProxy::GetStaticRayTracingGeometry() const
	{
		return nullptr;
	}
#endif

	void FRealtimeMeshLODProxy::UpdateCachedState(FRHICommandListBase& RHICmdList)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshLODProxy::UpdateCachedState);

		// The render lists are built again only when the slots or a draw mask changed; a change to one buffer set's
		// streams or a section's material leaves them as they are, so a publish costs O(touched), not O(slots).
		bool bRebuildLists = bLayoutChanged || PendingRemovedBufferSetIndices.Num() > 0 || PendingRemovedSectionIndices.Num() > 0;
		CompactPendingRemovals();

		// Only touched children can have been rebound or reset this batch. A rebound section's new buffer set gains it.
		for (const int32 SectionIndex : TouchedSectionIndices)
		{
			if (Sections.IsValidIndex(SectionIndex) && Sections[SectionIndex]->HasLayoutChanged())
			{
				bRebuildLists = true;
				const int32 BufferSetArrayIdx = BufferSetSlotToArrayIndex(Sections[SectionIndex]->GetBufferSetIndex());
				if (BufferSetArrayIdx != INDEX_NONE)
				{
					TouchedBufferSetIndices.Add(BufferSetArrayIdx);
				}
			}
		}
		for (const int32 BSIndex : TouchedBufferSetIndices)
		{
			bRebuildLists |= BufferSets.IsValidIndex(BSIndex) && BufferSets[BSIndex]->HasLayoutChanged();
		}

		TSharedPtr<FRenderLists> NewLists;
		if (bRebuildLists)
		{
			NewLists = MakeShared<FRenderLists>();
			BuildSectionIndices(*NewLists);
		}
		const FRenderLists& SectionLists = NewLists.IsValid() ? *NewLists : *RenderLists;
		auto StartNewLists = [this, &NewLists]()
		{
			if (!NewLists.IsValid())
			{
				NewLists = MakeShared<FRenderLists>();
				NewLists->SectionIndicesByBufferSet = RenderLists->SectionIndicesByBufferSet;
				NewLists->ActiveSectionIndicesByBufferSet = RenderLists->ActiveSectionIndicesByBufferSet;
			}
		};

		// Step 1: update touched buffer sets. One touched only via FindMutableSection is copied for the
		// first time here, and BufferSet::Clone leaves ParentLOD null, so wire it to this LOD.
		for (const int32 BSIndex : TouchedBufferSetIndices)
		{
			if (!BufferSets.IsValidIndex(BSIndex))
			{
				continue;
			}
			TCowPtr<FRealtimeMeshBufferSetProxy>& Slot = BufferSets[BSIndex];
			const bool bWasShared = !Slot.IsUnique();
			FRealtimeMeshBufferSetProxy& BS = Slot.Write();
			if (bWasShared)
			{
				BS.SetParentLOD(StaticCastSharedRef<FRealtimeMeshLODProxy>(AsShared()));
			}
			BS.UpdateCachedState(RHICmdList);
		}

		// Step 2: update touched sections plus every section of a touched buffer set (a vertex factory
		// reinit can change which stream ranges are valid).
		TSet<int32> EffectivelyTouchedSections = TouchedSectionIndices;
		for (const int32 BSIndex : TouchedBufferSetIndices)
		{
			if (BufferSets.IsValidIndex(BSIndex))
			{
				if (const TArray<int32>* BucketSections = SectionLists.SectionIndicesByBufferSet.Find(BufferSets[BSIndex]->GetKey()))
				{
					EffectivelyTouchedSections.Append(*BucketSections);
				}
			}
		}
		bool bSectionMasksChanged = false;
		for (const int32 SectionIndex : EffectivelyTouchedSections)
		{
			if (!Sections.IsValidIndex(SectionIndex))
			{
				continue;
			}
			FRealtimeMeshSectionProxy& Section = Sections[SectionIndex].Write();
			const int32 BufferSetArrayIdx = BufferSetSlotToArrayIndex(Section.GetBufferSetIndex());
			if (BufferSetArrayIdx == INDEX_NONE)
			{
				continue;
			}
			const FRealtimeMeshDrawMask MaskBefore = Section.GetDrawMask();
			Section.UpdateCachedState(BufferSets[BufferSetArrayIdx].Read());
			bSectionMasksChanged |= Section.GetDrawMask() != MaskBefore;
		}

		// Step 3: which sections of each buffer set render, now that the touched sections have their draw masks.
		if (bRebuildLists || bSectionMasksChanged)
		{
			StartNewLists();
			BuildActiveSectionIndices(*NewLists);
			bRebuildLists = true;
		}
		const FRenderLists& ActiveLists = NewLists.IsValid() ? *NewLists : *RenderLists;

		// Step 4: touched buffer sets refresh their draw mask and ray-tracing geometry from their active sections.
		bool bBufferSetMasksChanged = false;
		for (const int32 BSIndex : TouchedBufferSetIndices)
		{
			if (!BufferSets.IsValidIndex(BSIndex))
			{
				continue;
			}
			FRealtimeMeshBufferSetProxy& BufferSet = BufferSets[BSIndex].Write();
			const TArray<int32>* Bucket = ActiveLists.ActiveSectionIndicesByBufferSet.Find(BufferSet.GetKey());
			static const TArray<int32> EmptyBucket;
			const FRealtimeMeshDrawMask MaskBefore = BufferSet.GetDrawMask();
			BufferSet.SetDrawMaskFromActiveSections(RHICmdList, Bucket ? *Bucket : EmptyBucket, Sections);
			bBufferSetMasksChanged |= BufferSet.GetDrawMask() != MaskBefore;
		}
		bRebuildLists |= bBufferSetMasksChanged;

		if (bRebuildLists)
		{
			// Step 4b: aggregate every buffer set's draw mask into the LOD's.
			DrawMask = FRealtimeMeshDrawMask();
			if (Config.bIsVisible && Config.ScreenSize >= 0)
			{
				for (const TCowPtr<FRealtimeMeshBufferSetProxy>& BufferSetSlot : BufferSets)
				{
					DrawMask |= BufferSetSlot->GetDrawMask();
				}
			}

			// Step 5: build the flat render lists.
			StartNewLists();
			BuildRenderEntries(*NewLists);
			RenderLists = NewLists.ToSharedRef();
		}

		TouchedBufferSetIndices.Reset();
		TouchedSectionIndices.Reset();
		bLayoutChanged = false;
	}

	void FRealtimeMeshLODProxy::BuildSectionIndices(FRenderLists& Lists) const
	{
		Lists.SectionIndicesByBufferSet.Reset();
		for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
		{
			const FRealtimeMeshBufferSetKey BufferSetKey = FRealtimeMeshBufferSetKey::Create(Key, Sections[SectionIndex]->GetBufferSetIndex());
			if (BufferSetMap->Contains(BufferSetKey))
			{
				Lists.SectionIndicesByBufferSet.FindOrAdd(BufferSetKey).Add(SectionIndex);
			}
		}
	}

	void FRealtimeMeshLODProxy::BuildActiveSectionIndices(FRenderLists& Lists) const
	{
		Lists.ActiveSectionIndicesByBufferSet.Reset();
		for (const TPair<FRealtimeMeshBufferSetKey, TArray<int32>>& Bucket : Lists.SectionIndicesByBufferSet)
		{
			for (const int32 SectionIndex : Bucket.Value)
			{
				if (Sections[SectionIndex]->GetDrawMask().ShouldRender())
				{
					Lists.ActiveSectionIndicesByBufferSet.FindOrAdd(Bucket.Key).Add(SectionIndex);
				}
			}
		}
	}

	void FRealtimeMeshLODProxy::BuildRenderEntries(FRenderLists& Lists) const
	{
		Lists.AllRenderEntries.Reset();
		Lists.StaticRenderEntries.Reset();
		Lists.DynamicRenderEntries.Reset();
		Lists.RayTracingRenderEntries.Reset();
		Lists.RayTracingBufferSetIndices.Reset();
		Lists.ActiveBufferSetIndices.Reset();

		for (int32 BufferSetIndex = 0; BufferSetIndex < BufferSets.Num(); ++BufferSetIndex)
		{
			const TCowPtr<FRealtimeMeshBufferSetProxy>& BufferSet = BufferSets[BufferSetIndex];
			const FRealtimeMeshDrawMask BufferSetMask = BufferSet->GetDrawMask();
			if (!BufferSetMask.ShouldRender())
			{
				continue;
			}

			const TArray<int32>* SectionIndices = Lists.ActiveSectionIndicesByBufferSet.Find(BufferSet->GetKey());
			if (!SectionIndices || SectionIndices->Num() == 0)
			{
				continue;
			}

			Lists.ActiveBufferSetIndices.Add(BufferSetIndex);

			const bool bRendersStatic = BufferSetMask.DrawsStaticBatches();
			const bool bRendersDynamic = BufferSetMask.DrawsDynamicBatches();
			const bool bRendersRayTracing = BufferSetMask.ShouldRenderInRayTracing();

			bool bRayTracingRecorded = false;
			for (int32 SectionIndex : *SectionIndices)
			{
				const FRealtimeMeshRenderEntry Entry{ BufferSetIndex, SectionIndex };
				Lists.AllRenderEntries.Add(Entry);
				if (bRendersStatic)
				{
					Lists.StaticRenderEntries.Add(Entry);
				}
				if (bRendersDynamic)
				{
					Lists.DynamicRenderEntries.Add(Entry);
				}
				if (bRendersRayTracing && Sections[SectionIndex]->GetDrawMask().ShouldRenderMainPass())
				{
					Lists.RayTracingRenderEntries.Add(Entry);
					if (!bRayTracingRecorded)
					{
						Lists.RayTracingBufferSetIndices.Add(BufferSetIndex);
						bRayTracingRecorded = true;
					}
				}
			}
		}
	}

	void FRealtimeMeshLODProxy::RebuildBufferSetMap()
	{
		BufferSetMap = MakeShared<FBufferSetMap>();
		BufferSetMap->Reserve(BufferSets.Num());
		for (auto It = BufferSets.CreateIterator(); It; ++It)
		{
			BufferSetMap->Add(It->Get()->GetKey(), It.GetIndex());
		}
	}

	void FRealtimeMeshLODProxy::RebuildSectionMap()
	{
		SectionMap = MakeShared<FSectionMap>();
		SectionMap->Reserve(Sections.Num());
		for (auto It = Sections.CreateIterator(); It; ++It)
		{
			SectionMap->Add(It->Get()->GetKey(), It.GetIndex());
		}
	}

	namespace
	{
		// Stable compaction of tombstoned slots; remaps the touched indices and calls RebuildMap only if
		// anything was removed.
		template <typename ElementType, typename RebuildMapFuncType>
		void CompactTombstonedSlots(TArray<ElementType>& Slots, TSet<int32>& PendingRemovedIndices,
			TSet<int32>& TouchedIndices, RebuildMapFuncType&& RebuildMap)
		{
			if (PendingRemovedIndices.Num() == 0)
			{
				return;
			}

			TArray<int32> OldToNew;
			OldToNew.SetNumUninitialized(Slots.Num());
			int32 WriteIndex = 0;
			for (int32 ReadIndex = 0; ReadIndex < Slots.Num(); ++ReadIndex)
			{
				if (PendingRemovedIndices.Contains(ReadIndex))
				{
					OldToNew[ReadIndex] = INDEX_NONE;
					continue;
				}
				OldToNew[ReadIndex] = WriteIndex;
				if (WriteIndex != ReadIndex)
				{
					Slots[WriteIndex] = MoveTemp(Slots[ReadIndex]);
				}
				++WriteIndex;
			}
			Slots.SetNum(WriteIndex);

			TSet<int32> Remapped;
			Remapped.Reserve(TouchedIndices.Num());
			for (const int32 OldIndex : TouchedIndices)
			{
				if (OldToNew.IsValidIndex(OldIndex) && OldToNew[OldIndex] != INDEX_NONE)
				{
					Remapped.Add(OldToNew[OldIndex]);
				}
			}
			TouchedIndices = MoveTemp(Remapped);

			RebuildMap();
			PendingRemovedIndices.Reset();
		}
	}

	void FRealtimeMeshLODProxy::CompactPendingRemovals()
	{
		CompactTombstonedSlots(BufferSets, PendingRemovedBufferSetIndices, TouchedBufferSetIndices,
			[this]() { RebuildBufferSetMap(); });

		// Sections store buffer set slot indices, not array indices, so the pass above doesn't affect them.
		CompactTombstonedSlots(Sections, PendingRemovedSectionIndices, TouchedSectionIndices,
			[this]() { RebuildSectionMap(); });
	}

	void FRealtimeMeshLODProxy::Reset()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRealtimeMeshLODProxy::Reset);

		// No per-section Reset: destruction releases their state, and Reset would force a needless copy
		// of sections shared with a snapshot.
		Sections.Empty();
		SectionMap = MakeShared<FSectionMap>();
		RenderLists = MakeShared<const FRenderLists>();
		TouchedBufferSetIndices.Reset();
		TouchedSectionIndices.Reset();
		PendingRemovedSectionIndices.Reset();
		PendingRemovedBufferSetIndices.Reset();
		bLayoutChanged = false;

		BufferSets.Empty();
		BufferSetMap = MakeShared<FBufferSetMap>();

		Config = FRealtimeMeshLODConfig();
		DrawMask = FRealtimeMeshDrawMask();
	}
}
