// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshManaged.h"
#include "RealtimeMeshLockChecks.h"
#include "Core/RealtimeMeshEngineCompat.h"

#include "RealtimeMeshComponent.h"
#include "RealtimeMeshCore.h"
#include "Core/RealtimeMeshBuilder.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshVertexFactory.h"
#include "Async/Async.h"
#include "Core/RealtimeMeshFuture.h"
#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "Logging/MessageLog.h"
#include "RealtimeMeshUpdateDiagnostics.h"
#include "RealtimeMeshCollisionInternal.h"
#include "PhysicsEngine/PhysicsSettings.h"

#include <atomic>

#define LOCTEXT_NAMESPACE "RealtimeMeshManaged"

using namespace RealtimeMesh;

namespace RealtimeMesh
{
	namespace
	{
		// What a buffer set's collision is made from, besides its stream data: the sections that have collision, in
		// the order they are read, with what each contributes.
		struct FCollisionSectionEntry
		{
			FRealtimeMeshSectionKey Key;
			int32 MaterialSlot;
			FRealtimeMeshStreamRange StreamRange;

			bool operator==(const FCollisionSectionEntry& Other) const
			{
				return Key == Other.Key && MaterialSlot == Other.MaterialSlot && StreamRange == Other.StreamRange;
			}
		};
		using FCollisionSignature = TArray<FCollisionSectionEntry, TInlineAllocator<2>>;

		FCollisionSignature MakeCollisionSignature(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSet& BufferSet)
		{
			FCollisionSignature Signature;
			BufferSet.ProcessSectionsAs<FRealtimeMeshSectionManaged>(LockContext, [&](const FRealtimeMeshSectionManaged& Section)
			{
				if (Section.HasCollision(LockContext))
				{
					Signature.Add({ Section.GetKey(LockContext), Section.GetConfig(LockContext).MaterialSlot, Section.GetStreamRange(LockContext) });
				}
			});
			return Signature;
		}

#if RMC_COLLISION_TEST_HOOKS
		FCriticalSection GRebuildCookHookLock;
		TFunction<void(const FRealtimeMeshManaged&)> GRebuildCookHook;
		std::atomic<bool> GHasRebuildCookHook{ false };

		void RunRebuildCookHook(const FRealtimeMeshManaged& Mesh)
		{
			if (!GHasRebuildCookHook.load(std::memory_order_relaxed))
			{
				return;
			}
			TFunction<void(const FRealtimeMeshManaged&)> Hook;
			{
				FScopeLock Lock(&GRebuildCookHookLock);
				Hook = GRebuildCookHook;
			}
			if (Hook)
			{
				Hook(Mesh);
			}
		}
#endif
	}

#if RMC_COLLISION_TEST_HOOKS
	void CollisionInternal::SetRebuildCookHookForTests(TFunction<void(const FRealtimeMeshManaged&)> Hook)
	{
		FScopeLock Lock(&GRebuildCookHookLock);
		GHasRebuildCookHook.store(static_cast<bool>(Hook), std::memory_order_relaxed);
		GRebuildCookHook = MoveTemp(Hook);
	}
#endif

	/**
	 * Complex collision from LOD 0's buffer sets is one triangle mesh per buffer set (one shape each in the body), so a
	 * rebuild reads and cooks again only the buffer sets that changed and reuses the others' cooked meshes.
	 */
	struct FRealtimeMeshManagedCollisionState
	{
		struct FCookedBufferSet
		{
			FCollisionSignature Signature;
			TSharedPtr<FRealtimeMeshCookedTriMeshData> Cooked;
			bool bWithUVs = false;
		};

		// Guards the members below except bRebuildInFlight. Taken while holding the mesh lock, never the other way round.
		FCriticalSection Lock;

		// Buffer sets of LOD 0 whose stream data changed since the last rebuild read them.
		TSet<FRealtimeMeshBufferSetKey> DirtyBufferSets;
		// Every buffer set is read again at the next rebuild.
		bool bAllDirty = true;
		// The collision sections of every buffer set the newest rebuild read, to tell when a section's collision
		// changes without its streams changing (removed, another material slot).
		TMap<FRealtimeMeshBufferSetKey, FCollisionSignature> Extracted;
		// Cooked collision of the buffer sets read by finished rebuilds.
		TMap<FRealtimeMeshBufferSetKey, FCookedBufferSet> Cooked;

		// One rebuild runs at a time; requests made meanwhile wait in PendingCollisionPromise. Guarded by the mesh lock.
		bool bRebuildInFlight = false;

#if RMC_COLLISION_TEST_HOOKS
		struct FStats
		{
			std::atomic<int32> RebuildsStarted{ 0 };
			std::atomic<int32> RebuildsApplied{ 0 };
			std::atomic<int32> RebuildsDiscarded{ 0 };
			std::atomic<int32> BufferSetsRead{ 0 };
			std::atomic<int32> TriangleMeshesCooked{ 0 };
		};
		FStats Stats;
#define RMC_COLLISION_STAT(State, Name, Count) ((State).Stats.Name += (Count))
#else
#define RMC_COLLISION_STAT(State, Name, Count) ((void)0)
#endif

		void InvalidateAll()
		{
			FScopeLock ScopeLock(&Lock);
			bAllDirty = true;
			DirtyBufferSets.Reset();
			Extracted.Reset();
			Cooked.Reset();
		}
	};


	// -------- FRealtimeMeshSectionManaged --------

	FRealtimeMeshSectionManaged::FRealtimeMeshSectionManaged(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshSectionKey& InKey)
		: FRealtimeMeshSection(InContext, InKey)
		, bShouldCreateMeshCollision(false)
	{
	}

	void FRealtimeMeshSectionManaged::SetShouldCreateCollision(FRealtimeMeshUpdateContext& UpdateContext, bool bNewShouldCreateMeshCollision)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (bShouldCreateMeshCollision != bNewShouldCreateMeshCollision)
		{
			bShouldCreateMeshCollision = bNewShouldCreateMeshCollision;
			MarkCollisionDirty(UpdateContext);
		}
	}

	bool FRealtimeMeshSectionManaged::Serialize(FArchive& Ar)
	{
		const bool bResult = FRealtimeMeshSection::Serialize(Ar);
		Ar << bShouldCreateMeshCollision;
		return bResult;
	}

	void FRealtimeMeshSectionManaged::Reset(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		FRealtimeMeshSection::Reset(UpdateContext);
		bShouldCreateMeshCollision = false;
		MarkCollisionDirty(UpdateContext);
	}

	void FRealtimeMeshSectionManaged::FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		FRealtimeMeshSection::FinalizeUpdate(UpdateContext);

		auto& State = UpdateContext.GetState();
		// Bounds come from the positions in the section's vertex range; collision also from the triangles and the
		// TexCoords (UV from hit results).
		bool bPositionsUpdated = false;
		bool bCollisionStreamsUpdated = false;
		if (State.StreamDirtyTree.HasDirtyStreams(Key))
		{
			const auto& StreamsUpdated = State.StreamDirtyTree.GetDirtyStreams(Key);
			bPositionsUpdated = StreamsUpdated.Contains(FRealtimeMeshStreams::Position);
			bCollisionStreamsUpdated = bPositionsUpdated || StreamsUpdated.Contains(FRealtimeMeshStreams::Triangles) || StreamsUpdated.Contains(FRealtimeMeshStreams::TexCoords);
		}

		const bool bStreamRangeUpdated = State.StreamRangeDirtyTree.IsDirty(Key);

		// Only re-cook when data feeding collision changed, and only for collision-enabled sections,
		// so collision-free meshes updated every frame don't re-cook.
		if (bShouldCreateMeshCollision && (bCollisionStreamsUpdated || bStreamRangeUpdated))
		{
			MarkCollisionDirty(UpdateContext);
		}

		if (HasOverrideBounds(UpdateContext))
		{
			return;
		}

		if (!State.BoundsDirtyTree.IsDirty(Key) && !bPositionsUpdated && !bStreamRangeUpdated)
		{
			return;
		}

		TOptional<FBoxSphereBounds3f> LocalBounds;

		if (const auto BufferSet = GetBufferSetAs<FRealtimeMeshBufferSetManaged>(UpdateContext))
		{
			const FRealtimeMeshStream* Stream = BufferSet->GetStream(UpdateContext, FRealtimeMeshStreams::Position);
			const FRealtimeMeshStreamRange SectionStreamRange = GetStreamRange(UpdateContext);
			if (Stream && SectionStreamRange.NumVertices() > 0 && SectionStreamRange.GetMaxVertex() < Stream->Num())
			{
				if (Stream->GetLayout() == GetRealtimeMeshBufferLayout<FVector3f>())
				{
					const FVector3f* Points = Stream->GetData<FVector3f>() + SectionStreamRange.GetMinVertex();
					LocalBounds = FBoxSphereBounds3f(Points, SectionStreamRange.NumVertices());
				}
			}
		}

		UpdateCalculatedBounds(UpdateContext, LocalBounds);
		State.BoundsDirtyTree.Flag(Key.BufferSet());
	}

	void FRealtimeMeshSectionManaged::MarkCollisionDirty(FRealtimeMeshUpdateContext& UpdateContext) const
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateContext.GetState<FRealtimeMeshManagedUpdateState>().CollisionGroupDirtySet.Flag(GetKey(UpdateContext).BufferSet());
	}


	// -------- FRealtimeMeshBufferSetManaged --------

	namespace
	{
		// For a Position update on a buffer set with PositionPrev: the positions about to be replaced
		// (empty if there were none), to become PositionPrev. Unset otherwise.
		TOptional<FRealtimeMeshStream> MoveOutPositionsForPrevious(FRealtimeMeshStreamSet& Streams, const FRealtimeMeshStreamKey& StreamKey)
		{
			TOptional<FRealtimeMeshStream> OldPositions;
			if (StreamKey == FRealtimeMeshStreams::Position && Streams.Contains(FRealtimeMeshStreams::PositionPrev))
			{
				OldPositions.Emplace();
				// Copies the positions only if an upload still shares them.
				if (FRealtimeMeshStream* Old = Streams.Find(FRealtimeMeshStreams::Position))
				{
					OldPositions.GetValue() = MoveTemp(*Old);
				}
			}
			return OldPositions;
		}
	}

	FRealtimeMeshStreamRange FRealtimeMeshBufferSetManaged::GetValidStreamRange(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		FRealtimeMeshStreamRange StreamRange;

		if (const FRealtimeMeshStream* Stream = Streams.Find(FRealtimeMeshStreams::Position))
		{
			StreamRange.Vertices = FInt32Range(0, Stream->Num());
		}

		if (const FRealtimeMeshStream* Stream = Streams.Find(FRealtimeMeshStreams::Triangles))
		{
			StreamRange.Indices = FInt32Range(0, Stream->Num() * Stream->GetNumElements());
		}

		return StreamRange;
	}

	const FRealtimeMeshStream* FRealtimeMeshBufferSetManaged::GetStream(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshStreamKey StreamKey) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return Streams.Find(StreamKey);
	}

	void FRealtimeMeshBufferSetManaged::CreateOrUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		const FRealtimeMeshStreamKey StreamKey = Stream.GetStreamKey();
		if (StreamKey == FRealtimeMeshStreams::PositionPrev && HasMaintainedPreviousPositions())
		{
			return;
		}

		TOptional<FRealtimeMeshStream> OldPositions = MoveOutPositionsForPrevious(Streams, StreamKey);

		Streams.AddStream(MoveTemp(Stream));
		UploadStream(UpdateContext, StreamKey, Streams.Share(StreamKey).ToSharedRef());
		UpdateContext.GetState().StreamDirtyTree.Flag(Key, StreamKey);

		if (OldPositions.IsSet())
		{
			TakePreviousPositions(UpdateContext, MoveTemp(OldPositions.GetValue()), false);
		}
	}

	void FRealtimeMeshBufferSetManaged::FastUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream, const FInt32Range& ElementRange)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		const FRealtimeMeshStreamKey StreamKey = Stream.GetStreamKey();
		if (StreamKey == FRealtimeMeshStreams::PositionPrev && HasMaintainedPreviousPositions())
		{
			return;
		}

		TOptional<FRealtimeMeshStream> OldPositions = MoveOutPositionsForPrevious(Streams, StreamKey);

		Streams.AddStream(MoveTemp(Stream));
		CommitStreamEdit(UpdateContext, StreamKey, ElementRange);

		if (OldPositions.IsSet())
		{
			TakePreviousPositions(UpdateContext, MoveTemp(OldPositions.GetValue()), true);
		}
	}

	void FRealtimeMeshBufferSetManaged::TakePreviousPositions(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& OldPositions, bool bInPlace)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		const FRealtimeMeshStream* Positions = AsConst(Streams).Find(FRealtimeMeshStreams::Position);
		if (!Positions || !Streams.Contains(FRealtimeMeshStreams::PositionPrev))
		{
			return;
		}

		const bool bSameShape = OldPositions.Num() == Positions->Num() && OldPositions.GetLayout() == Positions->GetLayout();
		FRealtimeMeshStream Previous;
		if (bSameShape)
		{
			Previous = MoveTemp(OldPositions);
		}
		else
		{
			Previous = *Positions;
		}
		Previous.SetStreamKey(FRealtimeMeshStreams::PositionPrev);
		Streams.AddStream(MoveTemp(Previous));

		// The upload shares the CPU copy's rows. Not a GPU copy of the replaced position buffer: D3D12 can sub-allocate
		// both from one resource, and its CopyBufferRegion refuses a copy within one resource.
		const TSharedRef<const FRealtimeMeshStream> Payload = Streams.Share(FRealtimeMeshStreams::PositionPrev).ToSharedRef();
		if (bInPlace)
		{
			UploadStreamInPlace(UpdateContext, FRealtimeMeshStreams::PositionPrev, Payload, FInt32Range::Empty());
		}
		else
		{
			UploadStream(UpdateContext, FRealtimeMeshStreams::PositionPrev, Payload);
		}
		UpdateContext.GetState().StreamDirtyTree.Flag(Key, FRealtimeMeshStreams::PositionPrev);
#endif
	}

	TSharedPtr<const FRealtimeMeshStream> FRealtimeMeshBufferSetManaged::SharePositionsForPreviousPositions() const
	{
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		if (Streams.Contains(FRealtimeMeshStreams::PositionPrev))
		{
			return Streams.Share(FRealtimeMeshStreams::Position);
		}
#endif
		return nullptr;
	}

	void FRealtimeMeshBufferSetManaged::TakeStream(TSharedPtr<const FRealtimeMeshStream>&& Stream, FRealtimeMeshStream& OutStream)
	{
		check(Stream.IsValid());
		if (Stream.IsUnique())
		{
			// Nothing else refers to it, and FRealtimeMeshStreamSet::Share only hands out streams that weren't created const.
			std::atomic_thread_fence(std::memory_order_acquire);
			OutStream = MoveTemp(const_cast<FRealtimeMeshStream&>(*Stream));
		}
		else
		{
			OutStream = *Stream;
		}
		Stream.Reset();
	}

	bool FRealtimeMeshBufferSetManaged::HasMaintainedPreviousPositions() const
	{
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		const FRealtimeMeshStream* Previous = Streams.Find(FRealtimeMeshStreams::PositionPrev);
		const FRealtimeMeshStream* Positions = Streams.Find(FRealtimeMeshStreams::Position);
		return Previous && Positions && Previous->Num() == Positions->Num() && Previous->GetLayout() == Positions->GetLayout();
#else
		return false;
#endif
	}

	TOptional<FRealtimeMeshStream> FRealtimeMeshBufferSetManaged::CopyPositionsForPreviousPositions() const
	{
#if RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS
		const FRealtimeMeshStream* Positions = Streams.Find(FRealtimeMeshStreams::Position);
		if (Positions && Streams.Contains(FRealtimeMeshStreams::PositionPrev))
		{
			return FRealtimeMeshStream(*Positions);
		}
#endif
		return {};
	}

	void FRealtimeMeshBufferSetManaged::RemoveStream(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		if (!Streams.Contains(StreamKey))
		{
			FMessageLog("RealtimeMesh").Error(
				FText::Format(LOCTEXT("RemoveStreamInvalid", "Attempted to remove invalid stream {0} in Mesh:{1}"),
				              FText::FromString(StreamKey.ToString()), FText::FromName(Context->GetMeshName())));
		}
		FRealtimeMeshBufferSet::RemoveStream(UpdateContext, StreamKey);
	}

	void FRealtimeMeshBufferSetManaged::InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		AsConst(Streams).ForEach([&](const FRealtimeMeshStream& Stream)
		{
			const FRealtimeMeshStreamKey StreamKey = Stream.GetStreamKey();
			if (Context->WantsStreamOnGPU(StreamKey) && Stream.Num() > 0)
			{
				// A new proxy has no previous frame, so PositionPrev starts at the current positions.
				const bool bPreviousFromPositions = StreamKey == FRealtimeMeshStreams::PositionPrev && HasMaintainedPreviousPositions();
				UploadStream(UpdateContext, StreamKey, Streams.Share(bPreviousFromPositions ? FRealtimeMeshStreams::Position : StreamKey).ToSharedRef());
			}
		});

		FRealtimeMeshBufferSet::InitializeProxy(UpdateContext);
	}

	void FRealtimeMeshBufferSetManaged::Reset(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		Streams.Empty();
		FRealtimeMeshBufferSet::Reset(UpdateContext);
		UpdateContext.GetState<FRealtimeMeshManagedUpdateState>().CollisionGroupDirtySet.Flag(Key);
	}

	bool FRealtimeMeshBufferSetManaged::Serialize(FArchive& Ar)
	{
		const bool bResult = FRealtimeMeshBufferSet::Serialize(Ar);
		if (ensure(bResult))
		{
			Ar << Streams;
		}
		return bResult;
	}

	bool FRealtimeMeshBufferSetManaged::GenerateComplexCollision(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshCollisionMesh& CollisionMesh) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		bool bHasMeshData = false;
		for (const FRealtimeMeshSectionRef& Section : Sections)
		{
			const auto ManagedSection = StaticCastSharedRef<FRealtimeMeshSectionManaged>(Section);
			if (ManagedSection->HasCollision(LockContext))
			{
				URealtimeMeshCollisionTools::AppendStreamsToCollisionMesh(CollisionMesh, Streams, ManagedSection->GetConfig(LockContext).MaterialSlot,
					ManagedSection->GetStreamRange(LockContext));
				bHasMeshData = true;
			}
		}
		if (bHasMeshData)
		{
			Diagnostics::CountCollisionEvent(Diagnostics::ECollisionEvent::BufferSetExtracted);
		}
		return bHasMeshData;
	}


	// -------- FRealtimeMeshLODManaged --------

	void FRealtimeMeshBufferSetManaged::InvalidateCollision(FRealtimeMeshUpdateContext& UpdateContext) const
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		UpdateContext.GetState<FRealtimeMeshManagedUpdateState>().CollisionGroupDirtySet.Flag(Key);
	}

	bool FRealtimeMeshLODManaged::GenerateComplexCollision(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshComplexGeometry& ComplexGeometry) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		bool bHasSectionData = false;
		for (const auto& BufferSet : BufferSets)
		{
			FRealtimeMeshCollisionMesh NewMesh;
			const bool bHadData = StaticCastSharedRef<FRealtimeMeshBufferSetManaged>(BufferSet)->GenerateComplexCollision(LockContext, NewMesh);
			if (bHadData)
			{
				ComplexGeometry.Add(MoveTemp(NewMesh));
				bHasSectionData = true;
			}
		}
		return bHasSectionData;
	}


	// -------- FRealtimeMeshManaged --------

	FRealtimeMeshSectionRef FRealtimeMeshManaged::CreateSection(const FRealtimeMeshSectionKey& InKey) const
	{
		return MakeShared<FRealtimeMeshSectionManaged>(Context, InKey);
	}

	FRealtimeMeshBufferSetRef FRealtimeMeshManaged::CreateBufferSet(const FRealtimeMeshBufferSetKey& InKey) const
	{
		return MakeShared<FRealtimeMeshBufferSetManaged>(Context, InKey);
	}

	FRealtimeMeshLODRef FRealtimeMeshManaged::CreateLOD(const FRealtimeMeshLODKey& InKey) const
	{
		return MakeShared<FRealtimeMeshLODManaged>(Context, InKey);
	}

	FRealtimeMeshUpdateStateRef FRealtimeMeshManaged::CreateUpdateState() const
	{
		return MakeShared<FRealtimeMeshManagedUpdateState>();
	}



	FRealtimeMeshManaged::FRealtimeMeshManaged(const FRealtimeMeshContextRef& InContext)
		: FRealtimeMesh(InContext)
		, NaniteResources()
		, DistanceField(MakeShared<const FRealtimeMeshDistanceField>())
		, CollisionState(MakeShared<FRealtimeMeshManagedCollisionState>())
	{
	}

#if RMC_COLLISION_TEST_HOOKS
	struct FRealtimeMeshManagedCollisionAccess
	{
		static const FRealtimeMeshManagedCollisionState& GetState(const FRealtimeMeshManaged& Mesh) { return *Mesh.CollisionState; }
		static const FRealtimeMeshContextRef& GetContext(const FRealtimeMeshManaged& Mesh) { return Mesh.Context; }
		static bool HasPendingRequest(const FRealtimeMeshManaged& Mesh) { return Mesh.PendingCollisionPromise.IsValid(); }
	};

	CollisionInternal::FMeshCollisionStats CollisionInternal::GetMeshCollisionStatsForTests(const FRealtimeMeshManaged& Mesh)
	{
		const FRealtimeMeshManagedCollisionState& State = FRealtimeMeshManagedCollisionAccess::GetState(Mesh);
		FMeshCollisionStats Stats;
		Stats.RebuildsStarted = State.Stats.RebuildsStarted.load();
		Stats.RebuildsApplied = State.Stats.RebuildsApplied.load();
		Stats.RebuildsDiscarded = State.Stats.RebuildsDiscarded.load();
		Stats.BufferSetsRead = State.Stats.BufferSetsRead.load();
		Stats.TriangleMeshesCooked = State.Stats.TriangleMeshesCooked.load();
		FRealtimeMeshScopeGuardRead ScopeGuard(FRealtimeMeshManagedCollisionAccess::GetContext(Mesh));
		Stats.bRebuildInFlight = State.bRebuildInFlight;
		Stats.bRebuildPending = FRealtimeMeshManagedCollisionAccess::HasPendingRequest(Mesh);
		return Stats;
	}
#endif

	FRealtimeMeshManaged::~FRealtimeMeshManaged()
	{
		if (PendingCollisionPromise)
		{
			// The last reference can drop on any thread, but completion delegates expect the game thread.
			DoOnGameThread([Promise = MoveTemp(PendingCollisionPromise)]() mutable
			{
				Promise->SetValue(ERealtimeMeshCollisionUpdateResult::Ignored);
			});
		}
	}

	FRealtimeMeshCollisionConfiguration FRealtimeMeshManaged::GetCollisionConfig() const
	{
		FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
		return CollisionConfig;
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMeshManaged::SetCollisionConfig(const FRealtimeMeshCollisionConfiguration& InCollisionConfig)
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());
		CollisionConfig = InCollisionConfig;
		CollisionConfigRevision++;
		return MarkCollisionDirty();
	}

	uint64 FRealtimeMeshManaged::GetCollisionRevision() const
	{
		FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
		// Both only grow, so their sum changes whenever either does.
		return CollisionGeometryRevision + CollisionConfigRevision;
	}

	FRealtimeMeshSimpleGeometry FRealtimeMeshManaged::GetSimpleGeometry() const
	{
		FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
		return SimpleGeometry;
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMeshManaged::SetSimpleGeometry(const FRealtimeMeshSimpleGeometry& InSimpleGeometry)
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());
		SimpleGeometry = InSimpleGeometry;
		CollisionGeometryRevision++;
		return MarkCollisionDirty();
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMeshManaged::ClearCustomComplexMeshGeometry()
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());
		if (ComplexGeometry.NumMeshes() > 0)
		{
			ComplexGeometry.Reset();
			CollisionGeometryRevision++;
			return MarkCollisionDirty();
		}

		return MakeFulfilledPromise<ERealtimeMeshCollisionUpdateResult>(ERealtimeMeshCollisionUpdateResult::Ignored).GetFuture();
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMeshManaged::SetCustomComplexMeshGeometry(FRealtimeMeshComplexGeometry&& InComplexMeshGeometry)
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());
		ComplexGeometry = MoveTemp(InComplexMeshGeometry);
		CollisionGeometryRevision++;
		return MarkCollisionDirty();
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMeshManaged::SetCustomComplexMeshGeometry(const FRealtimeMeshComplexGeometry& InComplexMeshGeometry)
	{
		FRealtimeMeshComplexGeometry ComplexMeshGeometryCopy(InComplexMeshGeometry);
		return SetCustomComplexMeshGeometry(MoveTemp(ComplexMeshGeometryCopy));
	}

	void FRealtimeMeshManaged::ProcessCustomComplexMeshGeometry(TFunctionRef<void(const FRealtimeMeshComplexGeometry&)> ProcessFunc) const
	{
		FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
		ProcessFunc(ComplexGeometry);
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMeshManaged::EditCustomComplexMeshGeometry(TFunctionRef<void(FRealtimeMeshComplexGeometry&)> EditFunc)
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context->GetGuard());
		EditFunc(ComplexGeometry);
		CollisionGeometryRevision++;
		return MarkCollisionDirty();
	}

	bool FRealtimeMeshManaged::HasNaniteResources(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return NaniteResources && NaniteResources->HasValidData();
	}

	void FRealtimeMeshManaged::SetNaniteResources(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshNaniteResourcesPtr&& InNaniteResources)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Initialize once here and share the instance with every proxy. Live proxies keep the previous
		// instance alive until their last reference drops, when the custom deleter releases it.
		if (InNaniteResources.IsValid() && InNaniteResources->HasValidData())
		{
			FGCScopeGuard GCGuard;
			InNaniteResources->InitResources(Context->GetOwningMesh());
			NaniteResources = MakeShareableNaniteResources(MoveTemp(InNaniteResources));
		}
		else
		{
			NaniteResources.Reset();
		}

		MarkBoundsDirtyIfNotOverridden(UpdateContext);

		if (NaniteResources.IsValid() && NaniteResources->HasValidData())
		{
			if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
			{
				ProxyBuilder->AddMeshTask([Resources = NaniteResources](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
				{
					Proxy.SetNaniteResources_RT(Resources);
				});
			}
		}
		else
		{
			FRealtimeMesh::ClearNaniteResources(UpdateContext);
		}
	}

	void FRealtimeMeshManaged::ClearNaniteResources(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		NaniteResources.Reset();
		MarkBoundsDirtyIfNotOverridden(UpdateContext);
		FRealtimeMesh::ClearNaniteResources(UpdateContext);
	}

	void FRealtimeMeshManaged::ProcessDistanceField(TFunctionRef<void(const FRealtimeMeshDistanceField&)> ProcessFunc) const
	{
		FRealtimeMeshScopeGuardRead ScopeGuard(Context->GetGuard());
		ProcessFunc(*DistanceField);
	}

	void FRealtimeMeshManaged::SetDistanceField(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshDistanceField&& InDistanceField)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Copy-on-write: in-flight proxy tasks may still hold the previous snapshot.
		DistanceField = MakeShared<const FRealtimeMeshDistanceField>(InDistanceField);
		return FRealtimeMesh::SetDistanceField(UpdateContext, MoveTemp(InDistanceField));
	}

	void FRealtimeMeshManaged::ClearDistanceField(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Copy-on-write: swap in an empty snapshot instead of clearing in place.
		DistanceField = MakeShared<const FRealtimeMeshDistanceField>();
		return FRealtimeMesh::ClearDistanceField(UpdateContext);
	}

	const FRealtimeMeshCardRepresentation* FRealtimeMeshManaged::GetCardRepresentation(const FRealtimeMeshLockContext& LockContext) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		return CardRepresentation.Get();
	}

	void FRealtimeMeshManaged::SetCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshCardRepresentation&& InCardRepresentation)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		// Copy-on-write: never mutate the live snapshot.
		CardRepresentation = MakeShared<const FRealtimeMeshCardRepresentation>(InCardRepresentation);
		return FRealtimeMesh::SetCardRepresentation(UpdateContext, MoveTemp(InCardRepresentation));
	}

	void FRealtimeMeshManaged::ClearCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		CardRepresentation.Reset();
		FRealtimeMesh::ClearCardRepresentation(UpdateContext);
	}

	bool FRealtimeMeshManaged::GenerateComplexCollision(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshComplexGeometry& OutComplexGeometry) const
	{
		RMC_CHECK_READ_CONTEXT(LockContext);
		// Custom meshes by index, then LOD 0's buffer sets: the order of the body's triangle meshes.
		OutComplexGeometry.Reset();
		for (const int32 Index : ComplexGeometry.GetMeshIDs())
		{
			OutComplexGeometry.Add(ComplexGeometry.GetByIndex(Index));
		}
		bool bHasGeometry = OutComplexGeometry.NumMeshes() > 0;

		if (LODs.IsValidIndex(0))
		{
			bHasGeometry |= StaticCastSharedRef<FRealtimeMeshLODManaged>(LODs[0])->GenerateComplexCollision(LockContext, OutComplexGeometry);
		}
		return bHasGeometry;
	}

	void FRealtimeMeshManaged::InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext) const
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		FRealtimeMesh::InitializeProxy(UpdateContext);
		if (auto ProxyBuilder = UpdateContext.GetProxyBuilder())
		{
			// Share the immutable snapshots rather than deep-copying them per proxy recreate.
			ProxyBuilder->AddMeshTask([DistanceFieldSnapshot = DistanceField](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
			{
				Proxy.SetDistanceField(DistanceFieldSnapshot);
			});

			if (CardRepresentation)
			{
				ProxyBuilder->AddMeshTask([CardRepresentationSnapshot = CardRepresentation.ToSharedRef()](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
				{
					Proxy.SetCardRepresentation(CardRepresentationSnapshot);
				});
			}

			if (NaniteResources.IsValid() && NaniteResources->HasValidData())
			{
				// Share the initialized instance so streamed-in pages survive the proxy recreate.
				ProxyBuilder->AddMeshTask([Resources = NaniteResources](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& Proxy)
				{
					Proxy.SetNaniteResources_RT(Resources);
				});
			}
		}
	}

	void FRealtimeMeshManaged::ResetInternal(FRealtimeMeshUpdateContext& UpdateContext, bool bRemoveRenderProxy)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		CollisionConfig = FRealtimeMeshCollisionConfiguration();
		SimpleGeometry = FRealtimeMeshSimpleGeometry();
		ComplexGeometry = FRealtimeMeshComplexGeometry();
		CollisionGeometryRevision++;
		CollisionState->InvalidateAll();
		// A rebuild that already read the old geometry installs it when it finishes; the one requested here then
		// replaces it with the reset mesh's collision.
		if (CollisionState->bRebuildInFlight)
		{
			RequestCollisionRebuild_AssumesLocked();
		}
		// Swap in fresh snapshots; in-flight proxy tasks may still hold the old ones.
		DistanceField = MakeShared<const FRealtimeMeshDistanceField>();
		CardRepresentation.Reset();

		FRealtimeMesh::ResetInternal(UpdateContext, bRemoveRenderProxy);

		InitializeLODs(UpdateContext, {FRealtimeMeshLODConfig()});
	}

	void FRealtimeMeshManaged::FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext)
	{
		RMC_CHECK_WRITE_CONTEXT(UpdateContext);
		FRealtimeMesh::FinalizeUpdate(UpdateContext);

		// Collision comes from LOD 0 only.
		const FRealtimeMeshManagedUpdateState& State = UpdateContext.GetState<FRealtimeMeshManagedUpdateState>();
		bool bCollisionChanged = false;
		{
			FScopeLock StateLock(&CollisionState->Lock);
			State.CollisionGroupDirtySet.ForEach([&](const FRealtimeMeshBufferSetKey& BufferSetKey)
			{
				if (BufferSetKey.LOD() == FRealtimeMeshLODKey(0))
				{
					CollisionState->DirtyBufferSets.Add(BufferSetKey);
					bCollisionChanged = true;
				}
			});

			// Removing a section or buffer set, or changing a section's config, changes collision without touching
			// streams: compare what the newest rebuild read with what is there now.
			const bool bCheckAll = State.bNeedsCollisionUpdate;
			if (bCheckAll || State.ConfigDirtyTree.IsDirty(FRealtimeMeshLODKey(0)))
			{
				const FRealtimeMeshLODPtr LOD = LODs.IsValidIndex(0) ? FRealtimeMeshLODPtr(LODs[0]) : FRealtimeMeshLODPtr();
				for (const TPair<FRealtimeMeshBufferSetKey, FCollisionSignature>& Entry : CollisionState->Extracted)
				{
					if ((!bCheckAll && !State.ConfigDirtyTree.IsDirty(Entry.Key)) || CollisionState->DirtyBufferSets.Contains(Entry.Key))
					{
						continue;
					}
					const FRealtimeMeshBufferSetPtr BufferSet = LOD.IsValid() ? LOD->GetBufferSet(UpdateContext, Entry.Key) : nullptr;
					if (!BufferSet.IsValid() || MakeCollisionSignature(UpdateContext, *BufferSet) != Entry.Value)
					{
						CollisionState->DirtyBufferSets.Add(Entry.Key);
						bCollisionChanged = true;
					}
				}
			}
		}

		if (bCollisionChanged)
		{
			RequestCollisionRebuild_AssumesLocked();
		}

		// The base update falls back to a unit sphere when no LOD has bounds; Nanite data replaces that
		// fallback rather than being merged with it.
		if (UpdateContext.GetState().bNeedsBoundsUpdate && !Bounds.HasUserSetBounds() && NaniteResources && NaniteResources->HasValidData())
		{
			const TOptional<FBoxSphereBounds3f> LODBounds = AccumulateBounds(LODs,
				[&UpdateContext](const FRealtimeMeshLODRef& LOD) { return LOD->GetLocalBounds(UpdateContext); });
			const FBoxSphereBounds3f NaniteBounds(NaniteResources->GetBounds());
			Bounds.SetComputedBounds(LODBounds.IsSet() ? *LODBounds + NaniteBounds : NaniteBounds);
		}
	}

	bool FRealtimeMeshManaged::Serialize(FArchive& Ar, URealtimeMesh* Owner)
	{
		const bool bResult = FRealtimeMesh::Serialize(Ar, Owner);

		if (Ar.IsLoading())
		{
			CollisionGeometryRevision++;
			CollisionState->InvalidateAll();
		}

		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) >= FRealtimeMeshVersion::SimpleMeshStoresCollisionConfig)
		{
			Ar << CollisionConfig;
			Ar << SimpleGeometry;
		}

		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) >= FRealtimeMeshVersion::SimpleMeshStoresCustomComplexCollision)
		{
			if (Ar.CustomVer(FRealtimeMeshVersion::GUID) >= FRealtimeMeshVersion::CollisionOverhaul)
			{
				Ar << ComplexGeometry;
			}
			else
			{
				check(Ar.IsLoading())
				FRealtimeMeshStreamSet ComplexMeshGeometry;
				int32 NumStreams = ComplexMeshGeometry.Num();
				Ar << NumStreams;

				ComplexMeshGeometry.Empty();
				for (int32 Index = 0; Index < NumStreams; Index++)
				{
					FRealtimeMeshStreamKey StreamKey;
					Ar << StreamKey;
					FRealtimeMeshStream Stream;
					Ar << Stream;
					Stream.SetStreamKey(StreamKey);

					ComplexMeshGeometry.AddStream(MoveTemp(Stream));
				}

				FRealtimeMeshCollisionMesh CollisionMesh;
				URealtimeMeshCollisionTools::AppendStreamsToCollisionMesh(CollisionMesh, ComplexMeshGeometry, 0);
				ComplexGeometry.Add(MoveTemp(CollisionMesh));
			}
		}

		if (Ar.CustomVer(FRealtimeMeshVersion::GUID) >= FRealtimeMeshVersion::DistanceFieldAndCardRepresentationSupport)
		{
			// Serialize mutates the bulk data even on save, so go through a temp copy and never
			// touch a live snapshot (a proxy task may be holding it).
			if (Ar.IsLoading())
			{
				FRealtimeMeshDistanceField DistanceFieldTemp;
				DistanceFieldTemp.Serialize(Ar, Owner);
				DistanceField = MakeShared<const FRealtimeMeshDistanceField>(MoveTemp(DistanceFieldTemp));
			}
			else
			{
				FRealtimeMeshDistanceField DistanceFieldTemp(*DistanceField);
				DistanceFieldTemp.Serialize(Ar, Owner);
			}

			bool bHasCardRepresentation = CardRepresentation.IsValid();
			Ar << bHasCardRepresentation;
			if (bHasCardRepresentation)
			{
				if (Ar.IsLoading())
				{
					FRealtimeMeshCardRepresentation CardRepresentationTemp;
					CardRepresentationTemp.Serialize(Ar, Owner);
					CardRepresentation = MakeShared<const FRealtimeMeshCardRepresentation>(MoveTemp(CardRepresentationTemp));
				}
				else
				{
					FRealtimeMeshCardRepresentation CardRepresentationTemp(*CardRepresentation);
					CardRepresentationTemp.Serialize(Ar, Owner);
				}
			}
			else
			{
				CardRepresentation.Reset();
			}
		}

		// Don't trigger a collision rebuild here: URealtimeMeshManaged::PostLoad does it.

		return bResult;
	}

	void FRealtimeMeshManaged::RequestCollisionRebuild_AssumesLocked() const
	{
		MarkForEndOfFrameUpdate();
		if (!PendingCollisionPromise.IsValid())
		{
			PendingCollisionPromise = MakeShared<TPromise<ERealtimeMeshCollisionUpdateResult>>();
		}
	}

	void FRealtimeMeshManaged::MarkCollisionDirtyNoCallback() const
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context);
		RequestCollisionRebuild_AssumesLocked();
	}

	TFuture<ERealtimeMeshCollisionUpdateResult> FRealtimeMeshManaged::MarkCollisionDirty() const
	{
		FRealtimeMeshScopeGuardWrite ScopeGuard(Context);
		if (!PendingCollisionPromise.IsValid())
		{
			RequestCollisionRebuild_AssumesLocked();
			return PendingCollisionPromise->GetFuture();
		}
		MarkForEndOfFrameUpdate();

		const auto NewPendingPromise = MakeShared<TPromise<ERealtimeMeshCollisionUpdateResult>>();
		auto NewReturnPromise = MakeShared<TPromise<ERealtimeMeshCollisionUpdateResult>>();

		NewPendingPromise->GetFuture().Next([PendingPromise = PendingCollisionPromise, ReturnPromise = NewReturnPromise](ERealtimeMeshCollisionUpdateResult Result)
		{
			PendingPromise->SetValue(Result);
			ReturnPromise->SetValue(Result);
		});

		PendingCollisionPromise = NewPendingPromise;
		return NewReturnPromise->GetFuture();
	}

	void FRealtimeMeshManaged::ProcessEndOfFrameUpdates()
	{
		Diagnostics::FScopedCollisionTimer GameThreadTimer(Diagnostics::ECollisionPhase::GameThread);
		TSharedPtr<TPromise<ERealtimeMeshCollisionUpdateResult>> CollisionPromise;
		{
			FRealtimeMeshScopeGuardWrite ScopeGuard(Context);
			// While a rebuild runs, requests wait together in PendingCollisionPromise; when it finishes it marks the mesh
			// again, and the next rebuild reads the newest state and resolves them all.
			if (!CollisionState->bRebuildInFlight)
			{
				CollisionPromise = MoveTemp(PendingCollisionPromise);
				PendingCollisionPromise.Reset();
				CollisionState->bRebuildInFlight = CollisionPromise.IsValid();
			}
		}

		if (CollisionPromise.IsValid())
		{
			auto Promise = MoveTemp(*CollisionPromise);

			const int32 UpdateKey = GetNextCollisionUpdateVersion();
			Diagnostics::CountCollisionEvent(Diagnostics::ECollisionEvent::CookStarted);
			RMC_COLLISION_STAT(*CollisionState, RebuildsStarted, 1);

			auto CollisionData = MakeShared<FRealtimeMeshCollisionInfo>();

			// Setters write these from any thread, so read them under the guard.
			bool bAsyncCook;
			uint64 SimpleGeometryRevision;
			TArray<int32> StoredHullsNeedingCook;
			{
				FRealtimeMeshScopeGuardRead ScopeGuard(Context);
				bAsyncCook = CollisionConfig.bUseAsyncCook;
				CollisionData->Configuration = CollisionConfig;
				CollisionData->SimpleGeometry = SimpleGeometry;
				SimpleGeometryRevision = CollisionGeometryRevision;
				if (!CollisionConfig.bUseComplexAsSimpleCollision)
				{
					StoredHullsNeedingCook = SimpleGeometry.GetMeshIDsNeedingCook();
				}
			}

			const ERealtimeMeshThreadType AllowedGenerationThread = bAsyncCook ? ERealtimeMeshThreadType::AsyncThread : ERealtimeMeshThreadType::GameThread;

			auto ThisWeak = StaticCastWeakPtr<FRealtimeMeshManaged>(this->AsWeak());

			// Ends the rebuild on the game thread: lets the next one start, then resolves the callers' futures.
			auto FinishRebuild = [ThisWeak](TPromise<ERealtimeMeshCollisionUpdateResult>&& ResultPromise, ERealtimeMeshCollisionUpdateResult Result)
			{
				check(IsInGameThread());
				Diagnostics::CountCollisionEvent(Result == ERealtimeMeshCollisionUpdateResult::Updated ? Diagnostics::ECollisionEvent::CookApplied : Diagnostics::ECollisionEvent::CookDiscarded);
				if (const auto ThisShared = ThisWeak.Pin())
				{
					if (Result == ERealtimeMeshCollisionUpdateResult::Updated)
					{
						RMC_COLLISION_STAT(*ThisShared->CollisionState, RebuildsApplied, 1);
					}
					else
					{
						RMC_COLLISION_STAT(*ThisShared->CollisionState, RebuildsDiscarded, 1);
					}
					bool bHasPendingRequest;
					{
						FRealtimeMeshScopeGuardWrite ScopeGuard(ThisShared->Context);
						ThisShared->CollisionState->bRebuildInFlight = false;
						bHasPendingRequest = ThisShared->PendingCollisionPromise.IsValid();
					}
					if (bHasPendingRequest)
					{
						ThisShared->MarkForEndOfFrameUpdate();
					}
				}
				ResultPromise.EmplaceValue(Result);
			};

			DoOnAllowedThread(AllowedGenerationThread, [ThisWeak, CollisionData, ResultPromise = MoveTemp(Promise), UpdateKey, FinishRebuild,
				SimpleGeometryRevision, StoredHullsNeedingCook = MoveTemp(StoredHullsNeedingCook)]() mutable
			{
				if (const auto ThisShared = ThisWeak.Pin())
				{
					FRealtimeMeshManagedCollisionState& State = *ThisShared->CollisionState;

					// A buffer set this rebuild read, and where its mesh is in the complex geometry (INDEX_NONE for none).
					struct FBufferSetMesh
					{
						FRealtimeMeshBufferSetKey Key;
						FCollisionSignature Signature;
						int32 MeshIndex;
					};
					TArray<FBufferSetMesh> BufferSetMeshes;
					const bool bWithUVs = UPhysicsSettings::Get()->bSupportUVFromHitResults;

					// Stored custom mesh index to its index in CollisionData, for keeping new cooks on the stored geometry.
					TMap<int32, int32> StoredToCollisionIndex;

					// Hold the mesh read lock only for extraction; the cook below runs on the copy so a
					// long cook doesn't block game-thread writes.
					uint64 ComplexGeometryRevision;
					TArray<int32> StoredMeshesNeedingCook;
					{
						FRealtimeMeshAccessContext AccessContext(ThisShared.ToSharedRef());
						Diagnostics::FScopedCollisionTimer ExtractTimer(Diagnostics::ECollisionPhase::Extract);
						ComplexGeometryRevision = ThisShared->CollisionGeometryRevision;
						StoredMeshesNeedingCook = ThisShared->ComplexGeometry.GetMeshIDsNeedingCook();

						// The body's triangle meshes, in this order: custom meshes by index, then LOD 0's buffer sets.
						FRealtimeMeshComplexGeometry& OutComplexGeometry = CollisionData->ComplexGeometry;
						OutComplexGeometry.Reset();
						for (const int32 StoredIndex : ThisShared->ComplexGeometry.GetMeshIDs())
						{
							StoredToCollisionIndex.Add(StoredIndex, OutComplexGeometry.Add(ThisShared->ComplexGeometry.GetByIndex(StoredIndex)));
						}

						TSet<FRealtimeMeshBufferSetKey> DirtyBufferSets;
						bool bAllDirty;
						{
							FScopeLock StateLock(&State.Lock);
							DirtyBufferSets = MoveTemp(State.DirtyBufferSets);
							State.DirtyBufferSets.Reset();
							bAllDirty = State.bAllDirty;
							State.bAllDirty = false;
							State.Extracted.Reset();
						}

						if (ThisShared->LODs.IsValidIndex(0))
						{
							// Every buffer set is asked once and its answer kept, so an override of GenerateComplexCollision
							// can give collision to a buffer set no section of which has the collision flag.
							ThisShared->LODs[0]->ProcessBufferSetsAs<FRealtimeMeshBufferSetManaged>(AccessContext, [&](const FRealtimeMeshBufferSetManaged& BufferSet)
							{
								FCollisionSignature Signature = MakeCollisionSignature(AccessContext, BufferSet);
								const FRealtimeMeshBufferSetKey& BufferSetKey = BufferSet.GetKey(AccessContext);

								bool bReuse = false;
								TSharedPtr<FRealtimeMeshCookedTriMeshData> Reusable;
								{
									FScopeLock StateLock(&State.Lock);
									const FRealtimeMeshManagedCollisionState::FCookedBufferSet* Cached = State.Cooked.Find(BufferSetKey);
									if (!bAllDirty && !DirtyBufferSets.Contains(BufferSetKey) && Cached && Cached->Signature == Signature && Cached->bWithUVs == bWithUVs)
									{
										bReuse = true;
										Reusable = Cached->Cooked;
									}
								}

								FRealtimeMeshCollisionMesh Mesh;
								bool bHasMesh;
								if (bReuse)
								{
									bHasMesh = Reusable.IsValid();
									if (bHasMesh)
									{
										URealtimeMeshCollisionTools::SetCookedMesh(Mesh, Reusable);
									}
								}
								else
								{
									bHasMesh = BufferSet.GenerateComplexCollision(AccessContext, Mesh);
									if (bHasMesh)
									{
										RMC_COLLISION_STAT(State, BufferSetsRead, 1);
									}
								}

								if (bHasMesh || !Signature.IsEmpty())
								{
									FScopeLock StateLock(&State.Lock);
									State.Extracted.Add(BufferSetKey, Signature);
								}
								const int32 MeshIndex = bHasMesh ? OutComplexGeometry.Add(MoveTemp(Mesh)) : INDEX_NONE;
								BufferSetMeshes.Add({ BufferSetKey, MoveTemp(Signature), MeshIndex });
							});
						}
					}

#if RMC_COLLISION_TEST_HOOKS
					RunRebuildCookHook(*ThisShared);
					for (const int32 MeshIndex : CollisionData->ComplexGeometry.GetMeshIDsNeedingCook())
					{
						RMC_COLLISION_STAT(State, TriangleMeshesCooked, CollisionData->ComplexGeometry.GetByIndex(MeshIndex).GetVertices().Num() > 0 ? 1 : 0);
					}
#endif
					{
						Diagnostics::FScopedCollisionTimer CookTimer(Diagnostics::ECollisionPhase::Cook);
						CookCollision(*CollisionData);
					}

					// Keep the new cooks on the stored geometry so the next update reuses them, unless it
					// changed meanwhile.
					if (StoredMeshesNeedingCook.Num() > 0 || StoredHullsNeedingCook.Num() > 0)
					{
						FRealtimeMeshScopeGuardWrite ScopeGuard(ThisShared->Context);
						if (ThisShared->CollisionGeometryRevision == ComplexGeometryRevision)
						{
							for (const int32 Index : StoredMeshesNeedingCook)
							{
								URealtimeMeshCollisionTools::ShareCookedMesh(CollisionData->ComplexGeometry.GetByIndex(StoredToCollisionIndex.FindChecked(Index)), ThisShared->ComplexGeometry.GetByIndex(Index));
							}
						}
						if (ThisShared->CollisionGeometryRevision == SimpleGeometryRevision)
						{
							for (const int32 Index : StoredHullsNeedingCook)
							{
								URealtimeMeshCollisionTools::ShareCookedMesh(CollisionData->SimpleGeometry.ConvexHulls.GetByIndex(Index), ThisShared->SimpleGeometry.ConvexHulls.GetByIndex(Index));
							}
						}
					}

					// Keep every buffer set's answer for the next rebuild. A buffer set changed since it was read is in
					// DirtyBufferSets again, which the next rebuild checks before it reuses anything.
					{
						FScopeLock StateLock(&State.Lock);
						TMap<FRealtimeMeshBufferSetKey, FRealtimeMeshManagedCollisionState::FCookedBufferSet> Cooked;
						Cooked.Reserve(BufferSetMeshes.Num());
						for (FBufferSetMesh& BufferSetMesh : BufferSetMeshes)
						{
							FRealtimeMeshManagedCollisionState::FCookedBufferSet& Entry = Cooked.Add(BufferSetMesh.Key);
							Entry.Signature = MoveTemp(BufferSetMesh.Signature);
							Entry.Cooked = BufferSetMesh.MeshIndex != INDEX_NONE ? CollisionData->ComplexGeometry.GetByIndex(BufferSetMesh.MeshIndex).GetCooked() : nullptr;
							Entry.bWithUVs = bWithUVs;
						}
						State.Cooked = MoveTemp(Cooked);
					}

					auto CollisionUpdateFuture = ThisShared->UpdateCollision(MoveTemp(*CollisionData), UpdateKey);

					ContinueOnGameThread(MoveTemp(CollisionUpdateFuture), [ResultPromise = MoveTemp(ResultPromise), FinishRebuild](TFuture<ERealtimeMeshCollisionUpdateResult>&& Result) mutable
					{
						FinishRebuild(MoveTemp(ResultPromise), Result.Get());
					});
				}
				else
				{
					DoOnGameThread([ResultPromise = MoveTemp(ResultPromise), FinishRebuild]() mutable
					{
						FinishRebuild(MoveTemp(ResultPromise), ERealtimeMeshCollisionUpdateResult::Ignored);
					});
				}
			});
		}
		FRealtimeMesh::ProcessEndOfFrameUpdates();
	}
}


namespace
{
	// Forwards a future's result to a Blueprint completion delegate (captured by value).
	template <typename TStatus, typename TDelegate>
	void ExecuteCallbackOnCompletion(TFuture<TStatus>&& Future, const TDelegate& Callback)
	{
		Future.Next([Callback](TStatus Status)
		{
			(void)Callback.ExecuteIfBound(Status);
		});
	}
}


URealtimeMeshManaged::URealtimeMeshManaged(const FObjectInitializer& ObjectInitializer)
	: URealtimeMesh(ObjectInitializer)
	, bShouldSerializeMeshData(true)
{
}

void URealtimeMeshManaged::Serialize(FArchive& Ar)
{
	// Bypasses URealtimeMesh::Serialize to keep the existing Managed asset layout (UObject bytes,
	// then version-gated bShouldSerializeMeshData, then optional mesh data). Super would write the mesh twice.
	UObject::Serialize(Ar);

	if (Ar.IsLoading())
	{
		RebuildSlotNameLookup();
	}

	if (!IsTemplate())
	{
		Ar.UsingCustomVersion(RealtimeMesh::FRealtimeMeshVersion::GUID);

		bool bShouldSerializeData = bShouldSerializeMeshData;
		if (Ar.CustomVer(RealtimeMesh::FRealtimeMeshVersion::GUID) >= RealtimeMesh::FRealtimeMeshVersion::SupportOptionalDataSerialization)
		{
			Ar << bShouldSerializeData;
			if (Ar.IsLoading())
			{
				bShouldSerializeMeshData = bShouldSerializeData;
			}
		}
		else
		{
			bShouldSerializeData = true;
		}

		if (bShouldSerializeData)
		{
			GetMesh()->Serialize(Ar, this);
		}
	}
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::CreateSection(const FRealtimeMeshSectionKey& SectionKey,
	const FRealtimeMeshSectionConfig& Config, const FRealtimeMeshStreamRange& StreamRange, bool bShouldCreateCollision)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetManaged>(SectionKey,
		[SectionKey, Config, StreamRange](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetManaged& BufferSet)
	{
		BufferSet.CreateOrUpdateSection(UpdateContext, SectionKey, Config, StreamRange);
	});

	UpdateBuilder.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
		[bShouldCreateCollision](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSectionManaged& Section)
	{
		Section.SetShouldCreateCollision(UpdateContext, bShouldCreateCollision);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::UpdateSectionConfig(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config, bool bShouldCreateCollision)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[Config, bShouldCreateCollision](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSectionManaged& Section)
	{
		Section.UpdateConfig(UpdateContext, Config);
		Section.SetShouldCreateCollision(UpdateContext, bShouldCreateCollision);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::UpdateSectionConfigKeepCollision(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[Config](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSectionManaged& Section)
	{
		Section.UpdateConfig(UpdateContext, Config);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::UpdateBufferSetConfig(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& Config)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddBufferSetTask(BufferSetKey,
	[Config](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSet& BufferSet)
	{
		BufferSet.UpdateConfig(UpdateContext, Config);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::UpdateSectionRange(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshStreamRange& StreamRange)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[StreamRange](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSectionManaged& Section)
	{
		Section.UpdateStreamRange(UpdateContext, StreamRange);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

TArray<FRealtimeMeshBufferSetKey> URealtimeMeshManaged::GetBufferSets(const FRealtimeMeshLODKey& LODKey) const
{
	FRealtimeMeshAccessor Accessor;

	TArray<FRealtimeMeshBufferSetKey> BufferSets;

	Accessor.AddLODTask<FRealtimeMeshLODManaged>(LODKey,
	[&BufferSets](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshLODManaged& LOD)
	{
		BufferSets = LOD.GetBufferSetKeys(LockContext).Array();
	});

	Accessor.Execute(GetManagedMeshData());

	return BufferSets;
}

bool URealtimeMeshManaged::HasBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey) const
{
	bool bExists = false;

	// A mesh task, not a buffer set task: a missing buffer set is an answer here, not an error to log.
	FRealtimeMeshAccessor Accessor;
	Accessor.AddMeshTask([&bExists, BufferSetKey](const FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh)
	{
		bExists = Mesh.GetBufferSet(LockContext, BufferSetKey).IsValid();
	});
	Accessor.Execute(GetManagedMeshData());

	return bExists;
}

bool URealtimeMeshManaged::HasSection(const FRealtimeMeshSectionKey& SectionKey) const
{
	bool bExists = false;

	FRealtimeMeshAccessor Accessor;
	Accessor.AddMeshTask([&bExists, SectionKey](const FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh)
	{
		bExists = Mesh.GetSection(LockContext, SectionKey).IsValid();
	});
	Accessor.Execute(GetManagedMeshData());

	return bExists;
}

TArray<FRealtimeMeshLODKey> URealtimeMeshManaged::GetLODs() const
{
	FRealtimeMeshAccessor Accessor;

	TArray<FRealtimeMeshLODKey> LODKeys;

	Accessor.AddMeshTask([&LODKeys](const FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh)
	{
		const int32 NumLODs = Mesh.GetNumLODs(LockContext);
		LODKeys.Reserve(NumLODs);

		for (int32 LODIndex = 0; LODIndex < NumLODs; LODIndex++)
		{
			LODKeys.Add(FRealtimeMeshLODKey(LODIndex));
		}
	});

	Accessor.Execute(GetManagedMeshData());

	return LODKeys;
}

TArray<FRealtimeMeshSectionKey> URealtimeMeshManaged::GetSectionsInBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey)
{
	FRealtimeMeshAccessor Accessor;

	TArray<FRealtimeMeshSectionKey> Sections;

	Accessor.AddBufferSetTask<FRealtimeMeshBufferSetManaged>(BufferSetKey,
	[&Sections](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetManaged& BufferSet)
	{
		Sections = BufferSet.GetSectionKeys(LockContext).Array();
	});

	Accessor.Execute(GetManagedMeshData());

	return Sections;
}

void URealtimeMeshManaged::CreateSection(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config, const FRealtimeMeshStreamRange& StreamRange,
	bool bShouldCreateCollision, const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(CreateSection(SectionKey, Config, StreamRange, bShouldCreateCollision), CompletionCallback);
}

void URealtimeMeshManaged::UpdateSectionConfig(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config, bool bShouldCreateCollision,
	const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(UpdateSectionConfig(SectionKey, Config, bShouldCreateCollision), CompletionCallback);
}

void URealtimeMeshManaged::UpdateSectionConfigKeepCollision(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config,
	const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(UpdateSectionConfigKeepCollision(SectionKey, Config), CompletionCallback);
}

void URealtimeMeshManaged::UpdateBufferSetConfig(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& Config,
	const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(UpdateBufferSetConfig(BufferSetKey, Config), CompletionCallback);
}

FRealtimeMeshBufferSetConfig URealtimeMeshManaged::GetBufferSetConfig(const FRealtimeMeshBufferSetKey& BufferSetKey) const
{
	FRealtimeMeshBufferSetConfig Config;

	FRealtimeMeshAccessor Accessor;
	Accessor.AddBufferSetTask(BufferSetKey,
	[&Config](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSet& BufferSet)
	{
		Config = BufferSet.GetConfig(LockContext);
	});
	Accessor.Execute(GetManagedMeshData());

	return Config;
}

void URealtimeMeshManaged::RemoveSection(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(RemoveSection(SectionKey), CompletionCallback);
}

void URealtimeMeshManaged::RemoveBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(RemoveBufferSet(BufferSetKey), CompletionCallback);
}

TArray<FRealtimeMeshBufferSetKey> URealtimeMeshManaged::GetSectionGroups(const FRealtimeMeshLODKey& LODKey) const
{
	return GetBufferSets(LODKey);
}

TArray<FRealtimeMeshSectionKey> URealtimeMeshManaged::GetSectionsInGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey)
{
	return GetSectionsInBufferSet(SectionGroupKey);
}

void URealtimeMeshManaged::RemoveSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const FRealtimeMeshManagedCompletionCallback& OnComplete)
{
	RemoveBufferSet(SectionGroupKey, OnComplete);
}

FRealtimeMeshSectionConfig URealtimeMeshManaged::GetSectionConfig(const FRealtimeMeshSectionKey& SectionKey) const
{
	FRealtimeMeshSectionConfig Config;

	FRealtimeMeshAccessor Accessor;
	Accessor.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[&Config](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSectionManaged& Section)
	{
		Config = Section.GetConfig(LockContext);
	});
	Accessor.Execute(GetManagedMeshData());

	return Config;
}

bool URealtimeMeshManaged::IsSectionVisible(const FRealtimeMeshSectionKey& SectionKey) const
{
	bool bIsVisible = false;

	FRealtimeMeshAccessor Accessor;
	Accessor.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[&bIsVisible](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSectionManaged& Section)
	{
		bIsVisible = Section.IsVisible(LockContext);
	});
	Accessor.Execute(GetManagedMeshData());

	return bIsVisible;
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::SetSectionVisibility(const FRealtimeMeshSectionKey& SectionKey, bool bIsVisible)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[bIsVisible](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSectionManaged& Section)
	{
		Section.SetVisibility(UpdateContext, bIsVisible);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

void URealtimeMeshManaged::SetSectionVisibility(const FRealtimeMeshSectionKey& SectionKey, bool bIsVisible, const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(SetSectionVisibility(SectionKey, bIsVisible), CompletionCallback);
}

bool URealtimeMeshManaged::IsSectionCastingShadow(const FRealtimeMeshSectionKey& SectionKey) const
{
	bool bIsCastingShadow = false;

	FRealtimeMeshAccessor Accessor;
	Accessor.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[&bIsCastingShadow](const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSectionManaged& Section)
	{
		bIsCastingShadow = Section.IsCastingShadow(LockContext);
	});
	Accessor.Execute(GetManagedMeshData());

	return bIsCastingShadow;
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::SetSectionCastShadow(const FRealtimeMeshSectionKey& SectionKey, bool bCastShadow)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddSectionTask<FRealtimeMeshSectionManaged>(SectionKey,
	[bCastShadow](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSectionManaged& Section)
	{
		Section.SetCastShadow(UpdateContext, bCastShadow);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

void URealtimeMeshManaged::SetSectionCastShadow(const FRealtimeMeshSectionKey& SectionKey, bool bCastShadow, const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(SetSectionCastShadow(SectionKey, bCastShadow), CompletionCallback);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::RemoveSection(const FRealtimeMeshSectionKey& SectionKey)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddBufferSetTask<FRealtimeMeshBufferSetManaged>(SectionKey,
	[SectionKey](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSetManaged& BufferSet)
	{
		BufferSet.RemoveSection(UpdateContext, SectionKey);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::RemoveBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey)
{
	FRealtimeMeshUpdateBuilder UpdateBuilder;

	UpdateBuilder.AddLODTask<FRealtimeMeshLODManaged>(BufferSetKey,
	[BufferSetKey](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODManaged& LOD)
	{
		LOD.RemoveBufferSet(UpdateContext, BufferSetKey);
	});

	return UpdateBuilder.Commit(GetManagedMeshData());
}

void URealtimeMeshManaged::ProcessDistanceField(TFunctionRef<void(const FRealtimeMeshDistanceField&)> ProcessFunc) const
{
	return GetManagedMeshData()->ProcessDistanceField(ProcessFunc);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::SetDistanceField(FRealtimeMeshDistanceField&& InDistanceField)
{
	FRealtimeMeshUpdateContext UpdateContext(GetMesh());
	GetManagedMeshData()->SetDistanceField(UpdateContext, MoveTemp(InDistanceField));
	return UpdateContext.Commit();
}

void URealtimeMeshManaged::SetDistanceField(const FRealtimeMeshDistanceField& InDistanceField, const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	FRealtimeMeshDistanceField Copy(InDistanceField);
	ExecuteCallbackOnCompletion(SetDistanceField(MoveTemp(Copy)), CompletionCallback);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::ClearDistanceField()
{
	FRealtimeMeshUpdateContext UpdateContext(GetMesh());
	GetManagedMeshData()->ClearDistanceField(UpdateContext);
	return UpdateContext.Commit();
}

const FRealtimeMeshCardRepresentation* URealtimeMeshManaged::GetCardRepresentation(const FRealtimeMeshLockContext& LockContext) const
{
	return GetManagedMeshData()->GetCardRepresentation(LockContext);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::SetCardRepresentation(FRealtimeMeshCardRepresentation&& InCardRepresentation)
{
	FRealtimeMeshUpdateContext UpdateContext(GetMesh());
	GetManagedMeshData()->SetCardRepresentation(UpdateContext, MoveTemp(InCardRepresentation));
	return UpdateContext.Commit();
}

void URealtimeMeshManaged::SetCardRepresentation(const FRealtimeMeshCardRepresentation& InCardRepresentation, const FRealtimeMeshManagedCompletionCallback& CompletionCallback)
{
	FRealtimeMeshCardRepresentation Copy(InCardRepresentation);
	ExecuteCallbackOnCompletion(SetCardRepresentation(MoveTemp(Copy)), CompletionCallback);
}

TFuture<ERealtimeMeshProxyUpdateStatus> URealtimeMeshManaged::ClearCardRepresentation()
{
	FRealtimeMeshUpdateContext UpdateContext(GetMesh());
	GetManagedMeshData()->ClearCardRepresentation(UpdateContext);
	return UpdateContext.Commit();
}

bool URealtimeMeshManaged::HasCustomComplexMeshGeometry() const
{
	return GetManagedMeshData()->HasCustomComplexMeshGeometry();
}

TFuture<ERealtimeMeshCollisionUpdateResult> URealtimeMeshManaged::ClearCustomComplexMeshGeometry()
{
	return GetManagedMeshData()->ClearCustomComplexMeshGeometry();
}

TFuture<ERealtimeMeshCollisionUpdateResult> URealtimeMeshManaged::SetCustomComplexMeshGeometry(FRealtimeMeshComplexGeometry&& InComplexMeshGeometry)
{
	return GetManagedMeshData()->SetCustomComplexMeshGeometry(MoveTemp(InComplexMeshGeometry));
}

TFuture<ERealtimeMeshCollisionUpdateResult> URealtimeMeshManaged::SetCustomComplexMeshGeometry(const FRealtimeMeshComplexGeometry& InComplexMeshGeometry)
{
	return GetManagedMeshData()->SetCustomComplexMeshGeometry(InComplexMeshGeometry);
}

void URealtimeMeshManaged::ProcessCustomComplexMeshGeometry(TFunctionRef<void(const FRealtimeMeshComplexGeometry&)> ProcessFunc) const
{
	return GetManagedMeshData()->ProcessCustomComplexMeshGeometry(ProcessFunc);
}

TFuture<ERealtimeMeshCollisionUpdateResult> URealtimeMeshManaged::EditCustomComplexMeshGeometry(TFunctionRef<void(FRealtimeMeshComplexGeometry&)> EditFunc)
{
	return GetManagedMeshData()->EditCustomComplexMeshGeometry(EditFunc);
}

FRealtimeMeshCollisionConfiguration URealtimeMeshManaged::GetCollisionConfig() const
{
	return GetManagedMeshData()->GetCollisionConfig();
}

TFuture<ERealtimeMeshCollisionUpdateResult> URealtimeMeshManaged::SetCollisionConfig(const FRealtimeMeshCollisionConfiguration& InCollisionConfig)
{
	return GetManagedMeshData()->SetCollisionConfig(InCollisionConfig);
}

void URealtimeMeshManaged::SetCollisionConfig(const FRealtimeMeshCollisionConfiguration& InCollisionConfig, const FRealtimeMeshManagedCollisionCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(SetCollisionConfig(InCollisionConfig), CompletionCallback);
}

FRealtimeMeshSimpleGeometry URealtimeMeshManaged::GetSimpleGeometry() const
{
	return GetManagedMeshData()->GetSimpleGeometry();
}

TFuture<ERealtimeMeshCollisionUpdateResult> URealtimeMeshManaged::SetSimpleGeometry(const FRealtimeMeshSimpleGeometry& InSimpleGeometry)
{
	return GetManagedMeshData()->SetSimpleGeometry(InSimpleGeometry);
}

void URealtimeMeshManaged::SetSimpleGeometry(const FRealtimeMeshSimpleGeometry& InSimpleGeometry, const FRealtimeMeshManagedCollisionCompletionCallback& CompletionCallback)
{
	ExecuteCallbackOnCompletion(SetSimpleGeometry(InSimpleGeometry), CompletionCallback);
}

void URealtimeMeshManaged::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

	if (!IsTemplate())
	{
		StaticCastSharedPtr<FRealtimeMeshManaged>(MeshRef)->MarkCollisionDirtyNoCallback();
	}
}

void URealtimeMeshManaged::PostLoad()
{
	Super::PostLoad();

	// BodySetup is transient, so cook the loaded collision once here or a saved mesh would have
	// no collision until its first runtime edit.
	if (!IsTemplate())
	{
		GetManagedMeshData()->MarkCollisionDirtyNoCallback();
	}
}

#undef LOCTEXT_NAMESPACE
