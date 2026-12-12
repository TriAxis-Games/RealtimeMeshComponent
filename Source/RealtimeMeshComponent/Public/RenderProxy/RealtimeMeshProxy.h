// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshComponentProxy.h"
#include "RealtimeMeshCore.h"
#include "RealtimeMeshProxyCommandBatch.h"
#include "RealtimeMeshProxyShared.h"
#include "HAL/ThreadSafeBool.h"
#include "Mesh/RealtimeMeshCardRepresentation.h"
#include "Mesh/RealtimeMeshDistanceField.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Mesh/RealtimeMeshNaniteResourcesInterface.h"

#include <atomic>


struct FRealtimeMeshDistanceField;
enum class ERealtimeMeshSectionDrawType : uint8;

namespace RealtimeMesh
{
	struct IRealtimeMeshNaniteMeshResourcesImplementation;

	static_assert(REALTIME_MESH_MAX_LODS <= FBitSet::BitsPerWord, "REALTIME_MESH_MAX_LODS must be less than or equal to FBitSet::BitsPerWord");
	using FRealtimeMeshLODMask = TBitArray<TFixedAllocator<1>>;


	/**
	 * One immutable-after-publish version of the mesh's render-thread state.
	 *
	 * Scene proxies hold a TSharedRef<const FRealtimeMeshProxy> and never see in-progress changes. Updates
	 * clone the latest version (TCowPtr copies children only along the touched path), apply a batch to the
	 * clone, run UpdateCachedState, and publish it (FRealtimeMesh::ApplyAndPublish_RenderThread). Each scene
	 * proxy then switches to the published version (FRealtimeMeshComponentSceneProxy::OfferVersion_RenderThread),
	 * or is recreated when it can't. Old versions live as long as something references them. const is what keeps
	 * scene proxies read-only.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshProxy : public TSharedFromThis<FRealtimeMeshProxy>
	{
	protected:
		const FRealtimeMeshContextRef Context;

		// Shared with later versions until written; writing a shared slot copies that node only.
		TFixedLODArray<TCowPtr<FRealtimeMeshLODProxy>> LODs;

		FRealtimeMeshDrawMask DrawMask;
		FRealtimeMeshLODMask ActiveLODMask;
		// Only for the deprecated GetScreenPercentageNextLODMask.
		FRealtimeMeshLODMask ScreenPercentageNextLODMask;
		FRealtimeMeshLODMask ActiveStaticLODMask;
		FRealtimeMeshLODMask ActiveDynamicLODMask;

		// Flat active-LOD lists built by UpdateCachedState so draw code doesn't walk masks.
		TArray<int32, TInlineAllocator<REALTIME_MESH_MAX_LODS>> ActiveLODIndices;
		TArray<int32, TInlineAllocator<REALTIME_MESH_MAX_LODS>> ActiveStaticLODIndices;
		TArray<int32, TInlineAllocator<REALTIME_MESH_MAX_LODS>> ActiveDynamicLODIndices;

		// Per-LOD screen-size ranges built by UpdateCachedState, indexed by LOD; default for LODs with no range.
		TArray<TRange<float>, TInlineAllocator<REALTIME_MESH_MAX_LODS>> ScreenSizeRanges;

		// Shared between versions; old scene proxies keep pinning the data they were built with.
		TSharedPtr<const FDistanceFieldVolumeData> DistanceField;
		TSharedPtr<const FCardRepresentationData> CardRepresentation;
		TSharedPtr<FRealtimeMeshNaniteResources> NaniteResources;

		// Draft-only: LODs touched during the current batch. Cleared by Clone and UpdateCachedState.
		TSet<int32> TouchedLODIndices;

		// 0 for the empty version a render proxy starts with; every Clone (so every publish) adds one.
		uint32 VersionNumber = 0;

		/* Whether this version carries Nanite resources, so the game thread can pick the scene proxy type.
		 * Written while the version is a draft and read from the game thread once published, hence atomic.
		 * Relaxed is enough: publishing happens under the mesh's proxy lock. */
		std::atomic<bool> bHasNaniteData = false;

#if UE_ENABLE_DEBUG_DRAWING
		// Not drawn: the scene proxy copies the collision view's shapes from the component's body setup.
		bool bHasCollisionData = false;

		ECollisionTraceFlag CollisionTraceFlag;
		FCollisionResponseContainer CollisionResponse;
		FKAggregateGeom CachedAggGeom;
#endif

	public:
		FRealtimeMeshProxy(const FRealtimeMeshContextRef& InContext);
		virtual ~FRealtimeMeshProxy();

		const FRealtimeMeshContextRef& GetContext() const { return Context; }

		/** This version's place in its render proxy's publish order: 0 for the initial empty version, then one more per publish. */
		uint32 GetVersionNumber() const { return VersionNumber; }

		/** Whether this is the empty version a render proxy starts with, before anything has been published. Nothing draws it. */
		bool IsInitialVersion() const { return VersionNumber == 0; }

		UE_DEPRECATED(5.8, "Unused, and wrong for scenes below the maximum feature level: use the scene's feature level.")
		ERHIFeatureLevel::Type GetRHIFeatureLevel() const;

		// Read accessors: usable through TSharedRef<const FRealtimeMeshProxy>.

		const FRealtimeMeshDrawMask& GetDrawMask() const { return DrawMask; }
		const FRealtimeMeshLODMask& GetActiveLODMask() const { return ActiveLODMask; }
		const FRealtimeMeshLODMask& GetActiveStaticLODMask() const { return ActiveStaticLODMask; }
		const FRealtimeMeshLODMask& GetActiveDynamicLODMask() const { return ActiveDynamicLODMask; }
		UE_DEPRECATED(5.8, "Unused: it is GetActiveLODMask reversed. Use GetActiveLODMask or GetActiveLODIndices.")
		const FRealtimeMeshLODMask& GetScreenPercentageNextLODMask() const { return ScreenPercentageNextLODMask; }

		int32 GetFirstLODIndex() const { return ActiveLODMask.Find(true); }
		int32 GetLastLODIndex() const { return ActiveLODMask.FindLast(true); }
		int8 GetNumLODs() const { return static_cast<int8>(LODs.Num()); }

		TArrayView<const int32> GetActiveLODIndices() const { return ActiveLODIndices; }
		TArrayView<const int32> GetActiveStaticLODIndices() const { return ActiveStaticLODIndices; }
		TArrayView<const int32> GetActiveDynamicLODIndices() const { return ActiveDynamicLODIndices; }

		FRealtimeMeshLODProxyConstPtr GetLOD(FRealtimeMeshLODKey LODKey) const;
		const TFixedLODArray<TCowPtr<FRealtimeMeshLODProxy>>& GetLODs() const { return LODs; }

		/** The screen sizes a LOD draws at: from the next active LOD's screen size up to its own (unbounded for the first active LOD). */
		TRange<float> GetScreenSizeRangeForLOD(const FRealtimeMeshLODKey& LODKey) const;

		/** A LOD's configured screen size: the largest it draws at. 0 for a LOD that doesn't exist. */
		float GetLODScreenSize(const FRealtimeMeshLODKey& LODKey) const;

		/**
		 * The LOD that draws bounds whose screen radius, squared and with the view's LOD scale applied, is
		 * ScreenRadiusSquared: the last active LOD whose screen size is larger than the bounds, else the first active
		 * LOD (it has no lower limit), as the static draw path picks among its batches. Only LODs at or after MinLOD,
		 * unless none of those is active. INDEX_NONE when no LOD draws.
		 */
		int32 GetLODForScreenRadiusSquared(float ScreenRadiusSquared, int32 MinLOD = 0) const;

		bool HasDistanceFieldData() const { return DistanceField.IsValid(); }
		const FDistanceFieldVolumeData* GetDistanceFieldData() const { return DistanceField.Get(); }

		bool HasCardRepresentation() const { return CardRepresentation.IsValid(); }
		const FCardRepresentationData* GetCardRepresentation() const { return CardRepresentation.Get(); }

		// _GT names the flag the game thread reads (bHasNaniteData), _RT the resources the render thread draws. Both
		// are read on the render thread too, and the flag is set there by the Nanite resource setters.
		bool HasNaniteResources_GT() const { return bHasNaniteData.load(std::memory_order_relaxed); }
		bool HasNaniteResources_RT() const { return NaniteResources.IsValid(); }
		TSharedPtr<FRealtimeMeshNaniteResources> GetNaniteResources() const { return NaniteResources; }

		// Mutators: only call on a draft that has not been published yet.

		// Set by the Nanite resource setters below; only needed to override them on a draft.
		void SetHasNaniteData_GT(bool bNewValue) { bHasNaniteData.store(bNewValue, std::memory_order_relaxed); }
		void SetNaniteResources_RT(FRealtimeMeshNaniteResourcesPtr&& InNaniteResources);
		// Shares an already-initialized instance; its deleter was installed when the shared instance was created.
		void SetNaniteResources_RT(const TSharedPtr<FRealtimeMeshNaniteResources>& InNaniteResources);
		void ClearNaniteResources_RT();

		void SetDistanceField(FRealtimeMeshDistanceField&& InDistanceField);
		// Shared-snapshot overload: avoids a game-thread deep copy on proxy recreate. The snapshot is not mutated.
		void SetDistanceField(const TSharedRef<const FRealtimeMeshDistanceField>& InDistanceField);
		void ClearDistanceFieldData() { DistanceField.Reset(); }

		void SetCardRepresentation(FRealtimeMeshCardRepresentation&& InCardRepresentation);
		// Shared-snapshot overload; see SetDistanceField above.
		void SetCardRepresentation(const TSharedRef<const FRealtimeMeshCardRepresentation>& InCardRepresentation);
		void ClearCardRepresentation() { CardRepresentation.Reset(); }

		/**
		 * Mutable LOD for the draft: copies the slot if still shared with a published version and marks
		 * it touched for UpdateCachedState. Non-owning pointer; draft-building only.
		 */
		FRealtimeMeshLODProxy* FindWorkspaceLOD(FRealtimeMeshLODKey LODKey);

		/**
		 * Render thread only. Returns the buffer set only if both it and its LOD are uniquely owned; nullptr
		 * means use clone+publish. Its GPU buffers can be overwritten in place only where CanUpdateStreamInPlace
		 * also finds the buffer held by nothing else (a copied buffer set shares them with older versions).
		 */
		FRealtimeMeshBufferSetProxy* FindUniqueBufferSetForInPlace(const FRealtimeMeshBufferSetKey& BufferSetKey);

		void AddLODIfNotExists(const FRealtimeMeshLODKey& LODKey);
		void RemoveLOD(const FRealtimeMeshLODKey& LODKey);

#if UE_ENABLE_DEBUG_DRAWING
		UE_DEPRECATED(5.8, "Nothing draws this data: the scene proxy takes the collision view's shapes from the component's body setup.")
		void SetCollisionRenderData(const FKAggregateGeom& InAggGeom, ECollisionTraceFlag InCollisionTraceFlag, const FCollisionResponseContainer& InCollisionResponse);
#endif

		/**
		 * Called once at the end of each batch: updates touched LODs, then rebuilds the aggregate masks
		 * and active-LOD lists from every LOD.
		 */
		void UpdateCachedState(FRHICommandListBase& RHICmdList);
		UE_DEPRECATED(5.8, "Renamed to UpdateCachedState.")
		void UpdatedCachedState(FRHICommandListBase& RHICmdList) { UpdateCachedState(RHICmdList); }
		void Reset();

		/** Shallow copy sharing every LOD with this version, with no touched LODs. Used to start a draft. */
		TSharedRef<FRealtimeMeshProxy> Clone() const;
	};
}
