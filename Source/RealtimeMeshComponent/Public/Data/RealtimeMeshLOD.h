// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMeshBufferSet.h"
#include "Core/RealtimeMeshLODConfig.h"

namespace RealtimeMesh
{
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshLOD : public TSharedFromThis<FRealtimeMeshLOD>
	{
	protected:
		const FRealtimeMeshContextRef Context;
		const FRealtimeMeshLODKey Key;
		TSet<FRealtimeMeshBufferSetRef, FRealtimeMeshBufferSetRefKeyFuncs> BufferSets;
		FRealtimeMeshLODConfig Config;
		FRealtimeMeshBounds Bounds;

	public:
		FRealtimeMeshLOD(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshLODKey& InKey);
		virtual ~FRealtimeMeshLOD() = default;

		const FRealtimeMeshLODKey& GetKey(const FRealtimeMeshLockContext& LockContext) const { return Key; }
		bool HasBufferSets(const FRealtimeMeshLockContext& LockContext) const;
		
		FRealtimeMeshLODConfig GetConfig(const FRealtimeMeshLockContext& LockContext) const { return Config; }

		template <typename BufferSetType>
		TSharedPtr<BufferSetType> GetBufferSetAs(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetKey& BufferSetKey) const
		{
			return StaticCastSharedPtr<BufferSetType>(GetBufferSet(LockContext, BufferSetKey));
		}

		FRealtimeMeshBufferSetPtr GetBufferSet(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetKey& BufferSetKey) const;

		
		template<typename BufferSetType, typename FuncType>
		void ProcessBufferSetsAs(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			// LockContext means the guard is already held; this only asserts it in debug builds.
			FRealtimeMeshScopeGuardReadCheck LockCheck(Context->GetGuard());
			for (const auto& BufferSet : BufferSets)
			{
				::Invoke(ProcessFunc, static_cast<const BufferSetType&>(*BufferSet));
			}
		}

		template<typename FuncType>
		void ProcessBufferSets(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			FRealtimeMeshScopeGuardReadCheck LockCheck(Context->GetGuard());
			for (const auto& BufferSet : BufferSets)
			{
				::Invoke(ProcessFunc, static_cast<const FRealtimeMeshBufferSet&>(*BufferSet));
			}
		}


		
		TOptional<FBoxSphereBounds3f> GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const;

		// Replaces the config and clears the bounds; buffer sets stay. Flags no dirty tree.
		void Initialize(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshLODConfig& InConfig);
		void Reset(FRealtimeMeshUpdateContext& UpdateContext);

		void UpdateConfig(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshLODConfig& InConfig);

		void CreateOrUpdateBufferSet(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& InConfig);
		void RemoveBufferSet(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetKey& BufferSetKey);

		bool Serialize(FArchive& Ar);

		void InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext);

		TSet<FRealtimeMeshBufferSetKey> GetBufferSetKeys(const FRealtimeMeshLockContext& LockContext) const;

		void FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext);

	protected:

		void MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext);

	public:
		UE_DEPRECATED(5.8, "Use CreateOrUpdateBufferSet.")
		void CreateOrUpdateSectionGroup(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetKey& SectionGroupKey, const FRealtimeMeshBufferSetConfig& InConfig)
		{
			CreateOrUpdateBufferSet(UpdateContext, SectionGroupKey, InConfig);
		}

		UE_DEPRECATED(5.8, "Use RemoveBufferSet.")
		void RemoveSectionGroup(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshBufferSetKey& SectionGroupKey) { RemoveBufferSet(UpdateContext, SectionGroupKey); }

		UE_DEPRECATED(5.8, "Use GetBufferSetKeys.")
		TSet<FRealtimeMeshBufferSetKey> GetSectionGroupKeys(const FRealtimeMeshLockContext& LockContext) const { return GetBufferSetKeys(LockContext); }

		UE_DEPRECATED(5.8, "Use HasBufferSets.")
		bool HasSectionGroups(const FRealtimeMeshLockContext& LockContext) const { return HasBufferSets(LockContext); }

		UE_DEPRECATED(5.8, "Use GetBufferSet.")
		FRealtimeMeshBufferSetPtr GetSectionGroup(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetKey& SectionGroupKey) const { return GetBufferSet(LockContext, SectionGroupKey); }

		template <typename SectionGroupType>
		UE_DEPRECATED(5.8, "Use GetBufferSetAs.")
		TSharedPtr<SectionGroupType> GetSectionGroupAs(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetKey& SectionGroupKey) const
		{
			return GetBufferSetAs<SectionGroupType>(LockContext, SectionGroupKey);
		}

		template<typename SectionGroupType, typename FuncType>
		UE_DEPRECATED(5.8, "Use ProcessBufferSetsAs.")
		void ProcessSectionGroupsAs(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			ProcessBufferSetsAs<SectionGroupType>(LockContext, MoveTemp(ProcessFunc));
		}

		template<typename FuncType>
		UE_DEPRECATED(5.8, "Use ProcessBufferSets.")
		void ProcessSectionGroups(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			ProcessBufferSets(LockContext, MoveTemp(ProcessFunc));
		}

	protected:
		UE_DEPRECATED(5.8, "Use BufferSets.")
		TSet<FRealtimeMeshBufferSetRef, FRealtimeMeshBufferSetRefKeyFuncs>& SectionGroups = BufferSets;
	};
}
