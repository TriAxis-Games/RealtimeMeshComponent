// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMeshData.h"
#include "RealtimeMeshLOD.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"


namespace RealtimeMesh
{

	enum class ERealtimeMeshLockMode : uint8
	{
		None,
		Read,
		Write,
	};

	/**
	 * Proof that the mesh lock is held: the guard of the mesh it was taken on and in which mode. Functions taking one
	 * read or change that mesh's data without locking again. FRealtimeMeshAccessContext holds the read lock and
	 * FRealtimeMeshUpdateContext the write lock (until it commits).
	 */
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshLockContext
	{
		/** Whether this context holds Guard in at least RequiredMode (a write lock also allows reading). */
		bool Covers(const FRealtimeMeshGuard& Guard, ERealtimeMeshLockMode RequiredMode) const
		{
			return LockedGuard == &Guard && LockMode >= RequiredMode;
		}

		/** The guard this context locked; null for a context made with the default constructor, which records none. */
		const FRealtimeMeshGuard* GetGuard() const { return LockedGuard; }
		ERealtimeMeshLockMode GetLockMode() const { return LockMode; }

	protected:
		FRealtimeMeshLockContext() = default;
		FRealtimeMeshLockContext(const FRealtimeMeshGuard& InGuard, ERealtimeMeshLockMode InLockMode)
			: LockedGuard(&InGuard)
			, LockMode(InLockMode)
		{
		}
		UE_NONCOPYABLE(FRealtimeMeshLockContext);

		/** For a context that released its lock before it is destroyed. */
		void ClearLockMode() { LockMode = ERealtimeMeshLockMode::None; }

	private:
		const FRealtimeMeshGuard* LockedGuard = nullptr;
		ERealtimeMeshLockMode LockMode = ERealtimeMeshLockMode::None;

		// Lets tests give a context another mode, to check that accessors and mutators verify it.
		friend struct FRealtimeMeshLockContextTestAccess;
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshAccessContext : public FRealtimeMeshLockContext
	{
		FRealtimeMeshScopeGuardRead ReadGuard;
		FRealtimeMeshContextRef Resources;

		FRealtimeMeshAccessContext(const TSharedRef<const FRealtimeMesh>& InMesh);

		FRealtimeMeshAccessContext(const FRealtimeMeshContextRef& InResources);

		UE_NONCOPYABLE(FRealtimeMeshAccessContext);
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshStructuredDirtyTree
	{
	private:
		struct BufferSetEntry
		{
			TSet<int32> Sections;        // section slot indices
			bool bDirty;
		};

		struct LODEntry
		{
			TMap<int32, BufferSetEntry> BufferSets;  // keyed by buffer-set slot index
			bool bDirty;
		};


		TFixedLODArray<LODEntry> DirtyTree;

	public:
		FRealtimeMeshStructuredDirtyTree()
		{
			DirtyTree.SetNum(REALTIME_MESH_MAX_LODS);
		}

		void Flag(const FRealtimeMeshLODKey& LODKey)
		{
			DirtyTree[LODKey].bDirty = true;
		}

		void Flag(const FRealtimeMeshBufferSetKey& BufferSetKey)
		{
			DirtyTree[BufferSetKey.LOD()].BufferSets.FindOrAdd(BufferSetKey.Index()).bDirty = true;
		}

		void Flag(const FRealtimeMeshSectionKey& SectionKey)
		{
			// Bucketed by the section key's cached buffer-set slot.
			DirtyTree[SectionKey.LOD()].BufferSets.FindOrAdd(SectionKey.BufferSet().Index()).Sections.Add(SectionKey.Index());
		}

		bool IsDirty(const FRealtimeMeshLODKey& LODKey, bool bIncludeChildren = true) const
		{
			auto& LODEntry = DirtyTree[LODKey];
			return LODEntry.bDirty || (bIncludeChildren && !LODEntry.BufferSets.IsEmpty());
		}

		bool IsDirty(const FRealtimeMeshBufferSetKey& BufferSet, bool bIncludeChildren = true) const
		{
			if (auto* BufferSetEntry = DirtyTree[BufferSet.LOD()].BufferSets.Find(BufferSet.Index()))
			{
				return BufferSetEntry->bDirty || (bIncludeChildren && !BufferSetEntry->Sections.IsEmpty());
			}
			return false;
		}

		bool IsDirty(const FRealtimeMeshSectionKey& SectionKey) const
		{
			if (auto* BufferSetEntry = DirtyTree[SectionKey.LOD()].BufferSets.Find(SectionKey.BufferSet().Index()))
			{
				return BufferSetEntry->Sections.Contains(SectionKey.Index());
			}
			return false;
		}

		/**
		 * BufferSetSlot is INDEX_NONE for LOD-level dirt, else the slot of a dirty buffer set
		 * (flagged directly or via a section). The caller resolves slots back to full keys.
		 */
		void ForEachDirtyEntry(TFunctionRef<void(int32 LODIndex, int32 BufferSetSlot)> Visitor) const
		{
			for (int32 LODIndex = 0; LODIndex < DirtyTree.Num(); LODIndex++)
			{
				const LODEntry& Entry = DirtyTree[LODIndex];
				if (Entry.bDirty)
				{
					Visitor(LODIndex, INDEX_NONE);
				}
				for (const auto& GroupPair : Entry.BufferSets)
				{
					if (GroupPair.Value.bDirty || !GroupPair.Value.Sections.IsEmpty())
					{
						Visitor(LODIndex, GroupPair.Key);
					}
				}
			}
		}

	};

	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshStructuredStreamDirtyTree
	{
	private:
		TMap<FRealtimeMeshBufferSetKey, TSet<FRealtimeMeshStreamKey>> DirtyStreams;

	public:

		void Flag(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamKey& StreamKey)
		{
			DirtyStreams.FindOrAdd(BufferSetKey).Add(StreamKey);
		}

		bool HasDirtyStreams(const FRealtimeMeshBufferSetKey& BufferSet) const
		{
			const TSet<FRealtimeMeshStreamKey>* Found = DirtyStreams.Find(BufferSet);
			return Found != nullptr && !Found->IsEmpty();
		}

		bool HasAnyDirtyStreams(const FRealtimeMeshLODKey& LODKey) const
		{
			for (const auto& Pair : DirtyStreams)
			{
				if (Pair.Key.LOD() == LODKey && !Pair.Value.IsEmpty())
				{
					return true;
				}
			}
			return false;
		}

		const TSet<FRealtimeMeshStreamKey>& GetDirtyStreams(const FRealtimeMeshBufferSetKey& BufferSet) const
		{
			return DirtyStreams.FindChecked(BufferSet);
		}

		void ForEachDirtyGroup(TFunctionRef<void(const FRealtimeMeshBufferSetKey&)> Visitor) const
		{
			for (const auto& Pair : DirtyStreams)
			{
				if (!Pair.Value.IsEmpty())
				{
					Visitor(Pair.Key);
				}
			}
		}
	};

	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshSectionRangeDirtyTree
	{
	private:
		TSet<FRealtimeMeshSectionKey> Dirty;

	public:

		void Flag(const FRealtimeMeshSectionKey& SectionKey)
		{
			Dirty.Add(SectionKey);
		}

		bool IsDirty(const FRealtimeMeshSectionKey& SectionKey) const
		{
			return Dirty.Contains(SectionKey);
		}

		// Linear scans are fine: the set only holds sections changed in the current batch.
		bool IsDirty(const FRealtimeMeshBufferSetKey& BufferSetKey) const
		{
			for (const FRealtimeMeshSectionKey& SectionKey : Dirty)
			{
				if (SectionKey.BufferSet() == BufferSetKey)
				{
					return true;
				}
			}
			return false;
		}

		bool IsDirty(const FRealtimeMeshLODKey& LODKey) const
		{
			for (const FRealtimeMeshSectionKey& SectionKey : Dirty)
			{
				if (SectionKey.LOD() == LODKey)
				{
					return true;
				}
			}
			return false;
		}

		void ForEach(TFunctionRef<void(const FRealtimeMeshSectionKey&)> Visitor) const
		{
			for (const FRealtimeMeshSectionKey& SectionKey : Dirty)
			{
				Visitor(SectionKey);
			}
		}
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshUpdateState
	{
		FRealtimeMeshStructuredDirtyTree BoundsDirtyTree;
		FRealtimeMeshStructuredDirtyTree ConfigDirtyTree;
		FRealtimeMeshStructuredStreamDirtyTree StreamDirtyTree;
		FRealtimeMeshSectionRangeDirtyTree StreamRangeDirtyTree;

		uint32 bNeedsBoundsUpdate : 1;
		uint32 bNeedsCollisionUpdate : 1;
		uint32 bNeedsRenderProxyUpdate : 1;
		// Lets OnUpdateCommitted observers (e.g. net sync) see DF/card changes; payloads live on the mesh.
		uint32 bDistanceFieldDirty : 1;
		uint32 bCardRepresentationDirty : 1;

		FRealtimeMeshUpdateState()
			: bNeedsBoundsUpdate(false)
			, bNeedsCollisionUpdate(false)
			, bNeedsRenderProxyUpdate(false)
			, bDistanceFieldDirty(false)
			, bCardRepresentationDirty(false)
		{ }
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshUpdateContext : public FRealtimeMeshLockContext
	{
	private:
		FRealtimeMeshScopeGuardWrite WriteGuard;
		FRealtimeMeshProxyUpdateBuilder ProxyBuilder;
		FRealtimeMeshContextRef Resources;
		FRealtimeMeshUpdateStateRef UpdateState;
		TUniquePtr<FRHICommandList> RHICmdList;
		// RHICmdList is created lazily, so it can't mark commit state; this ensures the destructor
		// finalizes exactly once even when nothing was recorded. Set once Commit finishes; the context
		// can't be changed after that.
		bool bCommitted;
		// Compared at Commit to decide whether OnBoundsChanged fires.
		TOptional<FBoxSphereBounds3f> BoundsAtStart;
		// False when the mesh was gone at construction: UpdateState is then a base state, not the owner's type.
		bool bStateFromOwner;
		// States of the types asked for through GetState<T>() without an owner, keyed per type. Never read.
		TMap<const void*, FRealtimeMeshUpdateStateRef> DiscardedStates;

	public:
		FRealtimeMeshUpdateContext(const TSharedRef<FRealtimeMesh>& InMesh);

		FRealtimeMeshUpdateContext(const FRealtimeMeshContextRef& InResources);

		~FRealtimeMeshUpdateContext();

		UE_NONCOPYABLE(FRealtimeMeshUpdateContext)

		bool ShouldUpdateProxy() const { return ProxyBuilder.IsValid(); }

		FRealtimeMeshProxyUpdateBuilder* GetProxyBuilder() { CheckNotCommitted(); return ProxyBuilder.IsValid()? &ProxyBuilder : nullptr; }
		operator FRealtimeMeshProxyUpdateBuilder& () { CheckNotCommitted(); return ProxyBuilder; }

		FRHICommandList& GetRHICmdList();

		FRealtimeMeshUpdateState& GetState() { CheckNotCommitted(); return *UpdateState; }
		template<typename UpdateStateType>
		UpdateStateType& GetState()
		{
			if (bStateFromOwner)
			{
				return static_cast<UpdateStateType&>(GetState());
			}
			// Without the mesh the owner's state type is unknown, and nothing this context records is ever
			// applied: hand out a discarded state of the asked type rather than downcast the base one.
			CheckNotCommitted();
			// Its address is the type's key. Not const: the linker may fold identical read-only data, which would give two
			// types one key (MSVC /Gw with /OPT:ICF, lld --icf=all).
			static uint8 TypeKey = 0;
			FRealtimeMeshUpdateStateRef* State = DiscardedStates.Find(&TypeKey);
			if (!State)
			{
				State = &DiscardedStates.Add(&TypeKey, MakeShared<UpdateStateType>());
			}
			return static_cast<UpdateStateType&>(**State);
		}


		/**
		 * Finalizes the update and sends it to the render proxy. Resolves NoProxy when the mesh has no
		 * render proxy, NoUpdate when nothing reached the proxy, Updated once the proxy has the change.
		 * Releases the write lock before broadcasting OnBoundsChanged. Call it at most once; the context
		 * can't be used to change the mesh afterwards (checked).
		 */
		TFuture<ERealtimeMeshProxyUpdateStatus> Commit();

	private:
		FRealtimeMeshUpdateContext(const FRealtimeMeshContextRef& InResources, const FRealtimeMeshPtr& InMesh);

		FORCEINLINE void CheckNotCommitted() const
		{
			checkf(!bCommitted, TEXT("FRealtimeMeshUpdateContext used after Commit()"));
		}
	};


	/**
	 * Shared task list for FRealtimeMeshAccessor and FRealtimeMeshUpdateBuilder. Holds no lock on
	 * purpose: builders can accumulate tasks across long async work, so the lock is only taken in
	 * Execute / Commit. Element accessors return mutable pointers even from a const parent, which
	 * is how the update builder's write tasks reach mutable elements.
	 */
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshTaskBuilderBase
	{
	public:
		using TaskFunctionType = TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMesh&)>;

	protected:
		TArray<TaskFunctionType> Tasks;

		FRealtimeMeshTaskBuilderBase() = default;
		UE_NONCOPYABLE(FRealtimeMeshTaskBuilderBase)

		// Called by derived classes from Execute / Commit once the lock is held.
		void RunTasks(FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh);

	public:
		~FRealtimeMeshTaskBuilderBase() = default;

		void AddMeshTask(TaskFunctionType&& Function);

		template <typename MeshType>
		void AddMeshTask(TUniqueFunction<void(FRealtimeMeshLockContext&, const MeshType&)>&& Function)
		{
			AddMeshTask([Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh)
			{
				Func(LockContext, static_cast<const MeshType&>(Mesh));
			});
		}

		void AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMeshLOD&)>&& Function);

		template <typename LODType>
		void AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const LODType&)>&& Function)
		{
			AddLODTask(LODKey, [Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshLOD& LOD)
			{
				Func(LockContext, static_cast<const LODType&>(LOD));
			});
		}

		void AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMeshBufferSet&)>&& Function);

		template <typename BufferSetType>
		void AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const BufferSetType&)>&& Function)
		{
			AddBufferSetTask(BufferSetKey, [Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSet& BufferSet)
			{
				Func(LockContext, static_cast<const BufferSetType&>(BufferSet));
			});
		}

		void AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMeshSection&)>&& Function);

		template <typename SectionType>
		void AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const SectionType&)>&& Function)
		{
			AddSectionTask(SectionKey, [Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSection& Section)
			{
				Func(LockContext, static_cast<const SectionType&>(Section));
			});
		}

		UE_DEPRECATED(5.8, "Use AddBufferSetTask.")
		void AddSectionGroupTask(const FRealtimeMeshBufferSetKey& SectionGroupKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMeshBufferSet&)>&& Function)
		{
			AddBufferSetTask(SectionGroupKey, MoveTemp(Function));
		}

		template <typename SectionGroupType>
		UE_DEPRECATED(5.8, "Use AddBufferSetTask.")
		void AddSectionGroupTask(const FRealtimeMeshBufferSetKey& SectionGroupKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const SectionGroupType&)>&& Function)
		{
			AddBufferSetTask<SectionGroupType>(SectionGroupKey, MoveTemp(Function));
		}
	};


	/** Read-only task accumulator. Execute runs every queued task under the read lock. */
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshAccessor : public FRealtimeMeshTaskBuilderBase
	{
	public:
		FRealtimeMeshAccessor() = default;

		void Execute(const TSharedRef<const FRealtimeMesh>& Mesh);
	};


	/*
	 *	Batches updates to LODs, buffer sets, sections, DF/cards and collision so they apply
	 *	under one write lock and one render-thread update. Commit runs every queued task and
	 *	publishes the proxy update. Read tasks (from the base) and write tasks can be mixed.
	 */
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshUpdateBuilder : public FRealtimeMeshTaskBuilderBase
	{
	public:
		FRealtimeMeshUpdateBuilder() = default;

		// Runs the tasks in one update context and commits it. A task whose LOD, buffer set or section doesn't exist
		// logs an error and is skipped; the others still apply, and the future reports their result.
		TFuture<ERealtimeMeshProxyUpdateStatus> Commit(const TSharedRef<FRealtimeMesh>& Mesh);

		// Unhide the inherited read-task overloads.
		using FRealtimeMeshTaskBuilderBase::AddMeshTask;
		using FRealtimeMeshTaskBuilderBase::AddLODTask;
		using FRealtimeMeshTaskBuilderBase::AddBufferSetTask;
		using FRealtimeMeshTaskBuilderBase::AddSectionTask;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		using FRealtimeMeshTaskBuilderBase::AddSectionGroupTask;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		// Write tasks. These downcast the base's lock context at run time, which is safe because
		// Commit always supplies an FRealtimeMeshUpdateContext.
		void AddMeshTask(TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMesh&)>&& Function);

		template <typename MeshType>
		void AddMeshTask(TUniqueFunction<void(FRealtimeMeshUpdateContext&, MeshType&)>&& Function)
		{
			AddMeshTask([Func = MoveTemp(Function)](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMesh& Mesh)
			{
				Func(UpdateContext, static_cast<MeshType&>(Mesh));
			});
		}

		void AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMeshLOD&)>&& Function);

		template <typename LODType>
		void AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, LODType&)>&& Function)
		{
			AddLODTask(LODKey, [Func = MoveTemp(Function)](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLOD& LOD)
			{
				Func(UpdateContext, static_cast<LODType&>(LOD));
			});
		}

		void AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMeshBufferSet&)>&& Function);

		template <typename BufferSetType>
		void AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, BufferSetType&)>&& Function)
		{
			AddBufferSetTask(BufferSetKey, [Func = MoveTemp(Function)](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshBufferSet& BufferSet)
			{
				Func(UpdateContext, static_cast<BufferSetType&>(BufferSet));
			});
		}

		void AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMeshSection&)>&& Function);

		template <typename SectionType>
		void AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, SectionType&)>&& Function)
		{
			AddSectionTask(SectionKey, [Func = MoveTemp(Function)](FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshSection& Section)
			{
				Func(UpdateContext, static_cast<SectionType&>(Section));
			});
		}

		UE_DEPRECATED(5.8, "Use AddBufferSetTask.")
		void AddSectionGroupTask(const FRealtimeMeshBufferSetKey& SectionGroupKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMeshBufferSet&)>&& Function)
		{
			AddBufferSetTask(SectionGroupKey, MoveTemp(Function));
		}

		template <typename SectionGroupType>
		UE_DEPRECATED(5.8, "Use AddBufferSetTask.")
		void AddSectionGroupTask(const FRealtimeMeshBufferSetKey& SectionGroupKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, SectionGroupType&)>&& Function)
		{
			AddBufferSetTask<SectionGroupType>(SectionGroupKey, MoveTemp(Function));
		}
	};
}
