// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMeshProxyShared.h"
#include "RealtimeMeshBufferSetProxy.h"
#include "Core/RealtimeMeshLODConfig.h"

namespace RealtimeMesh
{
	/**
	 * (buffer set, section) pair in a LOD's render lists, built once per batch by UpdateCachedState.
	 * Indices are into FRealtimeMeshLODProxy::BufferSets and ::Sections.
	 */
	struct FRealtimeMeshRenderEntry
	{
		int32 BufferSetIndex = INDEX_NONE;
		int32 SectionIndex = INDEX_NONE;
	};


	class REALTIMEMESHCOMPONENT_API FRealtimeMeshLODProxy : public TSharedFromThis<FRealtimeMeshLODProxy>
	{
	private:
		const FRealtimeMeshContextRef Context;
		const FRealtimeMeshLODKey Key;

		using FBufferSetMap = TMap<FRealtimeMeshBufferSetKey, uint32>;
		using FSectionMap = TMap<FRealtimeMeshSectionKey, uint32>;

		// What UpdateCachedState derives from the buffer sets and sections. Immutable once built, so a clone shares it,
		// and it is only built again when the slots or a draw mask change.
		struct FRenderLists
		{
			// Active section indices per buffer set.
			TMap<FRealtimeMeshBufferSetKey, TArray<int32>> ActiveSectionIndicesByBufferSet;
			// Every section index per buffer set, active or not.
			TMap<FRealtimeMeshBufferSetKey, TArray<int32>> SectionIndicesByBufferSet;
			// AllRenderEntries covers every rendering pair, for the editor path that forces everything through dynamic draw.
			TArray<FRealtimeMeshRenderEntry> AllRenderEntries;
			TArray<FRealtimeMeshRenderEntry> StaticRenderEntries;
			TArray<FRealtimeMeshRenderEntry> DynamicRenderEntries;
			// Pairs sharing a buffer set are contiguous so callers can emit one BVH per buffer set.
			TArray<FRealtimeMeshRenderEntry> RayTracingRenderEntries;
			// Buffer sets with at least one entry in RayTracingRenderEntries.
			TArray<int32> RayTracingBufferSetIndices;
			// Buffer sets with any active rendering (used by debug visualization).
			TArray<int32> ActiveBufferSetIndices;
		};

		// TCowPtr makes reads const-only; writes go through FindMutableBufferSet, which copies a shared slot.
		TArray<TCowPtr<FRealtimeMeshBufferSetProxy>> BufferSets;
		// Shared with clones until a slot is added or removed (MutableBufferSetMap copies it then).
		TSharedRef<FBufferSetMap> BufferSetMap;

		// Sections live on the LOD, not the buffer set, so several sections can share one buffer set.
		TArray<TCowPtr<FRealtimeMeshSectionProxy>> Sections;
		TSharedRef<FSectionMap> SectionMap;

		TSharedRef<const FRenderLists> RenderLists;

		FRealtimeMeshLODConfig Config;
		FRealtimeMeshDrawMask DrawMask;

		// Draft-only, not copied by Clone: children mutated this batch, so UpdateCachedState visits only these.
		TSet<int32> TouchedBufferSetIndices;
		TSet<int32> TouchedSectionIndices;

		// Draft-only, not copied by Clone: slots removed this batch. They stay in place so other indices
		// and the key maps stay valid until CompactPendingRemovals runs in UpdateCachedState.
		TSet<int32> PendingRemovedSectionIndices;
		TSet<int32> PendingRemovedBufferSetIndices;

		// Draft-only: slots were added or rebound, or the config changed, so the render lists are built again.
		bool bLayoutChanged = false;

	public:
		FRealtimeMeshLODProxy(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshLODKey& InKey);
		virtual ~FRealtimeMeshLODProxy();

		/** Shallow copy sharing every child, the key maps and the render lists with the source; starts with no touched or pending state. */
		TSharedRef<FRealtimeMeshLODProxy> Clone() const;

		const FRealtimeMeshLODKey& GetKey() const { return Key; }
		const FRealtimeMeshLODConfig& GetConfig() const { return Config; }
		FRealtimeMeshDrawMask GetDrawMask() const { return DrawMask; }
		float GetScreenSize() const { return Config.ScreenSize; }

		// Read-only; mutate through FindMutableBufferSet / FindMutableSection.
		FRealtimeMeshBufferSetProxyConstPtr GetBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey) const;

		// Copies the child first if it's shared with a published version, and marks it touched.
		// Returns a non-owning pointer.
		FRealtimeMeshBufferSetProxy* FindMutableBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey);
		FRealtimeMeshSectionProxy* FindMutableSection(const FRealtimeMeshSectionKey& SectionKey);

		// Returns the buffer set only if uniquely owned, for in-place GPU updates; never copies or marks
		// touched. nullptr if shared or absent.
		FRealtimeMeshBufferSetProxy* FindUniqueBufferSetForInPlace(const FRealtimeMeshBufferSetKey& BufferSetKey);

		FRealtimeMeshSectionProxyConstPtr GetSection(const FRealtimeMeshSectionKey& SectionKey) const;
		const TArray<TCowPtr<FRealtimeMeshSectionProxy>>& GetSections() const { return Sections; }
		const TArray<TCowPtr<FRealtimeMeshBufferSetProxy>>& GetBufferSets() const { return BufferSets; }
		const TArray<int32>* FindActiveSectionIndicesForBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey) const
		{
			return RenderLists->ActiveSectionIndicesByBufferSet.Find(BufferSetKey);
		}

		UE_DEPRECATED(5.8, "Use GetBufferSet.")
		FRealtimeMeshBufferSetProxyConstPtr GetSectionGroup(const FRealtimeMeshBufferSetKey& BufferSetKey) const { return GetBufferSet(BufferSetKey); }
		UE_DEPRECATED(5.8, "Use GetBufferSets.")
		const TArray<TCowPtr<FRealtimeMeshBufferSetProxy>>& GetSectionGroups() const { return GetBufferSets(); }
		UE_DEPRECATED(5.8, "Use FindActiveSectionIndicesForBufferSet.")
		const TArray<int32>* FindActiveSectionIndicesForGroup(const FRealtimeMeshBufferSetKey& BufferSetKey) const { return FindActiveSectionIndicesForBufferSet(BufferSetKey); }

		const TArray<FRealtimeMeshRenderEntry>& GetAllRenderEntries() const { return RenderLists->AllRenderEntries; }
		const TArray<FRealtimeMeshRenderEntry>& GetStaticRenderEntries() const { return RenderLists->StaticRenderEntries; }
		const TArray<FRealtimeMeshRenderEntry>& GetDynamicRenderEntries() const { return RenderLists->DynamicRenderEntries; }
		const TArray<FRealtimeMeshRenderEntry>& GetRayTracingRenderEntries() const { return RenderLists->RayTracingRenderEntries; }
		UE_DEPRECATED(5.8, "Unused by RMC. GetRayTracingRenderEntries has the same buffer sets, grouped.")
		const TArray<int32>& GetRayTracingBufferSetIndices() const { return RenderLists->RayTracingBufferSetIndices; }
		const TArray<int32>& GetActiveBufferSetIndices() const { return RenderLists->ActiveBufferSetIndices; }

		void UpdateConfig(const FRealtimeMeshLODConfig& NewConfig);

		void CreateBufferSetIfNotExists(const FRealtimeMeshBufferSetKey& BufferSetKey);
		void RemoveBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey);

		UE_DEPRECATED(5.8, "Use CreateBufferSetIfNotExists.")
		void CreateSectionGroupIfNotExists(const FRealtimeMeshBufferSetKey& BufferSetKey) { CreateBufferSetIfNotExists(BufferSetKey); }
		UE_DEPRECATED(5.8, "Use RemoveBufferSet.")
		void RemoveSectionGroup(const FRealtimeMeshBufferSetKey& BufferSetKey) { RemoveBufferSet(BufferSetKey); }

		// BufferSetIndex is the buffer set slot the section draws from; INDEX_NONE leaves it unbound.
		void CreateSectionIfNotExists(const FRealtimeMeshSectionKey& SectionKey, int32 BufferSetIndex = INDEX_NONE);
		void RemoveSection(const FRealtimeMeshSectionKey& SectionKey);

#if RHI_RAYTRACING
		UE_DEPRECATED(5.8, "Always null. Use the buffer sets' GetRayTracingGeometry.")
		FRayTracingGeometry* GetStaticRayTracingGeometry() const;
#endif

		void UpdateCachedState(FRHICommandListBase& RHICmdList);
		void Reset();

	protected:
		void RebuildBufferSetMap();
		void RebuildSectionMap();

		// The key maps for writing: a clone's are copied first.
		FBufferSetMap& MutableBufferSetMap();
		FSectionMap& MutableSectionMap();

		// Builds SectionIndicesByBufferSet into Lists, from the slots.
		void BuildSectionIndices(FRenderLists& Lists) const;
		// Builds ActiveSectionIndicesByBufferSet into Lists, from SectionIndicesByBufferSet and the section draw masks.
		void BuildActiveSectionIndices(FRenderLists& Lists) const;
		// Builds the render entry lists into Lists, from the draw masks.
		void BuildRenderEntries(FRenderLists& Lists) const;

		// Removes slots tombstoned this batch, remaps touched indices and rebuilds the key maps.
		// Runs first in UpdateCachedState.
		void CompactPendingRemovals();

		// Maps a buffer set slot index (from its key, often a name hash) to its BufferSets array index,
		// or INDEX_NONE. The two differ in general.
		int32 BufferSetSlotToArrayIndex(int32 SlotIndex) const
		{
			if (SlotIndex == INDEX_NONE) return INDEX_NONE;
			const uint32* ArrayIdx = BufferSetMap->Find(FRealtimeMeshBufferSetKey::Create(Key, SlotIndex));
			return ArrayIdx ? static_cast<int32>(*ArrayIdx) : INDEX_NONE;
		}
	};
}
