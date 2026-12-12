// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMeshSectionProxy.h"
#include "Core/RealtimeMeshGPUStream.h"
#include "RealtimeMeshBufferSetProxy.h"


namespace RealtimeMesh
{
	// Overwrite [ElementOffset, ElementOffset + NumElements) of an existing stream without reallocating.
	// UpdateData holds the full stream so the render thread can fall back to a reallocating update.
	struct FRealtimeMeshInPlaceStreamUpdate
	{
		FRealtimeMeshBufferSetKey BufferSetKey;
		FRealtimeMeshBufferSetStreamUpdateDataRef UpdateData;
		int32 ElementOffset = 0;
		int32 NumElements = 0;
	};

	// Outcome of FRealtimeMesh::ApplyInPlace_RenderThread.
	enum class ERealtimeMeshInPlaceApplyResult : uint8
	{
		NoProxy,            // no published proxy to update
		AppliedInPlace,     // mutated the current published version; no new version
		FellBackPublished,  // target was shared or changed shape; cloned, reallocated and published
	};

	struct FRealtimeMeshCommandBatchIntermediateFuture : public TSharedFromThis<FRealtimeMeshCommandBatchIntermediateFuture>
	{
		TPromise<ERealtimeMeshProxyUpdateStatus> FinalPromise;

		FRealtimeMeshCommandBatchIntermediateFuture() = default;

		// Fulfils FinalPromise on the game thread with the render-thread result.
		void FinalizeRenderThread(ERealtimeMeshProxyUpdateStatus Status);
	};

	/**
	 * Collects render-thread changes for one Commit. The bInRequiresProxyRecreate parameter of the Add*Task
	 * functions is ignored: whether scene proxies are recreated doesn't depend on it.
	 */
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshProxyUpdateBuilder
	{
	public:
		using TaskFunctionType = TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshProxy&)>;
	private:
		TArray<TaskFunctionType> Tasks;
		TArray<FRealtimeMeshInPlaceStreamUpdate> InPlaceUpdates;
		TOptional<bool> bNewHasNaniteData;
		// Not read; kept so the layout doesn't change.
		uint32 bRequiresProxyRecreate : 1;
		uint32 bIsIgnoringCommands : 1;
	public:
		FRealtimeMeshProxyUpdateBuilder(bool bShouldIgnoreCommands = false)
			: bRequiresProxyRecreate(false)
			, bIsIgnoringCommands(bShouldIgnoreCommands)
		{ }
		UE_NONCOPYABLE(FRealtimeMeshProxyUpdateBuilder);

		FORCEINLINE bool IsValid() const { return !bIsIgnoringCommands; }
		FORCEINLINE operator bool() const { return IsValid(); }

		TFuture<ERealtimeMeshProxyUpdateStatus> Commit(const TSharedRef<const FRealtimeMesh>& Mesh);

		UE_DEPRECATED(5.8, "Has no effect.")
		void MarkForProxyRecreate() { }
		UE_DEPRECATED(5.8, "Has no effect.")
		void ClearProxyRecreate() { }

		void SetHasNaniteData(bool bHasNaniteData) { bNewHasNaniteData = bHasNaniteData; }

		void AddMeshTask(TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshProxy&)>&& Function, bool bInRequiresProxyRecreate = true);

		template <typename MeshType>
		void AddMeshTask(TUniqueFunction<void(FRHICommandListBase&, MeshType&)>&& Function, bool bInRequiresProxyRecreate = true)
		{
			AddMeshTask([Func = MoveTemp(Function)](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& LOD)
			{
				Func(RHICmdList, static_cast<MeshType&>(LOD));
			}, bInRequiresProxyRecreate);
		}

		void AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshLODProxy&)>&& Function, bool bInRequiresProxyRecreate = true);

		template <typename LODProxyType>
		void AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRHICommandListBase&, LODProxyType&)>&& Function, bool bInRequiresProxyRecreate = true)
		{
			AddLODTask(LODKey, [Func = MoveTemp(Function)](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& LOD)
			{
				Func(RHICmdList, static_cast<LODProxyType&>(LOD));
			}, bInRequiresProxyRecreate);
		}

		void AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshBufferSetProxy&)>&& Function,
		                      bool bInRequiresProxyRecreate = true);

		template <typename BufferSetProxyType>
		void AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRHICommandListBase&, BufferSetProxyType&)>&& Function,
		                      bool bInRequiresProxyRecreate = true)
		{
			AddBufferSetTask(BufferSetKey, [Func = MoveTemp(Function)](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& BufferSet)
			{
				Func(RHICmdList, static_cast<BufferSetProxyType&>(BufferSet));
			}, bInRequiresProxyRecreate);
		}

		UE_DEPRECATED(5.8, "Use AddBufferSetTask.")
		void AddSectionGroupTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshBufferSetProxy&)>&& Function,
		                         bool bInRequiresProxyRecreate = true)
		{
			AddBufferSetTask(BufferSetKey, MoveTemp(Function), bInRequiresProxyRecreate);
		}

		template <typename BufferSetProxyType>
		UE_DEPRECATED(5.8, "Use AddBufferSetTask.")
		void AddSectionGroupTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRHICommandListBase&, BufferSetProxyType&)>&& Function,
		                         bool bInRequiresProxyRecreate = true)
		{
			AddBufferSetTask<BufferSetProxyType>(BufferSetKey, MoveTemp(Function), bInRequiresProxyRecreate);
		}

		// Convenience wrapper: RegisterGPUStream on the render thread.
		void AddGPUStreamRegistration(const FRealtimeMeshBufferSetKey& BufferSetKey, const TSharedRef<FRealtimeMeshGPUStream>& InStream, bool bInRequiresProxyRecreate = true)
		{
			AddBufferSetTask(BufferSetKey, [InStream](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& BufferSet)
			{
				BufferSet.RegisterGPUStream(RHICmdList, InStream);
			}, bInRequiresProxyRecreate);
		}

		// If the batch holds only in-place updates, Commit mutates the published version directly (no clone,
		// no new version) when it can; otherwise these become ordinary reallocating updates.
		void AddInPlaceStreamUpdate(const FRealtimeMeshBufferSetKey& BufferSetKey, const FRealtimeMeshBufferSetStreamUpdateDataRef& UpdateData, int32 ElementOffset, int32 NumElements)
		{
			InPlaceUpdates.Add(FRealtimeMeshInPlaceStreamUpdate{ BufferSetKey, UpdateData, ElementOffset, NumElements });
		}

		void AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshSectionProxy&)>&& Function, bool bInRequiresProxyRecreate = true);

		template <typename SectionProxyType>
		void AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRHICommandListBase&, SectionProxyType&)>&& Function, bool bInRequiresProxyRecreate = true)
		{
			AddSectionTask(SectionKey, [Func = MoveTemp(Function)](FRHICommandListBase& RHICmdList, FRealtimeMeshSectionProxy& Section)
			{
				Func(RHICmdList, static_cast<SectionProxyType&>(Section));
			}, bInRequiresProxyRecreate);
		}
	};
}
