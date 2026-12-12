// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.


#include "RenderProxy/RealtimeMeshProxyCommandBatch.h"

#include "Core/RealtimeMeshFuture.h"
#include "Data/RealtimeMeshShared.h"
#include "Data/RealtimeMeshData.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderingThread.h"
#include "RenderProxy/RealtimeMeshVersionAdoption.h"

namespace RealtimeMesh
{
	namespace
	{
		// One game-thread task per commit: the notification of the version it published, if any, then its result.
		void FinishOnGameThread(TSharedRef<FRealtimeMeshCommandBatchIntermediateFuture> ThreadState, ERealtimeMeshProxyUpdateStatus Status,
			TWeakPtr<const FRealtimeMesh> MeshWeak, const SceneProxyRegistry::FPublishNotification& Notification)
		{
			AsyncTask(ENamedThreads::GameThread, [ThreadState = MoveTemp(ThreadState), Status, MeshWeak = MoveTemp(MeshWeak), Notification]()
			{
				Notification.Broadcast(MeshWeak);
				ThreadState->FinalPromise.EmplaceValue(Status);
			});
		}
	}

	void FRealtimeMeshCommandBatchIntermediateFuture::FinalizeRenderThread(ERealtimeMeshProxyUpdateStatus Status)
	{
		FinishOnGameThread(this->AsShared(), Status, nullptr, SceneProxyRegistry::FPublishNotification());
	}

	void FRealtimeMeshProxyUpdateBuilder::AddMeshTask(TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshProxy&)>&& Function, bool)
	{
		Tasks.Add(MoveTemp(Function));
	}

	void FRealtimeMeshProxyUpdateBuilder::AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshLODProxy&)>&& Function, bool)
	{
		AddMeshTask([LODKey, Func = MoveTemp(Function)](FRHICommandListBase& RHICmdList, FRealtimeMeshProxy& MeshProxy)
		{
			// Non-owning; valid for this task within the current batch.
			FRealtimeMeshLODProxy* LOD = MeshProxy.FindWorkspaceLOD(LODKey);

			if (ensure(LOD != nullptr))
			{
				Func(RHICmdList, *LOD);
			}
		});
	}

	void FRealtimeMeshProxyUpdateBuilder::AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshBufferSetProxy&)>&& Function, bool)
	{
		AddLODTask(BufferSetKey.LOD(), [BufferSetKey, Func = MoveTemp(Function)](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& LOD)
		{
			FRealtimeMeshBufferSetProxy* BufferSet = LOD.FindMutableBufferSet(BufferSetKey);

			if (ensure(BufferSet != nullptr))
			{
				Func(RHICmdList, *BufferSet);
			}
		});
	}

	void FRealtimeMeshProxyUpdateBuilder::AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRHICommandListBase&, FRealtimeMeshSectionProxy&)>&& Function, bool)
	{
		AddLODTask(SectionKey.LOD(), [SectionKey, Func = MoveTemp(Function)](FRHICommandListBase& RHICmdList, FRealtimeMeshLODProxy& LOD)
		{
			FRealtimeMeshSectionProxy* Section = LOD.FindMutableSection(SectionKey);

			if (ensure(Section != nullptr))
			{
				Func(RHICmdList, *Section);
			}
		});
	}


	
	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshProxyUpdateBuilder::Commit(const TSharedRef<const FRealtimeMesh>& Mesh)
	{
		if (Tasks.IsEmpty() && InPlaceUpdates.IsEmpty() && !bNewHasNaniteData.IsSet())
		{
			return MakeFulfilledPromise<ERealtimeMeshProxyUpdateStatus>(ERealtimeMeshProxyUpdateStatus::NoUpdate).GetFuture();
		}

		if (!Mesh->GetRenderProxy(false).IsValid())
		{
			return MakeFulfilledPromise<ERealtimeMeshProxyUpdateStatus>(ERealtimeMeshProxyUpdateStatus::NoProxy).GetFuture();
		}

		// Applied to the draft this batch publishes, after its tasks; a write to the version current on the game
		// thread could land on one an in-flight batch has already cloned.
		if (bNewHasNaniteData.IsSet())
		{
			AddMeshTask([bHasNaniteData = bNewHasNaniteData.GetValue()](FRHICommandListBase&, FRealtimeMeshProxy& Proxy)
			{
				Proxy.SetHasNaniteData_GT(bHasNaniteData);
			});
			bNewHasNaniteData.Reset();
		}

		auto ThreadState = MakeShared<FRealtimeMeshCommandBatchIntermediateFuture>();

		// Fast path: only in-place updates, so overwrite the published version's buffers without
		// clone+publish. If a live snapshot shares a target, ApplyInPlace_RenderThread falls back to
		// clone+publish, which hands the new version to the scene proxies.
		if (Tasks.IsEmpty() && !InPlaceUpdates.IsEmpty())
		{
			ENQUEUE_RENDER_COMMAND(RealtimeMeshApplyInPlace)(
				[MeshWeak = Mesh.ToWeakPtr(), UpdatesToRun = MoveTemp(InPlaceUpdates), ThreadState]
				(FRHICommandListImmediate& RHICmdList) mutable
				{
					ERealtimeMeshProxyUpdateStatus Status = ERealtimeMeshProxyUpdateStatus::NoProxy;
					SceneProxyRegistry::FScopedDeferPublishNotification DeferNotification;

					if (const auto MeshPinned = MeshWeak.Pin())
					{
						const ERealtimeMeshInPlaceApplyResult Result =
							const_cast<FRealtimeMesh&>(*MeshPinned).ApplyInPlace_RenderThread(RHICmdList, UpdatesToRun);

						if (Result != ERealtimeMeshInPlaceApplyResult::NoProxy)
						{
							Status = ERealtimeMeshProxyUpdateStatus::Updated;
						}
					}

					FinishOnGameThread(ThreadState, Status, MeshWeak, DeferNotification.Notification);
				});

			Tasks.Empty();
			InPlaceUpdates.Empty();
			return ThreadState->FinalPromise.GetFuture();
		}

		// Publishing batch: in-place updates become ordinary reallocating stream tasks.
		for (FRealtimeMeshInPlaceStreamUpdate& Update : InPlaceUpdates)
		{
			AddBufferSetTask(Update.BufferSetKey, [UpdateData = Update.UpdateData](FRHICommandListBase& RHICmdList, FRealtimeMeshBufferSetProxy& BufferSet)
			{
				BufferSet.CreateOrUpdateStream(RHICmdList, UpdateData);
			});
		}
		InPlaceUpdates.Empty();

		// One render command per Commit: clone the latest proxy, apply the tasks, publish. Render commands
		// serialize, so concurrent commits never interleave. Publishing hands the version to the scene proxies,
		// so they switch between frames, never during one.
		ENQUEUE_RENDER_COMMAND(RealtimeMeshApplyAndPublish)(
			[MeshWeak = Mesh.ToWeakPtr(), TasksToRun = MoveTemp(Tasks), ThreadState]
			(FRHICommandListImmediate& RHICmdList) mutable
			{
				ERealtimeMeshProxyUpdateStatus Status = ERealtimeMeshProxyUpdateStatus::NoProxy;
				SceneProxyRegistry::FScopedDeferPublishNotification DeferNotification;
				if (const auto MeshPinned = MeshWeak.Pin())
				{
					// const_cast: publishing is render-thread state, separate from the game thread's const view.
					if (const_cast<FRealtimeMesh&>(*MeshPinned).ApplyAndPublish_RenderThread(RHICmdList, TasksToRun))
					{
						Status = ERealtimeMeshProxyUpdateStatus::Updated;
					}
				}

				FinishOnGameThread(ThreadState, Status, MeshWeak, DeferNotification.Notification);
			});

		Tasks.Empty();

		return ThreadState->FinalPromise.GetFuture();
	}
}
