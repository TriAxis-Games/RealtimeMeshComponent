// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMeshLOD.h"
#include "RealtimeMeshCollisionLibrary.h"
#include "RealtimeMeshUpdateBuilder.h"
#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"
#include "Data/RealtimeMeshShared.h"
#include "Async/Async.h"
#include "Core/RealtimeMeshConfig.h"
#include "Core/RealtimeMeshLODConfig.h"
#include "Core/RealtimeMeshMaterial.h"
#include "Mesh/RealtimeMeshCardRepresentation.h"
#include "Mesh/RealtimeMeshDistanceField.h"
#include "Mesh/RealtimeMeshNaniteResourcesInterface.h"

struct FTriMeshCollisionData;
class URealtimeMesh;

namespace RealtimeMesh
{
	struct FRealtimeMeshUpdateContext;
	struct IRealtimeMeshNaniteMeshResourcesImplementation;


	class REALTIMEMESHCOMPONENT_API FRealtimeMesh : public TSharedFromThis<FRealtimeMesh>
	{
	protected:
		const FRealtimeMeshContextRef Context;

		// Latest published proxy version, replaced on every Commit; older versions live while
		// scene proxies pin them. Guarded by RenderProxyLock.
		mutable FRealtimeMeshProxyPtr RenderProxy;
		mutable FCriticalSection RenderProxyLock;

		TFixedLODArray<FRealtimeMeshLODRef> LODs;
		FRealtimeMeshConfig Config;
		FRealtimeMeshBounds Bounds;



		FThreadSafeCounter CollisionUpdateVersionCounter;
	public:
		FRealtimeMesh(const FRealtimeMeshContextRef& InContext);
		virtual ~FRealtimeMesh();

		const FRealtimeMeshContextRef& GetContext() const { return Context; }

		int32 GetNumLODs(const FRealtimeMeshLockContext& LockContext) const;

		TOptional<FBoxSphereBounds3f> GetLocalBounds(const FRealtimeMeshLockContext& LockContext) const;

		FRealtimeMeshLODPtr GetLOD(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshLODKey LODKey) const;

		template <typename LODType>
		TSharedPtr<LODType> GetLODAs(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshLODKey LODKey) const
		{
			return StaticCastSharedPtr<LODType>(GetLOD(LockContext, LODKey));
		}

		template<typename LODType, typename FuncType>
		void ProcessLODsAs(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			// LockContext means the guard is already held; this only asserts it in debug builds.
			FRealtimeMeshScopeGuardReadCheck LockCheck(Context);
			for (const auto& LOD : LODs)
			{
				::Invoke(ProcessFunc, static_cast<const LODType&>(*LOD));
			}
		}

		template<typename FuncType>
		void ProcessLODs(const FRealtimeMeshLockContext& LockContext, FuncType ProcessFunc) const
		{
			FRealtimeMeshScopeGuardReadCheck LockCheck(Context);
			for (const auto& LOD : LODs)
			{
				::Invoke(ProcessFunc, static_cast<const FRealtimeMeshLOD&>(*LOD));
			}
		}



		
		FRealtimeMeshBufferSetPtr GetBufferSet(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshBufferSetKey BufferSetKey) const;
		
		template <typename BufferSetType>
		TSharedPtr<BufferSetType> GetBufferSetAs(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetKey& BufferSetKey) const
		{
			return StaticCastSharedPtr<BufferSetType>(GetBufferSet(LockContext, BufferSetKey));
		}
		FRealtimeMeshSectionPtr GetSection(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshSectionKey SectionKey) const;
		template <typename SectionType>
		TSharedPtr<SectionType> GetSectionAs(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSectionKey& SectionKey) const
		{
			return StaticCastSharedPtr<SectionType>(GetSection(LockContext, SectionKey));
		}

		void InitializeLODs(FRealtimeMeshUpdateContext& UpdateContext, const TFixedLODArray<FRealtimeMeshLODConfig>& InLODConfigs);
		void AddLOD(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshLODConfig& LODConfig, FRealtimeMeshLODKey* OutLODKey = nullptr);
		void RemoveTrailingLOD(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshLODKey* OutNewLastLODKey = nullptr);


		// Leaves override these to create their concrete types. CreateBufferSet's default calls the deprecated
		// CreateSectionGroup, so a subclass that still overrides that keeps working.
		virtual FRealtimeMeshSectionRef     CreateSection(const FRealtimeMeshSectionKey& InKey) const;
		[[nodiscard]] virtual FRealtimeMeshBufferSetRef CreateBufferSet(const FRealtimeMeshBufferSetKey& InKey) const;
		virtual FRealtimeMeshLODRef         CreateLOD(const FRealtimeMeshLODKey& InKey) const;
		virtual FRealtimeMeshUpdateStateRef CreateUpdateState() const;

		
		virtual void SetNaniteResources(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshNaniteResourcesPtr&& InNaniteResources);
		virtual void ClearNaniteResources(FRealtimeMeshUpdateContext& UpdateContext);
		
		virtual void SetDistanceField(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshDistanceField&& InDistanceField);
		virtual void ClearDistanceField(FRealtimeMeshUpdateContext& UpdateContext);

		virtual void SetCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshCardRepresentation&& InCardRepresentation);		
		virtual void ClearCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext);

		void SetupMaterialSlot(FRealtimeMeshUpdateContext& UpdateContext, int32 MaterialSlot, FName SlotName, UMaterialInterface* InMaterial = nullptr);

		/** INDEX_NONE if the slot doesn't exist. */
		int32 GetMaterialIndex(const FRealtimeMeshLockContext& LockContext, FName MaterialSlotName) const;

		FName GetMaterialSlotName(const FRealtimeMeshLockContext& LockContext, int32 Index) const;
		
		bool IsMaterialSlotNameValid(const FRealtimeMeshLockContext& LockContext, FName MaterialSlotName) const;

		FRealtimeMeshMaterialSlot GetMaterialSlot(const FRealtimeMeshLockContext& LockContext, int32 SlotIndex) const;

		int32 GetNumMaterials(const FRealtimeMeshLockContext& LockContext) const;

		TArray<FName> GetMaterialSlotNames(const FRealtimeMeshLockContext& LockContext) const;

		TArray<FRealtimeMeshMaterialSlot> GetMaterialSlots(const FRealtimeMeshLockContext& LockContext) const;

		/** nullptr if the slot index is invalid. */
		UMaterialInterface* GetMaterial(const FRealtimeMeshLockContext& LockContext, int32 SlotIndex) const;

	
		
		// Not named Reset, to avoid name-hiding against URealtimeMesh::Reset().
		virtual void ResetInternal(FRealtimeMeshUpdateContext& UpdateContext, bool bRemoveRenderProxy);

		virtual bool Serialize(FArchive& Ar, URealtimeMesh* Owner);

		bool HasRenderProxy(const FRealtimeMeshLockContext& LockContext) const;
		FRealtimeMeshProxyPtr GetRenderProxy(bool bCreateIfNotExists = false) const;

		/**
		 * Render thread. Applies tasks to a clone of the latest published proxy and atomically
		 * publishes it. The mesh's scene proxies switch to the new version where they can; otherwise the
		 * game thread is asked to recreate them. Returns false if the mesh has no render proxy (treat as NoProxy).
		 */
		bool ApplyAndPublish_RenderThread(
			FRHICommandListBase& RHICmdList,
			TArray<FRealtimeMeshProxyUpdateBuilder::TaskFunctionType>& InTasks);

		/**
		 * Render thread. For batches of only in-place stream updates: if every target proxy node is
		 * uniquely owned, overwrites GPU buffers on the current version (no clone or VF reinit).
		 * Otherwise (shared with a live snapshot, or no longer eligible) falls back to a clone and
		 * reallocating publish, as ApplyAndPublish_RenderThread does. Returns which path ran.
		 */
		ERealtimeMeshInPlaceApplyResult ApplyInPlace_RenderThread(
			FRHICommandListBase& RHICmdList,
			TArray<FRealtimeMeshInPlaceStreamUpdate>& InUpdates);

		virtual void InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext) const;

		virtual void ProcessEndOfFrameUpdates() { }
		
		virtual void FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext);

	protected:

		int32 GetNextCollisionUpdateVersion() { return CollisionUpdateVersionCounter.Increment(); }
		FRealtimeMeshProxyRef CreateRenderProxy(bool bForceRecreate = false) const;

		TFuture<ERealtimeMeshCollisionUpdateResult> UpdateCollision(FRealtimeMeshCollisionInfo&& InCollisionData, int32 NewCollisionKey);
		// Cooks every collision mesh and (unless complex-as-simple) convex hull that has no current cook.
		static void CookCollision(FRealtimeMeshCollisionInfo& InCollisionData);

		void MarkForEndOfFrameUpdate() const;
		void MarkBoundsDirtyIfNotOverridden(FRealtimeMeshUpdateContext& UpdateContext);

		friend class URealtimeMesh;

	public:
		UE_DEPRECATED(5.8, "Use GetBufferSet.")
		FRealtimeMeshBufferSetPtr GetSectionGroup(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshBufferSetKey SectionGroupKey) const { return GetBufferSet(LockContext, SectionGroupKey); }

		template <typename SectionGroupType>
		UE_DEPRECATED(5.8, "Use GetBufferSetAs.")
		TSharedPtr<SectionGroupType> GetSectionGroupAs(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSetKey& SectionGroupKey) const
		{
			return GetBufferSetAs<SectionGroupType>(LockContext, SectionGroupKey);
		}

		UE_DEPRECATED(5.8, "Override and call CreateBufferSet instead.")
		virtual FRealtimeMeshBufferSetRef CreateSectionGroup(const FRealtimeMeshBufferSetKey& InKey) const;
	};
}
