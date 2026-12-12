// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshManaged.h"
#include "Data/RealtimeMeshLOD.h"
#include "Data/RealtimeMeshSection.h"
#include "Data/RealtimeMeshBufferSet.h"
#include "Interface_CollisionDataProviderCore.h"
#include "Core/RealtimeMeshBuilder.h"
#include "Core/RealtimeMeshDataStream.h"
#include "Mesh/RealtimeMeshDistanceField.h"
#include "Mesh/RealtimeMeshCardRepresentation.h"
#include "RealtimeMeshSimple.generated.h"


class URealtimeMeshStreamSet;
class URealtimeMeshSimple;


namespace RealtimeMesh
{
	DECLARE_DELEGATE_RetVal_OneParam(FRealtimeMeshSectionConfig, FRealtimeMeshPolyGroupConfigHandler, int32);

	/** Simple mesh buffer set: managed stream storage plus automatic sections from PolyGroups. */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshBufferSetSimple : public FRealtimeMeshBufferSetManaged
	{
		FRealtimeMeshPolyGroupConfigHandler ConfigHandler;
		uint8 bAutoCreateSectionsForPolygonGroups : 1;

		// Set by SetAllStreams so per-stream CreateOrUpdateStream skips PolyGroup re-evaluation;
		// SetAllStreams then re-evaluates once at the end.
		bool bDeferPolyGroupUpdates = false;

		// PolyGroup section keys cached per index to avoid rebuilding the name + CRC on every update.
		// Guarded by the mesh update lock.
		mutable TMap<int32, FRealtimeMeshSectionKey> PolyGroupSectionKeyCache;

		const FRealtimeMeshSectionKey& GetPolyGroupSectionKey(int32 PolyGroupIndex) const;

	public:
		FRealtimeMeshBufferSetSimple(const FRealtimeMeshContextRef& InContext, const FRealtimeMeshBufferSetKey& InKey)
			: FRealtimeMeshBufferSetManaged(InContext, InKey)
			, bAutoCreateSectionsForPolygonGroups(true)
		{
		}

		void SetShouldAutoCreateSectionsForPolyGroups(FRealtimeMeshUpdateContext& UpdateContext, bool bNewValue) { bAutoCreateSectionsForPolygonGroups = bNewValue; }
		bool ShouldAutoCreateSectionsForPolyGroups(const FRealtimeMeshLockContext& LockContext) const { return bAutoCreateSectionsForPolygonGroups; }

		void SetPolyGroupSectionHandler(FRealtimeMeshUpdateContext& UpdateContext, const FRealtimeMeshPolyGroupConfigHandler& NewHandler);
		void ClearPolyGroupSectionHandler(FRealtimeMeshUpdateContext& UpdateContext);

		void ProcessMeshData(const FRealtimeMeshLockContext& LockContext, TFunctionRef<void(const FRealtimeMeshStreamSet&)> ProcessFunc) const;
		void EditMeshData(FRealtimeMeshUpdateContext& UpdateContext, TFunctionRef<TSet<FRealtimeMeshStreamKey>(FRealtimeMeshStreamSet&)> EditFunc);

		// EditFunc returns each changed stream mapped to its changed row range (half-open). Vertex streams on a
		// CPU-writable buffer set (Dynamic, or Static with bCPUWritable) upload only that range in place; anything
		// else does a full update.
		void EditMeshDataRanged(FRealtimeMeshUpdateContext& UpdateContext, TFunctionRef<TMap<FRealtimeMeshStreamKey, FInt32Range>(FRealtimeMeshStreamSet&)> EditFunc);

		virtual void CreateOrUpdateStream(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStream&& Stream) override;

		using FRealtimeMeshBufferSetManaged::SetAllStreams;
		virtual void SetAllStreams(FRealtimeMeshUpdateContext& UpdateContext, FRealtimeMeshStreamSet&& InStreams) override;

	protected:

		// Derives the poly group sections from the triangles and poly groups. With bUpdateDepthOnly it does nothing:
		// depth-only streams are stored data and never change a section.
		virtual void UpdatePolyGroupSections(FRealtimeMeshUpdateContext& UpdateContext, bool bUpdateDepthOnly);
		virtual FRealtimeMeshSectionConfig DefaultPolyGroupSectionHandler(int32 PolyGroupIndex) const;

		bool ShouldCreateSingularSection() const;

	private:
		// EditMeshData bypasses CreateOrUpdateStream, so re-derive auto sections when an edit changed
		// the triangles, poly groups or vertex count.
		void RefreshPolyGroupSectionsAfterEdit(FRealtimeMeshUpdateContext& UpdateContext, const TArray<FRealtimeMeshStreamKey>& EditedStreams, int32 NumVerticesBeforeEdit);

	public:
		UE_DEPRECATED(5.8, "Use ShouldAutoCreateSectionsForPolyGroups.")
		bool ShouldAutoCreateSectionsForPolygonGroups(const FRealtimeMeshLockContext& LockContext) const { return ShouldAutoCreateSectionsForPolyGroups(LockContext); }
	};

	/** Data-layer mesh behind URealtimeMeshSimple; the UObject's functions document these. */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshSimple : public FRealtimeMeshManaged
	{
	public:
		FRealtimeMeshSimple(const FRealtimeMeshContextRef& InContext)
			: FRealtimeMeshManaged(InContext)
		{
		}

		/** See URealtimeMeshSimple::CreateOrUpdateBufferSet. */
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);

		/**
		 * See URealtimeMeshSimple::CreateBufferSet. The overload without mesh data takes the config explicitly, so a
		 * one-argument CreateBufferSet(Key) is always the buffer set factory below.
		 */
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& InConfig, bool bShouldAutoCreateSectionsForPolyGroups = true);
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);

		/** See URealtimeMeshSimple::UpdateBufferSet. */
		TFuture<ERealtimeMeshProxyUpdateStatus> UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshStreamSet&& MeshData);
		TFuture<ERealtimeMeshProxyUpdateStatus> UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshStreamSet& MeshData);

		/** Buffer set factory: makes the object for a new buffer set and changes nothing on the mesh. */
		[[nodiscard]] virtual FRealtimeMeshBufferSetRef CreateBufferSet(const FRealtimeMeshBufferSetKey& InKey) const override
		{
			return MakeShared<FRealtimeMeshBufferSetSimple>(Context, InKey);
		}

		friend class ::URealtimeMeshSimple;

	public:
		using FRealtimeMeshManaged::CreateSectionGroup;

		UE_DEPRECATED(5.8, "Use CreateBufferSet; without mesh data it takes the config explicitly.")
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true)
		{
			return CreateBufferSet(SectionGroupKey, InConfig, bShouldAutoCreateSectionsForPolyGroups);
		}
		UE_DEPRECATED(5.8, "Use CreateBufferSet.")
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, FRealtimeMeshStreamSet&& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true)
		{
			return CreateBufferSet(SectionGroupKey, MoveTemp(MeshData), InConfig, bShouldAutoCreateSectionsForPolyGroups);
		}
		UE_DEPRECATED(5.8, "Use CreateBufferSet.")
		TFuture<ERealtimeMeshProxyUpdateStatus> CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const FRealtimeMeshStreamSet& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true)
		{
			return CreateBufferSet(SectionGroupKey, MeshData, InConfig, bShouldAutoCreateSectionsForPolyGroups);
		}
		UE_DEPRECATED(5.8, "Use UpdateBufferSet.")
		TFuture<ERealtimeMeshProxyUpdateStatus> UpdateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, FRealtimeMeshStreamSet&& MeshData) { return UpdateBufferSet(SectionGroupKey, MoveTemp(MeshData)); }
		UE_DEPRECATED(5.8, "Use UpdateBufferSet.")
		TFuture<ERealtimeMeshProxyUpdateStatus> UpdateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const FRealtimeMeshStreamSet& MeshData) { return UpdateBufferSet(SectionGroupKey, MeshData); }
	};
}


// Back-compat aliases for the older Simple delegate names.
using FRealtimeMeshSimpleCompletionCallback = FRealtimeMeshManagedCompletionCallback;
using FRealtimeMeshSimpleCollisionCompletionCallback = FRealtimeMeshManagedCollisionCompletionCallback;


/**
 * Mesh type that stores its geometry as buffer sets of streams and, by default, makes one section per poly group.
 * The usual entry point is CreateOrUpdateBufferSet.
 */
UCLASS(Blueprintable)
class REALTIMEMESHCOMPONENT_API URealtimeMeshSimple : public URealtimeMeshManaged
{
	GENERATED_UCLASS_BODY()
public:
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	static URealtimeMeshSimple* InitializeRealtimeMeshSimple(URealtimeMeshComponent* Owner);

	TSharedRef<RealtimeMesh::FRealtimeMeshSimple> GetMeshData() const { return StaticCastSharedRef<RealtimeMesh::FRealtimeMeshSimple>(GetMesh()); }

	/**
	 * Creates the buffer set with MeshData if it doesn't exist, otherwise replaces its streams as UpdateBufferSet does.
	 * InConfig and bShouldAutoCreateSectionsForPolyGroups only apply when the buffer set is created: an existing one
	 * keeps its config and its sections (change the config with UpdateBufferSetConfig). Which of the two happens is
	 * decided under the mesh's lock, so another thread can't create or remove the buffer set in between.
	 * The future resolves in both cases as CreateBufferSet's and UpdateBufferSet's do: Updated once the render proxy
	 * has the data, NoProxy when the mesh has no render proxy (the data is still stored on the mesh), NoUpdate when
	 * nothing reached the render proxy, for example when the buffer set's LOD doesn't exist (which is logged).
	 * The rvalue overload doesn't copy MeshData; the const reference overload copies it once.
	 */
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, RealtimeMesh::FRealtimeMeshStreamSet&& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const RealtimeMesh::FRealtimeMeshStreamSet& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);

	/**
	 * Creates the buffer set, optionally with MeshData. A buffer set that already exists takes InConfig and loses its
	 * sections; its streams stay unless MeshData replaces them. bShouldAutoCreateSectionsForPolyGroups makes one
	 * section per poly group.
	 */
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, RealtimeMesh::FRealtimeMeshStreamSet&& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const RealtimeMesh::FRealtimeMeshStreamSet& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true);

	/**
	 * Creates a buffer set under a new unique key in LODKey and returns the key. To wait for the update, make the key
	 * with FRealtimeMeshBufferSetKey::CreateUnique and call CreateBufferSet, which returns the future.
	 */
	FRealtimeMeshBufferSetKey CreateBufferSetUnique(const FRealtimeMeshLODKey& LODKey, RealtimeMesh::FRealtimeMeshStreamSet&& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true)
	{
		// A mesh loaded from an earlier run can hold a slot CreateUnique gives out again.
		FRealtimeMeshBufferSetKey BufferSetKey = FRealtimeMeshBufferSetKey::CreateUnique(LODKey);
		while (HasBufferSet(BufferSetKey))
		{
			BufferSetKey = FRealtimeMeshBufferSetKey::CreateUnique(LODKey);
		}
		CreateBufferSet(BufferSetKey, MoveTemp(MeshData), InConfig, bShouldAutoCreateSectionsForPolyGroups);
		return BufferSetKey;
	}

	/** Replaces the streams of an existing buffer set; its config and hand-made sections stay. */
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, RealtimeMesh::FRealtimeMeshStreamSet&& MeshData);
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, const RealtimeMesh::FRealtimeMeshStreamSet& MeshData);

	/**
	 * The buffer set, or null if it doesn't exist. The mesh lock is released on return, so using the result races
	 * with mesh updates: use it only briefly on the game thread, or prefer ProcessBufferSet, ProcessMesh or
	 * EditMeshInPlace.
	 */
	TSharedPtr<RealtimeMesh::FRealtimeMeshBufferSetSimple> GetBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey) const;

	// Lock-safe alternative to GetBufferSet(): runs ProcessFunc under the mesh lock. Not called if the
	// buffer set doesn't exist.
	void ProcessBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, TFunctionRef<void(const RealtimeMesh::FRealtimeMeshBufferSetSimple&)> ProcessFunc) const;

	void ProcessMesh(const FRealtimeMeshBufferSetKey& BufferSetKey, const TFunctionRef<void(const RealtimeMesh::FRealtimeMeshStreamSet&)>& ProcessFunc) const;
	TFuture<ERealtimeMeshProxyUpdateStatus> EditMeshInPlace(const FRealtimeMeshBufferSetKey& BufferSetKey, const TFunctionRef<TSet<FRealtimeMeshStreamKey>(RealtimeMesh::FRealtimeMeshStreamSet&)>& EditFunc);

	// EditFunc returns each changed stream mapped to its changed row range (half-open). On a CPU-writable
	// buffer set (Dynamic, or Static with bCPUWritable), vertex streams upload only that range in place
	// (no realloc, no new proxy version); anything else does a full update.
	TFuture<ERealtimeMeshProxyUpdateStatus> EditMeshInPlaceRanged(const FRealtimeMeshBufferSetKey& BufferSetKey, const TFunctionRef<TMap<FRealtimeMeshStreamKey, FInt32Range>(RealtimeMesh::FRealtimeMeshStreamSet&)>& EditFunc);


	/**
	 * Creates the buffer set with MeshData, or replaces its data if it already exists. Config is used only when the
	 * buffer set is created; an existing one keeps its config and sections. A null MeshData changes nothing, logs an
	 * error and reports NoUpdate.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="CreateOrUpdateBufferSet", meta=(AutoCreateRefTerm="Config, OnComplete"))
	void CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshBufferSetConfig& Config, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	/** Creates the buffer set with MeshData and the default config; an existing one takes the default config and loses its sections. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="CreateBufferSet", meta=(AutoCreateRefTerm="OnComplete"))
	void CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	/** Creates a buffer set under a new unique key in LODKey and returns the key. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="CreateBufferSetUnique", meta=(AutoCreateRefTerm="OnComplete"))
	FRealtimeMeshBufferSetKey CreateBufferSetUnique(const FRealtimeMeshLODKey& LODKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	/** Replaces the streams of an existing buffer set. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="UpdateBufferSet", meta=(AutoCreateRefTerm="OnComplete"))
	void UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	void SetShouldAutoCreateSectionsForPolyGroups(const FRealtimeMeshBufferSetKey& BufferSetKey, bool bNewValue);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	bool ShouldAutoCreateSectionsForPolyGroups(const FRealtimeMeshBufferSetKey& BufferSetKey) const;


	// Deprecated names.

	UE_DEPRECATED(5.7, "Renamed to CreateBufferSet to match the BufferSet terminology")
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true) { return CreateBufferSet(SectionGroupKey, InConfig, bShouldAutoCreateSectionsForPolyGroups); }
	UE_DEPRECATED(5.7, "Renamed to CreateBufferSet to match the BufferSet terminology")
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, RealtimeMesh::FRealtimeMeshStreamSet&& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true) { return CreateBufferSet(SectionGroupKey, MoveTemp(MeshData), InConfig, bShouldAutoCreateSectionsForPolyGroups); }
	UE_DEPRECATED(5.7, "Renamed to CreateBufferSet to match the BufferSet terminology")
	TFuture<ERealtimeMeshProxyUpdateStatus> CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const RealtimeMesh::FRealtimeMeshStreamSet& MeshData, const FRealtimeMeshBufferSetConfig& InConfig = FRealtimeMeshBufferSetConfig(), bool bShouldAutoCreateSectionsForPolyGroups = true) { return CreateBufferSet(SectionGroupKey, MeshData, InConfig, bShouldAutoCreateSectionsForPolyGroups); }
	UE_DEPRECATED(5.7, "Renamed to UpdateBufferSet to match the BufferSet terminology")
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, RealtimeMesh::FRealtimeMeshStreamSet&& MeshData) { return UpdateBufferSet(SectionGroupKey, MoveTemp(MeshData)); }
	UE_DEPRECATED(5.7, "Renamed to UpdateBufferSet to match the BufferSet terminology")
	TFuture<ERealtimeMeshProxyUpdateStatus> UpdateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, const RealtimeMesh::FRealtimeMeshStreamSet& MeshData) { return UpdateBufferSet(SectionGroupKey, MeshData); }

	UE_DEPRECATED(5.7, "Renamed to GetBufferSet to match the BufferSet terminology")
	TSharedPtr<RealtimeMesh::FRealtimeMeshBufferSetSimple> GetSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey) const { return GetBufferSet(SectionGroupKey); }

	UE_DEPRECATED(5.7, "Renamed to ProcessBufferSet to match the BufferSet terminology")
	void ProcessSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, TFunctionRef<void(const RealtimeMesh::FRealtimeMeshBufferSetSimple&)> ProcessFunc) const { ProcessBufferSet(SectionGroupKey, ProcessFunc); }

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="CreateSectionGroup", meta=(AutoCreateRefTerm="OnComplete", DeprecatedFunction, DeprecationMessage="Use CreateBufferSet"))
	void CreateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="CreateSectionGroupUnique", meta=(AutoCreateRefTerm="OnComplete", DeprecatedFunction, DeprecationMessage="Use CreateBufferSetUnique"))
	FRealtimeMeshBufferSetKey CreateSectionGroupUnique(const FRealtimeMeshLODKey& LODKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", DisplayName="UpdateSectionGroup", meta=(AutoCreateRefTerm="OnComplete", DeprecatedFunction, DeprecationMessage="Use UpdateBufferSet"))
	void UpdateSectionGroup(const FRealtimeMeshBufferSetKey& SectionGroupKey, URealtimeMeshStreamSet* MeshData, const FRealtimeMeshManagedCompletionCallback& OnComplete);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh", meta = (DeprecatedFunction, DeprecationMessage = "Use ShouldAutoCreateSectionsForPolyGroups"))
	bool ShouldAutoCreateSectionsForPolygonGroups(const FRealtimeMeshBufferSetKey& SectionGroupKey) const { return ShouldAutoCreateSectionsForPolyGroups(SectionGroupKey); }
};
