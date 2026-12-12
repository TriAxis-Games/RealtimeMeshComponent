// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "Core/RealtimeMeshEngineCompat.h"
#include "Rendering/NaniteResources.h"
#include "Rendering/NaniteStreamingManager.h"
#include "RealtimeMeshComponentModule.h"

// Standard library last: on MSVC, <atomic> before the engine's platform headers breaks
// FWindowsPlatformAtomics ("'_InterlockedIncrement': is not a member of 'FWindowsPlatformAtomics'").
#include <atomic>

// FRealtimeMeshNaniteResources: the runtime Nanite resource, in three build tiers with an identical
// public API (Create / CreateFromCopy / Clone / Consume / HasValidData / GetBounds / InitResources /
// ReleaseResources / ClearRuntimeState / GetNaniteProvider).
//
//   Tier A (RMC_NANITE_ENGINE_PROVIDER):  provider fork. Subclass ::Nanite::FResourcesProvider, own
//                                         the provision arrays, serve pages via UploadPageBytesForProvider.
//   Tier B (RMC_NANITE_AVAILABLE only):   stock engine. Wrap a real ::Nanite::FResources; streaming pages
//                                         become in-memory bulk data served by the stock streaming path,
//                                         which only works in editor builds (RMC_NANITE_IN_MEMORY_STREAMING).
//   Tier C (neither):                     unavailable. Stubs; Create* return null with a one-time warning.

// Whether streaming pages can be served from memory. The provider fork serves them itself. A stock
// engine reads in-memory bulk data only in editor builds; elsewhere every streaming page request is an
// IoDispatcher read keyed by the bulk data's chunk id, which in-memory bulk data doesn't have, so the
// pages never arrive. Without it, Nanite resources must be built fully resident.
#define RMC_NANITE_IN_MEMORY_STREAMING (RMC_NANITE_ENGINE_PROVIDER || WITH_EDITOR)

namespace RealtimeMesh
{
	struct FRealtimeMeshNaniteResources;

	struct FRealtimeMeshNaniteResourcesDeleter
	{
		void operator()(FRealtimeMeshNaniteResources* Resources) const
		{
			Destroy(Resources);
		}

		static void Destroy(FRealtimeMeshNaniteResources* Resources);
	};

	using FRealtimeMeshNaniteResourcesPtr = TUniquePtr<FRealtimeMeshNaniteResources, FRealtimeMeshNaniteResourcesDeleter>;

	// The one visible seam between tiers. Identity fields (RuntimeResourceID, HierarchyOffset, NumClusters, ...)
	// are accessed identically under both aliases; only array access differs (getters on the fork base vs
	// fields on stock FResources).
#if RMC_NANITE_ENGINE_PROVIDER
	using FRealtimeMeshNaniteEngineResources = ::Nanite::FResourcesProvider;
#else
	using FRealtimeMeshNaniteEngineResources = ::Nanite::FResources;
#endif

#if RMC_NANITE_AVAILABLE
	// The streaming-manager registration both resource tiers share: the checks before registering, the
	// registered flag, and the reset of the engine resource's runtime identity. Each tier passes its own
	// engine call. InitResources and ReleaseResources have the engine's enqueue-to-render-thread contract.
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshNaniteRegistration
	{
		FRealtimeMeshNaniteRegistration() = default;
		// Starts unregistered. Copying a registered instance is a lifetime bug: the copy would duplicate the
		// engine identity without a registration.
		FRealtimeMeshNaniteRegistration(const FRealtimeMeshNaniteRegistration& Other);
		FRealtimeMeshNaniteRegistration& operator=(const FRealtimeMeshNaniteRegistration&) = delete;

		bool IsRegistered() const { return bIsInitialized.load(std::memory_order_relaxed); }

		// Registers through Register unless already registered; logs and skips data that can't be registered.
		void Init(const FRealtimeMeshNaniteEngineResources& Resources, const UObject* OwningMesh, bool bHasValidData, bool bHasHierarchyNodes,
			TFunctionRef<void()> Register);

		// Unregisters through Unregister and returns its result; false when not registered.
		bool Release(const FRealtimeMeshNaniteEngineResources& Resources, TFunctionRef<bool()> Unregister);

		// Resets the runtime identity the engine assigns at registration, so a copied resource never carries
		// a live RuntimeResourceID into InitResources. Ensure-fails, changing nothing, while registered.
		void ClearRuntimeState(FRealtimeMeshNaniteEngineResources& Resources) const;

	private:
		// Written on the game thread (Init), read by the deleter's Release on whichever thread drops the last
		// shared reference (game or render). Relaxed: it only gates whether Release runs, with no
		// happens-before dependency.
		std::atomic<bool> bIsInitialized{false};

#if !UE_BUILD_SHIPPING
		// Owner name for the Release log line, which has no owner parameter.
		FString AuditOwnerName;
#endif
	};
#endif


#if RMC_NANITE_ENGINE_PROVIDER
	// Tier A: provider fork.
	// Inherits FResourcesProvider directly to avoid carrying FResources' bulk data and editor DDC machinery.
	// RMC owns the provision arrays (Own*) and serves streaming pages from a plain TArray<uint8>.
	struct FRealtimeMeshNaniteResources : public ::Nanite::FResourcesProvider
	{
		friend struct FRealtimeMeshNaniteResourcesDeleter;
	private:
		TArray<uint8>							OwnRootData;
		// Concatenated streaming pages, each starting with its FFixupChunk. Indexed by PageStreamingStates[i]
		// BulkOffset/BulkSize; BulkSize - PageSize == FixupChunkSize.
		TArray<uint8>							OwnStreamingPagesData;
		TArray<::Nanite::FPackedHierarchyNode>	OwnHierarchyNodes;
		TArray<uint32>							OwnHierarchyRootOffsets;
		TArray<::Nanite::FPageStreamingState>	OwnPageStreamingStates;
		TArray<uint16>							OwnPageDependencies;
		TArray<::Nanite::FPageRangeKey>			OwnPageRangeLookup;
		TArray<FMatrix3x4>						OwnAssemblyTransforms;
		TArray<uint32>							OwnAssemblyBoneAttachmentData;
		TArray<uint16>							OwnImposterAtlas;

		FBoxSphereBounds3f Bounds;
		FRealtimeMeshNaniteRegistration Registration;


		FRealtimeMeshNaniteResources(::Nanite::FResources&& InResources, TArray<uint8>&& InStreamingPagesData, const FBoxSphereBounds3f& InBounds)
			: OwnRootData(MoveTemp(InResources.RootData))
			, OwnStreamingPagesData(MoveTemp(InStreamingPagesData))
			, OwnHierarchyNodes(MoveTemp(InResources.HierarchyNodes))
			, OwnHierarchyRootOffsets(MoveTemp(InResources.HierarchyRootOffsets))
			, OwnPageStreamingStates(MoveTemp(InResources.PageStreamingStates))
			, OwnPageDependencies(MoveTemp(InResources.PageDependencies))
			, OwnPageRangeLookup(MoveTemp(InResources.PageRangeLookup))
			, OwnAssemblyTransforms(MoveTemp(InResources.AssemblyTransforms))
			, OwnAssemblyBoneAttachmentData(MoveTemp(InResources.AssemblyBoneAttachmentData))
			, OwnImposterAtlas(MoveTemp(InResources.ImposterAtlas))
			, Bounds(InBounds)
		{
			NumRootPages		= InResources.NumRootPages;
			NumClusters			= InResources.NumClusters;
			ResourceFlags		= InResources.ResourceFlags;
			MeshBounds			= InResources.MeshBounds;
			NumInputTriangles	= InResources.NumInputTriangles;
			NumInputVertices	= InResources.NumInputVertices;
			PositionPrecision	= InResources.PositionPrecision;
			NormalPrecision		= InResources.NormalPrecision;
			TangentPrecision	= InResources.TangentPrecision;
			VoxelMaterialsMask	= InResources.VoxelMaterialsMask;
			ClearRuntimeState();
		}
		FRealtimeMeshNaniteResources(const FRealtimeMeshNaniteResources& Other)
			: OwnRootData(Other.OwnRootData)
			, OwnStreamingPagesData(Other.OwnStreamingPagesData)
			, OwnHierarchyNodes(Other.OwnHierarchyNodes)
			, OwnHierarchyRootOffsets(Other.OwnHierarchyRootOffsets)
			, OwnPageStreamingStates(Other.OwnPageStreamingStates)
			, OwnPageDependencies(Other.OwnPageDependencies)
			, OwnPageRangeLookup(Other.OwnPageRangeLookup)
			, OwnAssemblyTransforms(Other.OwnAssemblyTransforms)
			, OwnAssemblyBoneAttachmentData(Other.OwnAssemblyBoneAttachmentData)
			, OwnImposterAtlas(Other.OwnImposterAtlas)
			, Bounds(Other.Bounds)
			, Registration(Other.Registration)
		{
			NumRootPages		= Other.NumRootPages;
			NumClusters			= Other.NumClusters;
			ResourceFlags		= Other.ResourceFlags;
			MeshBounds			= Other.MeshBounds;
			NumInputTriangles	= Other.NumInputTriangles;
			NumInputVertices	= Other.NumInputVertices;
			PositionPrecision	= Other.PositionPrecision;
			NormalPrecision		= Other.NormalPrecision;
			TangentPrecision	= Other.TangentPrecision;
			VoxelMaterialsMask	= Other.VoxelMaterialsMask;
			ClearRuntimeState();
		}
		FRealtimeMeshNaniteResources(FRealtimeMeshNaniteResources&& Other)
			: OwnRootData(MoveTemp(Other.OwnRootData))
			, OwnStreamingPagesData(MoveTemp(Other.OwnStreamingPagesData))
			, OwnHierarchyNodes(MoveTemp(Other.OwnHierarchyNodes))
			, OwnHierarchyRootOffsets(MoveTemp(Other.OwnHierarchyRootOffsets))
			, OwnPageStreamingStates(MoveTemp(Other.OwnPageStreamingStates))
			, OwnPageDependencies(MoveTemp(Other.OwnPageDependencies))
			, OwnPageRangeLookup(MoveTemp(Other.OwnPageRangeLookup))
			, OwnAssemblyTransforms(MoveTemp(Other.OwnAssemblyTransforms))
			, OwnAssemblyBoneAttachmentData(MoveTemp(Other.OwnAssemblyBoneAttachmentData))
			, OwnImposterAtlas(MoveTemp(Other.OwnImposterAtlas))
			, Bounds(Other.Bounds)
			, Registration(Other.Registration)
		{
			NumRootPages		= Other.NumRootPages;
			NumClusters			= Other.NumClusters;
			ResourceFlags		= Other.ResourceFlags;
			MeshBounds			= Other.MeshBounds;
			NumInputTriangles	= Other.NumInputTriangles;
			NumInputVertices	= Other.NumInputVertices;
			PositionPrecision	= Other.PositionPrecision;
			NormalPrecision		= Other.NormalPrecision;
			TangentPrecision	= Other.TangentPrecision;
			VoxelMaterialsMask	= Other.VoxelMaterialsMask;
			ClearRuntimeState();
		}

	public:
		// Const views into RMC-owned storage. The engine patches hierarchy fixups into upload staging, never
		// back into this memory, so one immutable payload can safely back many registrations.
		virtual TConstArrayView<uint8>							GetRootData() const override					{ return OwnRootData; }
		virtual TConstArrayView<::Nanite::FPackedHierarchyNode>	GetHierarchyNodes() const override				{ return OwnHierarchyNodes; }
		virtual TConstArrayView<uint32>							GetHierarchyRootOffsets() const override		{ return OwnHierarchyRootOffsets; }
		virtual TConstArrayView<::Nanite::FPageStreamingState>	GetPageStreamingStates() const override			{ return OwnPageStreamingStates; }
		virtual TConstArrayView<uint16>							GetPageDependencies() const override			{ return OwnPageDependencies; }
		virtual TConstArrayView<::Nanite::FPageRangeKey>		GetPageRangeLookup() const override				{ return OwnPageRangeLookup; }
		virtual TConstArrayView<FMatrix3x4>						GetAssemblyTransforms() const override			{ return OwnAssemblyTransforms; }
		virtual TConstArrayView<uint32>							GetAssemblyBoneAttachmentData() const override	{ return OwnAssemblyBoneAttachmentData; }
		virtual TConstArrayView<uint16>							GetImposterAtlas() const override				{ return OwnImposterAtlas; }

		// Streaming hooks. Pages are always resident, so RequestPage is always Available; InstallPage uploads
		// the bytes after the fixup chunk through the same transcode path cooked meshes use.
		virtual ::Nanite::EStreamingPageRequestResult RequestPage(::Nanite::FStreamingHookContext, const ::Nanite::FPageKey&, uint32) override
		{
			return ::Nanite::EStreamingPageRequestResult::Available;
		}

		virtual const ::Nanite::FFixupChunk* GetPageFixupChunk(::Nanite::FStreamingHookContext, const ::Nanite::FPageKey& Key) override
		{
			const ::Nanite::FPageStreamingState& State = OwnPageStreamingStates[Key.PageIndex];
			return reinterpret_cast<const ::Nanite::FFixupChunk*>(OwnStreamingPagesData.GetData() + State.BulkOffset);
		}

		virtual void InstallPage(::Nanite::FStreamingHookContext, const ::Nanite::FPageKey& Key, const ::Nanite::FStreamingPageProduceTarget& Target) override
		{
			const ::Nanite::FPageStreamingState& State = OwnPageStreamingStates[Key.PageIndex];
			const uint32 FixupChunkSize = State.BulkSize - State.PageSize;
			const uint8* SrcDataBytes = OwnStreamingPagesData.GetData() + State.BulkOffset + FixupChunkSize;
			::Nanite::GStreamingManager.UploadPageBytesForProvider(*this, Key, Target, SrcDataBytes, State.PageSize);
		}

		virtual void OnPageSkipped(::Nanite::FStreamingHookContext, const ::Nanite::FPageKey&) override {}

	public:
		FRealtimeMeshNaniteResources()
		{
			ClearRuntimeState();
		}

		FRealtimeMeshNaniteResources& operator=(const FRealtimeMeshNaniteResources&) = delete;
		FRealtimeMeshNaniteResources& operator=(FRealtimeMeshNaniteResources&&) = delete;

		static FRealtimeMeshNaniteResourcesPtr Create(::Nanite::FResources&& InResources, TArray<uint8>&& InStreamingPagesData, const FBoxSphereBounds3f& InBounds)
		{
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(MoveTemp(InResources), MoveTemp(InStreamingPagesData), InBounds));
		}

		// For callers holding an ::Nanite::FResources with pages in StreamablePages (e.g. prebuilt-data import).
		// Bulk data must already be loaded; it's copied into a plain TArray.
		static FRealtimeMeshNaniteResourcesPtr CreateFromCopy(const ::Nanite::FResources& InResources, const FBoxSphereBounds3f& InBounds)
		{
			::Nanite::FResources ResourcesCopy = InResources;
			TArray<uint8> StreamingPagesData;
			::Nanite::FResources& MutableSource = const_cast<::Nanite::FResources&>(InResources);
			if (MutableSource.StreamablePages.GetBulkDataSize() > 0 && MutableSource.StreamablePages.IsBulkDataLoaded())
			{
				const int64 NumBytes = MutableSource.StreamablePages.GetBulkDataSize();
				StreamingPagesData.SetNumUninitialized(NumBytes);
				const void* SrcBytes = MutableSource.StreamablePages.LockReadOnly();
				FMemory::Memcpy(StreamingPagesData.GetData(), SrcBytes, NumBytes);
				MutableSource.StreamablePages.Unlock();
			}
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(MoveTemp(ResourcesCopy), MoveTemp(StreamingPagesData), InBounds));
		}

		FRealtimeMeshNaniteResourcesPtr Clone() const
		{
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(*this));
		}

		FRealtimeMeshNaniteResourcesPtr Consume()
		{
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(MoveTemp(*this)));
		}

		bool HasValidData() const { return OwnRootData.Num() > 0; }

		const FBoxSphereBounds3f& GetBounds() const { return Bounds; }

		// Overrides FResourcesProvider::InitResources, adding validity checks first.
		virtual void InitResources(const UObject* OwningMesh) override
		{
			Registration.Init(*this, OwningMesh, HasValidData(), !OwnHierarchyNodes.IsEmpty(),
				[this, OwningMesh]() { ::Nanite::FResourcesProvider::InitResources(OwningMesh); });
		}

		virtual bool ReleaseResources() override
		{
			return Registration.Release(*this, [this]() { return ::Nanite::FResourcesProvider::ReleaseResources(); });
		}

		// For engine APIs that take the tier's engine resource type.
		FRealtimeMeshNaniteEngineResources* GetNaniteProvider() { return this; }
		const FRealtimeMeshNaniteEngineResources* GetNaniteProvider() const { return this; }

		void ClearRuntimeState() { Registration.ClearRuntimeState(*this); }
	};

#elif RMC_NANITE_AVAILABLE
	// Tier B: stock engine, wrapping a real ::Nanite::FResources.
	// Streaming pages become in-memory bulk data that the stock streaming manager serves from resident
	// memory (no disk/DDC backing), which it only does in editor builds (RMC_NANITE_IN_MEMORY_STREAMING).
	// Same shared-instance ownership model as tier A: stock InitResources/ReleaseResources have the same
	// enqueue-to-render-thread contract.
	struct FRealtimeMeshNaniteResources
	{
		friend struct FRealtimeMeshNaniteResourcesDeleter;
	private:
		::Nanite::FResources	Resources;			// engine-owned lifecycle from here on
		FBoxSphereBounds3f		Bounds;
		FRealtimeMeshNaniteRegistration Registration;
		// Cached because the engine empties RootData after root upload in non-editor builds, which would
		// otherwise flip HasValidData() to false and make proxies drop the mesh.
		bool					bHasData = false;

		FRealtimeMeshNaniteResources(::Nanite::FResources&& InResources, TArray<uint8>&& InStreamingPagesData, const FBoxSphereBounds3f& InBounds)
			: Resources(MoveTemp(InResources))
			, Bounds(InBounds)
		{
			// One unavoidable copy: bulk data has no adopt-buffer API. ForceInlinePayload is defensive;
			// this bulk data is never serialized.
			if (InStreamingPagesData.Num() > 0)
			{
				Resources.StreamablePages.Lock(LOCK_READ_WRITE);
				void* Dst = Resources.StreamablePages.Realloc(InStreamingPagesData.Num());
				FMemory::Memcpy(Dst, InStreamingPagesData.GetData(), InStreamingPagesData.Num());
				Resources.StreamablePages.Unlock();
				Resources.StreamablePages.SetBulkDataFlags(BULKDATA_ForceInlinePayload);
			}
			bHasData = Resources.RootData.Num() > 0;
			// CreateFromCopy of a registered cooked resource (e.g. the static-mesh converter) carries live
			// registration identity; reset it or InitResources would hand over a stale RuntimeResourceID.
			ClearRuntimeState();
		}

		FRealtimeMeshNaniteResources(const FRealtimeMeshNaniteResources& Other)
			: Resources(Other.Resources)	// FResources copy carries bulk data with it
			, Bounds(Other.Bounds)
			, Registration(Other.Registration)
			, bHasData(Other.bHasData)
		{
			// A released-then-cloned instance must not inherit stale registration identity.
			ClearRuntimeState();
		}

		FRealtimeMeshNaniteResources(FRealtimeMeshNaniteResources&& Other)
			: Resources(MoveTemp(Other.Resources))
			, Bounds(Other.Bounds)
			, Registration(Other.Registration)
			, bHasData(Other.bHasData)
		{
			ClearRuntimeState();
		}

	public:
		FRealtimeMeshNaniteResources()
		{
			ClearRuntimeState();
		}

		FRealtimeMeshNaniteResources& operator=(const FRealtimeMeshNaniteResources&) = delete;
		FRealtimeMeshNaniteResources& operator=(FRealtimeMeshNaniteResources&&) = delete;

		static FRealtimeMeshNaniteResourcesPtr Create(::Nanite::FResources&& InResources, TArray<uint8>&& InStreamingPagesData, const FBoxSphereBounds3f& InBounds)
		{
#if !RMC_NANITE_IN_MEMORY_STREAMING
			// Registering them would lose more than detail: every page request fails, and on 5.5 and 5.6
			// the streaming manager retries the failed page every frame, which stops page installs for
			// every Nanite mesh in the scene.
			if (InStreamingPagesData.Num() > 0)
			{
				UE_LOG(LogRealtimeMesh, Error,
					TEXT("Nanite resources with streaming pages (%d bytes) can't be used in a non-editor build of a stock engine, which only reads streaming pages from disk. ")
					TEXT("Build them with ENaniteResidency::FullyResident (BuildRealtimeNaniteMesh does this automatically). The resources were discarded."),
					InStreamingPagesData.Num());
				ensureMsgf(false, TEXT("Nanite resources with streaming pages were discarded: this build can't stream pages from memory"));
				return nullptr;
			}
#endif
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(MoveTemp(InResources), MoveTemp(InStreamingPagesData), InBounds));
		}

		// Bulk data copies along with the FResources.
		static FRealtimeMeshNaniteResourcesPtr CreateFromCopy(const ::Nanite::FResources& InResources, const FBoxSphereBounds3f& InBounds)
		{
			::Nanite::FResources ResourcesCopy = InResources;
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(MoveTemp(ResourcesCopy), TArray<uint8>(), InBounds));
		}

		FRealtimeMeshNaniteResourcesPtr Clone() const
		{
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(*this));
		}

		FRealtimeMeshNaniteResourcesPtr Consume()
		{
			return FRealtimeMeshNaniteResourcesPtr(new FRealtimeMeshNaniteResources(MoveTemp(*this)));
		}

		bool HasValidData() const { return bHasData; }		// not RootData.Num(): engine empties it post-upload

		const FBoxSphereBounds3f& GetBounds() const { return Bounds; }

		void InitResources(const UObject* OwningMesh)
		{
			Registration.Init(Resources, OwningMesh, HasValidData(), !Resources.HierarchyNodes.IsEmpty(),
				[this, OwningMesh]() { Resources.InitResources(OwningMesh); });
		}

		bool ReleaseResources()
		{
			return Registration.Release(Resources, [this]() { return Resources.ReleaseResources(); });
		}

		FRealtimeMeshNaniteEngineResources* GetNaniteProvider() { return &Resources; }
		const FRealtimeMeshNaniteEngineResources* GetNaniteProvider() const { return &Resources; }

		void ClearRuntimeState() { Registration.ClearRuntimeState(Resources); }
	};

#else
	// Tier C: runtime Nanite unavailable (engine outside the validated GPU-layout window).
	// Everything degrades to null/no-op; ShouldUseNanite() and the builders also gate on
	// RMC_NANITE_AVAILABLE, so components fall back to the non-Nanite path.
	struct FRealtimeMeshNaniteResources
	{
		friend struct FRealtimeMeshNaniteResourcesDeleter;
	private:
		FBoxSphereBounds3f Bounds = FBoxSphereBounds3f(ForceInit);

		static void LogUnavailableOnce()
		{
			static bool bLogged = false;
			if (!bLogged)
			{
				bLogged = true;
				UE_LOG(LogRealtimeMesh, Warning,
					TEXT("Runtime Nanite isn't supported on this engine version; Nanite resources are unavailable."));
			}
		}

	public:
		FRealtimeMeshNaniteResources() = default;
		FRealtimeMeshNaniteResources(const FRealtimeMeshNaniteResources&) = delete;
		FRealtimeMeshNaniteResources(FRealtimeMeshNaniteResources&&) = delete;
		FRealtimeMeshNaniteResources& operator=(const FRealtimeMeshNaniteResources&) = delete;
		FRealtimeMeshNaniteResources& operator=(FRealtimeMeshNaniteResources&&) = delete;

		static FRealtimeMeshNaniteResourcesPtr Create(::Nanite::FResources&&, TArray<uint8>&&, const FBoxSphereBounds3f&)
		{
			LogUnavailableOnce();
			return nullptr;
		}
		static FRealtimeMeshNaniteResourcesPtr CreateFromCopy(const ::Nanite::FResources&, const FBoxSphereBounds3f&)
		{
			LogUnavailableOnce();
			return nullptr;
		}
		FRealtimeMeshNaniteResourcesPtr Clone() const { return nullptr; }
		FRealtimeMeshNaniteResourcesPtr Consume() { return nullptr; }

		bool HasValidData() const { return false; }
		const FBoxSphereBounds3f& GetBounds() const { return Bounds; }

		void InitResources(const UObject*) {}
		bool ReleaseResources() { return false; }
		void ClearRuntimeState() {}

		FRealtimeMeshNaniteEngineResources* GetNaniteProvider() { return nullptr; }
		const FRealtimeMeshNaniteEngineResources* GetNaniteProvider() const { return nullptr; }
	};

#endif // tier selection


	inline void FRealtimeMeshNaniteResourcesDeleter::Destroy(FRealtimeMeshNaniteResources* Resources)
	{
		if (Resources)
		{
			Resources->ReleaseResources();

			ENQUEUE_RENDER_COMMAND(DestroyRealtimeMeshNaniteResources)(
				[Resources](FRHICommandListImmediate&)
				{
					delete Resources;
				}
			);
		}
	}

	// Shared ownership with the custom deleter: the last reference triggers ReleaseResources() + an
	// RT-deferred delete, so one registered instance is shared across the game thread and every proxy
	// version instead of being deep-cloned per proxy recreate.
	inline TSharedPtr<FRealtimeMeshNaniteResources> MakeShareableNaniteResources(FRealtimeMeshNaniteResourcesPtr&& InResources)
	{
		if (!InResources.IsValid())
		{
			return nullptr;
		}
		return MakeShareable(InResources.Release(), [](FRealtimeMeshNaniteResources* Resources)
		{
			FRealtimeMeshNaniteResourcesDeleter::Destroy(Resources);
		});
	}
}
