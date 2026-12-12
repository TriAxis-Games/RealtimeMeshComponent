// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMesh.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshSection.h"
#include "Data/RealtimeMeshBufferSet.h"
#include "Interface_CollisionDataProviderCore.h"
#include "Core/RealtimeMeshBuilder.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Mesh/RealtimeMeshDistanceField.h"
#include "Mesh/RealtimeMeshCardRepresentation.h"
#include "RealtimeMeshManaged.generated.h"


class URealtimeMeshManaged;


namespace RealtimeMesh
{
	/**
	 * Section base for managed meshes (Simple, Procedural): per-section complex-collision flag
	 * and collision dirty tracking.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshSectionManaged : public FRealtimeMeshSection
	{
	protected:
		bool bShouldCreateMeshCollision;

	public:
		FRealtimeMeshSectionManaged(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshSectionKey& InKey);
		virtual ~FRealtimeMeshSectionManaged() override = default;

		bool HasCollision(const FRealtimeMeshLockContext& LockContext) const { return bShouldCreateMeshCollision; }
		void SetShouldCreateCollision(FRealtimeMeshUpdateContext& UpdateContext, bool bNewShouldCreateMeshCollision);

		virtual bool Serialize(FArchive& Ar) override;
		virtual void Reset(FRealtimeMeshUpdateContext& UpdateContext) override;

	protected:
		virtual void FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext) override;
		void MarkCollisionDirty(FRealtimeMeshUpdateContext& UpdateContext) const;
	};


	/**
	 * BufferSet base for managed meshes. Keeps the CPU copy of every stream (in Streams), which its uploads to the
	 * GPU share rather than copy.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshBufferSetManaged : public FRealtimeMeshBufferSet
	{
	public:
		FRealtimeMeshBufferSetManaged(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshBufferSetKey& InKey)
			: FRealtimeMeshBufferSet(InContext, InKey)
		{
		}

		FRealtimeMeshStreamRange GetValidStreamRange(const FRealtimeMeshLockContext& LockContext) const;
		virtual const FRealtimeMeshStream* GetStream(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshStreamKey StreamKey) const;

		/**
		 * Deep-copies the CPU stream set (optionally only DesiredStreams) under the caller's lock.
		 * Off-thread consumers should copy under the guard and process the copy outside it.
		 */
		void CopyStreams(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshStreamSet& OutStreams,
						 const TSet<FRealtimeMeshStreamKey>& DesiredStreams = TSet<FRealtimeMeshStreamKey>()) const
		{
			OutStreams.CopyFrom(Streams, false, DesiredStreams);
		}

		virtual void CreateOrUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream) override;
		virtual void RemoveStream(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshStreamKey& StreamKey) override;

		/**
		 * Replaces the CPU copy of the stream in Streams, then queues the in-place GPU update. Callers that already
		 * changed Streams in place (like Simple's EditMeshData) call CommitStreamEdit instead.
		 * Hides (does not override) the non-virtual base method.
		 */
		void FastUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream, const FInt32Range& ElementRange);

		using FRealtimeMeshBufferSet::SetAllStreams;

		virtual void InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext) override;
		virtual void Reset(FRealtimeMeshUpdateContext& UpdateContext) override;
		virtual bool Serialize(FArchive& Ar) override;

		/**
		 * This buffer set's complex collision. Collision rebuilds call it for buffer sets that changed (their streams,
		 * or their sections' collision flag, range or material slot) or that InvalidateCollision marked, and keep its
		 * answer for the others, also for buffer sets with no section that has the collision flag. An override that
		 * builds collision from anything else calls InvalidateCollision when that changes.
		 */
		virtual bool GenerateComplexCollision(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshCollisionMesh& CollisionMesh) const;

		/** Makes the next collision rebuild call GenerateComplexCollision on this buffer set again. */
		void InvalidateCollision(FRealtimeMeshUpdateContext& UpdateContext) const;

	protected:
		/**
		 * Motion vectors: once a buffer set has PositionPrev, it holds the positions from before the latest
		 * position update, and incoming PositionPrev data is ignored while it matches Position in size.
		 * OldPositions (what Streams held before the update) becomes PositionPrev and is uploaded (in place when bInPlace),
		 * sharing the CPU copy's rows; after a vertex count change the new positions are used instead, so that update
		 * shows no motion. No-op without PositionPrev, and on 5.5, which has no deformation motion vectors.
		 */
		void TakePreviousPositions(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& OldPositions, bool bInPlace);

		/** True when PositionPrev exists and matches Position in size and layout (RMC maintains it). */
		bool HasMaintainedPreviousPositions() const;

		/** A copy of the positions, for TakePreviousPositions after an in-place edit; unset without PositionPrev. */
		UE_DEPRECATED(5.8, "Use SharePositionsForPreviousPositions, which doesn't copy.")
		TOptional<FRealtimeMeshStream> CopyPositionsForPreviousPositions() const;

		/**
		 * The positions before an in-place edit, for TakePreviousPositions (through TakeStream): shared, so the edit
		 * copies the positions it changes instead. Null without PositionPrev or without positions (or on 5.5).
		 */
		TSharedPtr<const FRealtimeMeshStream> SharePositionsForPreviousPositions() const;

		/**
		 * The stream a shared reference from FRealtimeMeshStreamSet::Share holds: moved out when the reference is the
		 * only one, copied otherwise. Only for references from Share, whose streams are never created const.
		 */
		static void TakeStream(TSharedPtr<const FRealtimeMeshStream>&& Stream, FRealtimeMeshStream& OutStream);
	};


	/** LOD base for managed meshes; gathers complex collision from each buffer set. */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshLODManaged : public FRealtimeMeshLOD
	{
	public:
		FRealtimeMeshLODManaged(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshLODKey& InKey)
			: FRealtimeMeshLOD(InContext, InKey)
		{
		}

		// The collision of every buffer set in this LOD. Collision rebuilds don't call it (they ask each buffer set and
		// keep the answers), so it can't be overridden: override FRealtimeMeshBufferSetManaged::GenerateComplexCollision.
		virtual bool GenerateComplexCollision(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshComplexGeometry& ComplexGeometry) const final;
	};


	DECLARE_MULTICAST_DELEGATE(FRealtimeMeshManagedCollisionDataChangedEvent);

	struct FRealtimeMeshManagedCollisionGroupDirtySet
	{
	private:
		TSet<FRealtimeMeshBufferSetKey> DirtyCollisionBufferSets;
	public:
		void Flag(const FRealtimeMeshBufferSetKey& BufferSet)
		{
			DirtyCollisionBufferSets.Add(BufferSet);
		}

		bool IsDirty(const FRealtimeMeshBufferSetKey& BufferSet) const
		{
			return DirtyCollisionBufferSets.Contains(BufferSet);
		}

		bool HasAnyDirty() const
		{
			return !DirtyCollisionBufferSets.IsEmpty();
		}

		void ForEach(TFunctionRef<void(const FRealtimeMeshBufferSetKey&)> Visitor) const
		{
			for (const FRealtimeMeshBufferSetKey& BufferSet : DirtyCollisionBufferSets)
			{
				Visitor(BufferSet);
			}
		}
	};

	struct FRealtimeMeshManagedUpdateState : FRealtimeMeshUpdateState
	{
		FRealtimeMeshManagedCollisionGroupDirtySet CollisionGroupDirtySet;
	};

	struct FRealtimeMeshManagedCollisionState;


	/**
	 * Data-layer base for managed meshes. Owns collision, Nanite, distance-field and Lumen card
	 * storage; leaves provide the section/buffer-set storage.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshManaged : public FRealtimeMesh
	{
	protected:
		FRealtimeMeshCollisionConfiguration CollisionConfig;
		FRealtimeMeshSimpleGeometry SimpleGeometry;
		FRealtimeMeshComplexGeometry ComplexGeometry;

		mutable TSharedPtr<TPromise<ERealtimeMeshCollisionUpdateResult>> PendingCollisionPromise;

		// Bumped (under the write lock) whenever SimpleGeometry or ComplexGeometry changes, so a cook
		// started from a copy is only kept on the stored geometry if it is still the same.
		uint64 CollisionGeometryRevision = 0;
		// Bumped (under the write lock) whenever CollisionConfig is set.
		uint64 CollisionConfigRevision = 0;

		// The single live, initialized Nanite instance. Shared so every proxy version pins the same GPU
		// registration (streamed-in pages survive proxy recreates); the custom deleter releases it on last ref.
		TSharedPtr<FRealtimeMeshNaniteResources> NaniteResources;
		// Immutable copy-on-write snapshots: setters swap in a new one and never mutate a live one,
		// so proxy tasks holding an older snapshot stay valid.
		TSharedRef<const FRealtimeMeshDistanceField> DistanceField;
		TSharedPtr<const FRealtimeMeshCardRepresentation> CardRepresentation;

	private:
		// Per buffer set collision kept between rebuilds, what changed since the last one, and the rebuild in flight.
		TSharedRef<FRealtimeMeshManagedCollisionState> CollisionState;

	public:
		FRealtimeMeshManaged(const FRealtimeMeshContextRef& InContext);

		// Fulfils any PendingCollisionPromise on the game thread.
		virtual ~FRealtimeMeshManaged() override;

		FRealtimeMeshCollisionConfiguration GetCollisionConfig() const;
		TFuture<ERealtimeMeshCollisionUpdateResult> SetCollisionConfig(const FRealtimeMeshCollisionConfiguration& InCollisionConfig);
		FRealtimeMeshSimpleGeometry GetSimpleGeometry() const;
		TFuture<ERealtimeMeshCollisionUpdateResult> SetSimpleGeometry(const FRealtimeMeshSimpleGeometry& InSimpleGeometry);
		/**
		 * A number that changes whenever the collision configuration, the simple geometry or the custom complex
		 * geometry may have changed, so an observer can skip comparing them while it stays the same.
		 */
		uint64 GetCollisionRevision() const;

		bool HasCustomComplexMeshGeometry() const { return ComplexGeometry.NumMeshes() > 0; }
		TFuture<ERealtimeMeshCollisionUpdateResult> ClearCustomComplexMeshGeometry();
		TFuture<ERealtimeMeshCollisionUpdateResult> SetCustomComplexMeshGeometry(FRealtimeMeshComplexGeometry&& InComplexMeshGeometry);
		TFuture<ERealtimeMeshCollisionUpdateResult> SetCustomComplexMeshGeometry(const FRealtimeMeshComplexGeometry& InComplexMeshGeometry);
		void ProcessCustomComplexMeshGeometry(TFunctionRef<void(const FRealtimeMeshComplexGeometry&)> ProcessFunc) const;
		TFuture<ERealtimeMeshCollisionUpdateResult> EditCustomComplexMeshGeometry(TFunctionRef<void(FRealtimeMeshComplexGeometry&)> EditFunc);

		bool HasNaniteResources(const FRealtimeMeshLockContext& LockContext) const;
		const FRealtimeMeshNaniteResources* GetNaniteResources(const FRealtimeMeshLockContext& LockContext) const { return NaniteResources.Get(); }
		void SetNaniteResources(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshNaniteResourcesPtr&& InNaniteResources);
		virtual void ClearNaniteResources(FRealtimeMeshUpdateContext& UpdateContext) override;

		// Runs ProcessFunc under the mesh read lock. ProcessFunc must not retain the reference, and must
		// not call any write API on this mesh (a read->write lock upgrade is a hard check()).
		void ProcessDistanceField(TFunctionRef<void(const FRealtimeMeshDistanceField&)> ProcessFunc) const;
		virtual void SetDistanceField(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshDistanceField&& InDistanceField) override;
		virtual void ClearDistanceField(FRealtimeMeshUpdateContext& UpdateContext) override;
		const FRealtimeMeshCardRepresentation* GetCardRepresentation(const FRealtimeMeshLockContext& LockContext) const;

		virtual void SetCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshCardRepresentation&& InCardRepresentation) override;
		virtual void ClearCardRepresentation(FRealtimeMeshUpdateContext& UpdateContext) override;

		// The custom complex geometry and LOD 0's buffer set collision. Collision rebuilds don't call it (they ask each
		// buffer set and keep the answers), so it can't be overridden: override
		// FRealtimeMeshBufferSetManaged::GenerateComplexCollision, or set custom complex geometry.
		virtual bool GenerateComplexCollision(const FRealtimeMeshLockContext& LockContext, FRealtimeMeshComplexGeometry& OutComplexGeometry) const final;

		virtual void InitializeProxy(FRealtimeMeshUpdateContext& UpdateContext) const override;

		virtual void ResetInternal(FRealtimeMeshUpdateContext& UpdateContext, bool bRemoveRenderProxy) override;

		virtual void FinalizeUpdate(FRealtimeMeshUpdateContext& UpdateContext) override;

		virtual bool Serialize(FArchive& Ar, URealtimeMesh* Owner) override;

		virtual FRealtimeMeshSectionRef     CreateSection(const FRealtimeMeshSectionKey& InKey) const override;
		[[nodiscard]] virtual FRealtimeMeshBufferSetRef CreateBufferSet(const FRealtimeMeshBufferSetKey& InKey) const override;
		virtual FRealtimeMeshLODRef         CreateLOD(const FRealtimeMeshLODKey& InKey) const override;
		virtual FRealtimeMeshUpdateStateRef CreateUpdateState() const override;

	private:
		// Asks for a collision rebuild at the end of the frame. The caller holds the write lock.
		void RequestCollisionRebuild_AssumesLocked() const;

	protected:
		void MarkCollisionDirtyNoCallback() const;
		TFuture<ERealtimeMeshCollisionUpdateResult> MarkCollisionDirty() const;

		virtual void ProcessEndOfFrameUpdates() override;

		friend class ::URealtimeMeshManaged;
		friend struct FRealtimeMeshManagedCollisionAccess;

	public:
		// Final, so a subclass that still overrides the old factory name fails to compile instead of being skipped.
		UE_DEPRECATED(5.8, "Override CreateBufferSet instead.")
		virtual FRealtimeMeshBufferSetRef CreateSectionGroup(const FRealtimeMeshBufferSetKey& InKey) const override final { return CreateBufferSet(InKey); }
	};
}


DECLARE_DYNAMIC_DELEGATE_OneParam(FRealtimeMeshManagedCompletionCallback, ERealtimeMeshProxyUpdateStatus, ProxyUpdateResult);
DECLARE_DYNAMIC_DELEGATE_OneParam(FRealtimeMeshManagedCollisionCompletionCallback, ERealtimeMeshCollisionUpdateResult, CollisionResult);


/**
 * UObject base for managed meshes (Simple, Procedural), which own the mesh data lifecycle:
 * collision, distance field, cards and section state. Leaves add their own geometry API.
 */
UCLASS(Abstract)
class REALTIMEMESHCOMPONENT_API URealtimeMeshManaged : public URealtimeMesh
{
	GENERATED_UCLASS_BODY()

protected:
	/* Whether the mesh data is saved into this object's asset bytes. */
	uint32 bShouldSerializeMeshData : 1;

public:
	TSharedRef<RealtimeMesh::FRealtimeMeshManaged> GetManagedMeshData() const { return StaticCastSharedRef<RealtimeMesh::FRealtimeMeshManaged>(GetMesh()); }

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	bool ShouldSerializeMeshData() const { return bShouldSerializeMeshData; }

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	void SetShouldSerializeMeshData(bool bNewShouldSerializeMeshData) { bShouldSerializeMeshData = bNewShouldSerializeMeshData; }

	virtual void Serialize(FArchive& Ar) override;

	TFuture<ERealtimeMeshProxyUpdateStatus> CreateSection(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config,
															const FRealtimeMeshStreamRange& StreamRange, bool bShouldCreateCollision = false);

	/* Replaces the section's config and sets its collision flag (off unless bShouldCreateCollision is true). */
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateSectionConfig(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config, bool bShouldCreateCollision = false);
	/* Replaces the section's config and leaves its collision flag as it is. */
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateSectionConfigKeepCollision(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config);
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateSectionRange(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshStreamRange& StreamRange);

	/* Replaces a buffer set's config (draw type, compute writable, ray tracing geometry). */
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateBufferSetConfig(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& Config);


	TArray<FRealtimeMeshLODKey> GetLODs() const;

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	TArray<FRealtimeMeshBufferSetKey> GetBufferSets(const FRealtimeMeshLODKey& LODKey) const;

	/* Whether the buffer set exists. False when its LOD doesn't exist. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "BufferSetKey"))
	bool HasBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey) const;

	/* Whether the section exists. False when its buffer set or LOD doesn't exist. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "SectionKey"))
	bool HasSection(const FRealtimeMeshSectionKey& SectionKey) const;


	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="CreateSection", meta = (AutoCreateRefTerm = "Config, StreamRange, OnComplete"))
	void CreateSection(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config,
								 const FRealtimeMeshStreamRange& StreamRange, bool bShouldCreateCollision, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="UpdateSectionConfig", meta = (AutoCreateRefTerm = "SectionKey, bShouldCreateCollision, OnComplete"))
	void UpdateSectionConfig(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config, bool bShouldCreateCollision,
									   const FRealtimeMeshManagedCompletionCallback& OnComplete);

	/* Replaces the section's config and leaves its collision flag as it is. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="UpdateSectionConfigKeepCollision", meta = (AutoCreateRefTerm = "SectionKey, OnComplete"))
	void UpdateSectionConfigKeepCollision(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshSectionConfig& Config, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="UpdateBufferSetConfig", meta = (AutoCreateRefTerm = "BufferSetKey, Config, OnComplete"))
	void UpdateBufferSetConfig(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& Config, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "BufferSetKey"))
	FRealtimeMeshBufferSetConfig GetBufferSetConfig(const FRealtimeMeshBufferSetKey& BufferSetKey) const;

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	TArray<FRealtimeMeshSectionKey> GetSectionsInBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey);


	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="RemoveSection", meta = (AutoCreateRefTerm = "SectionKey, OnComplete"))
	void RemoveSection(const FRealtimeMeshSectionKey& SectionKey, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="RemoveBufferSet", meta = (AutoCreateRefTerm = "BufferSetKey, OnComplete"))
	void RemoveBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshManagedCompletionCallback& OnComplete);


	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "SectionKey"))
	FRealtimeMeshSectionConfig GetSectionConfig(const FRealtimeMeshSectionKey& SectionKey) const;

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "SectionKey"))
	bool IsSectionVisible(const FRealtimeMeshSectionKey& SectionKey) const;

	TFuture<ERealtimeMeshProxyUpdateStatus> SetSectionVisibility(const FRealtimeMeshSectionKey& SectionKey, bool bIsVisible);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="SetSectionVisibility", meta = (AutoCreateRefTerm = "SectionKey, OnComplete"))
	void SetSectionVisibility(const FRealtimeMeshSectionKey& SectionKey, bool bIsVisible, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "SectionKey"))
	bool IsSectionCastingShadow(const FRealtimeMeshSectionKey& SectionKey) const;

	TFuture<ERealtimeMeshProxyUpdateStatus> SetSectionCastShadow(const FRealtimeMeshSectionKey& SectionKey, bool bCastShadow);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="SetSectionCastShadow", meta = (AutoCreateRefTerm = "SectionKey, OnComplete"))
	void SetSectionCastShadow(const FRealtimeMeshSectionKey& SectionKey, bool bCastShadow, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	TFuture<ERealtimeMeshProxyUpdateStatus> RemoveSection(const FRealtimeMeshSectionKey& SectionKey);

	TFuture<ERealtimeMeshProxyUpdateStatus> RemoveBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey);


	// Runs ProcessFunc under the mesh read lock. ProcessFunc must not retain the reference, and must
	// not call any write API on this mesh (a read->write lock upgrade is a hard check()).
	void ProcessDistanceField(TFunctionRef<void(const FRealtimeMeshDistanceField&)> ProcessFunc) const;

	TFuture<ERealtimeMeshProxyUpdateStatus> SetDistanceField(FRealtimeMeshDistanceField&& InDistanceField);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "OnComplete"))
	void SetDistanceField(const FRealtimeMeshDistanceField& DistanceField, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	TFuture<ERealtimeMeshProxyUpdateStatus> ClearDistanceField();

	const FRealtimeMeshCardRepresentation* GetCardRepresentation(const RealtimeMesh::FRealtimeMeshLockContext& LockContext) const;

	TFuture<ERealtimeMeshProxyUpdateStatus> SetCardRepresentation(FRealtimeMeshCardRepresentation&& InCardRepresentation);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (AutoCreateRefTerm = "OnComplete"))
	void SetCardRepresentation(const FRealtimeMeshCardRepresentation& CardRepresentation, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	TFuture<ERealtimeMeshProxyUpdateStatus> ClearCardRepresentation();

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	bool HasCustomComplexMeshGeometry() const;

	TFuture<ERealtimeMeshCollisionUpdateResult> ClearCustomComplexMeshGeometry();
	TFuture<ERealtimeMeshCollisionUpdateResult> SetCustomComplexMeshGeometry(FRealtimeMeshComplexGeometry&& InComplexMeshGeometry);
	TFuture<ERealtimeMeshCollisionUpdateResult> SetCustomComplexMeshGeometry(const FRealtimeMeshComplexGeometry& InComplexMeshGeometry);
	void ProcessCustomComplexMeshGeometry(TFunctionRef<void(const FRealtimeMeshComplexGeometry&)> ProcessFunc) const;
	TFuture<ERealtimeMeshCollisionUpdateResult> EditCustomComplexMeshGeometry(TFunctionRef<void(FRealtimeMeshComplexGeometry&)> EditFunc);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	FRealtimeMeshCollisionConfiguration GetCollisionConfig() const;

	TFuture<ERealtimeMeshCollisionUpdateResult> SetCollisionConfig(const FRealtimeMeshCollisionConfiguration& InCollisionConfig);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="SetCollisionConfig", meta = (AutoCreateRefTerm = "OnComplete"))
	void SetCollisionConfig(const FRealtimeMeshCollisionConfiguration& InCollisionConfig, const FRealtimeMeshManagedCollisionCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	FRealtimeMeshSimpleGeometry GetSimpleGeometry() const;

	TFuture<ERealtimeMeshCollisionUpdateResult> SetSimpleGeometry(const FRealtimeMeshSimpleGeometry& InSimpleGeometry);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="SetSimpleGeometry", meta = (AutoCreateRefTerm = "OnComplete"))
	void SetSimpleGeometry(const FRealtimeMeshSimpleGeometry& InSimpleGeometry, const FRealtimeMeshManagedCollisionCompletionCallback& OnComplete);

	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	virtual void PostLoad() override;


	// Deprecated names.

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (DeprecatedFunction, DeprecationMessage = "Use GetBufferSets"))
	TArray<FRealtimeMeshBufferSetKey> GetSectionGroups(const FRealtimeMeshLODKey& LODKey) const;

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (DeprecatedFunction, DeprecationMessage = "Use GetSectionsInBufferSet"))
	TArray<FRealtimeMeshSectionKey> GetSectionsInGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="RemoveSectionGroup", meta = (AutoCreateRefTerm = "SectionGroupKey, OnComplete", DeprecatedFunction, DeprecationMessage = "Use RemoveBufferSet"))
	void RemoveSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UE_DEPRECATED(5.7, "Renamed to RemoveBufferSet to match the BufferSet terminology")
	TFuture<ERealtimeMeshProxyUpdateStatus> RemoveSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey) { return RemoveBufferSet(SectionGroupKey); }
};
