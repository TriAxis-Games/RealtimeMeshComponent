// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Data/RealtimeMeshUpdateBuilder.h"
#include "RealtimeMeshLockChecks.h"
#include "RealtimeMeshComponentModule.h"
#include "RenderingThread.h"
#include "Async/Async.h"
#include "Data/RealtimeMeshData.h"
#include "Logging/MessageLog.h"

#define LOCTEXT_NAMESPACE "RealtimeMesh"

namespace RealtimeMesh
{
	namespace
	{
		bool AreBoundsEqual(const TOptional<FBoxSphereBounds3f>& A, const TOptional<FBoxSphereBounds3f>& B)
		{
			if (A.IsSet() != B.IsSet())
			{
				return false;
			}
			return !A.IsSet() || (A->Origin == B->Origin && A->BoxExtent == B->BoxExtent && A->SphereRadius == B->SphereRadius);
		}

		void BroadcastBoundsChangedOnGameThread(const FRealtimeMeshContextRef& Context)
		{
			if (IsInGameThread())
			{
				Context->OnBoundsChanged().Broadcast();
				return;
			}

			AsyncTask(ENamedThreads::GameThread, [ContextWeak = Context.ToWeakPtr()]()
			{
				if (const FRealtimeMeshContextPtr Pinned = ContextWeak.Pin())
				{
					Pinned->OnBoundsChanged().Broadcast();
				}
			});
		}
	}

	FRealtimeMeshAccessContext::FRealtimeMeshAccessContext(const TSharedRef<const FRealtimeMesh>& InMesh)
		: FRealtimeMeshLockContext(InMesh->GetContext()->GetGuard(), ERealtimeMeshLockMode::Read)
		, ReadGuard(InMesh->GetContext()->GetGuard())
		, Resources(InMesh->GetContext())
	{ }

	FRealtimeMeshAccessContext::FRealtimeMeshAccessContext(const FRealtimeMeshContextRef& InResources)
		: FRealtimeMeshLockContext(InResources->GetGuard(), ERealtimeMeshLockMode::Read)
		, ReadGuard(InResources->GetGuard())
		, Resources(InResources)
	{ }

	FRealtimeMeshUpdateContext::FRealtimeMeshUpdateContext(const TSharedRef<FRealtimeMesh>& InMesh)
		: FRealtimeMeshUpdateContext(InMesh->GetContext(), InMesh)
	{
	}

	// The owner can be gone already; the context then applies nothing (see GetState) and Commit resolves NoProxy.
	FRealtimeMeshUpdateContext::FRealtimeMeshUpdateContext(const FRealtimeMeshContextRef& InResources)
		: FRealtimeMeshUpdateContext(InResources, InResources->GetOwner())
	{
	}

	FRealtimeMeshUpdateContext::FRealtimeMeshUpdateContext(const FRealtimeMeshContextRef& InResources, const FRealtimeMeshPtr& InMesh)
		: FRealtimeMeshLockContext(InResources->GetGuard(), ERealtimeMeshLockMode::Write)
		, WriteGuard(InResources->GetGuard())
		, ProxyBuilder(!InMesh.IsValid() || !InMesh->GetRenderProxy().IsValid())
		, Resources(InResources)
		, UpdateState(InMesh.IsValid() ? InMesh->CreateUpdateState() : MakeShared<FRealtimeMeshUpdateState>())
		, bCommitted(false)
		, BoundsAtStart(InMesh.IsValid() ? InMesh->GetLocalBounds(*this) : TOptional<FBoxSphereBounds3f>())
		, bStateFromOwner(InMesh.IsValid())
	{
	}

	FRealtimeMeshUpdateContext::~FRealtimeMeshUpdateContext()
	{
		if (!bCommitted)
		{
			Commit();
		}
	}

	FRHICommandList& FRealtimeMeshUpdateContext::GetRHICmdList()
	{
		CheckNotCommitted();
		// Lazy, so config-only updates never pay for a command list or its submission.
		if (!RHICmdList.IsValid())
		{
			RHICmdList = MakeUnique<FRHICommandList>();
			RHICmdList->SwitchPipeline(ERHIPipeline::Graphics);
		}
		return *RHICmdList;
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshUpdateContext::Commit()
	{
		CheckNotCommitted();

		auto SendCmdListIfReady = [&]()
		{
			if (RHICmdList)
			{
				RHICmdList->FinishRecording();

				ENQUEUE_RENDER_COMMAND(RealtimeMeshAsyncSubmission)(
					[RHIAsyncCmdList = RHICmdList.Release()](FRHICommandListImmediate& CmdList)
					{
						CmdList.QueueAsyncCommandListSubmit(RHIAsyncCmdList);
					});
			}
		};

		if (auto Mesh = Resources->GetOwner())
		{
			Mesh->FinalizeUpdate(*this);

			// Write lock still held: subscribers copy dirty state out and defer real work.
			Resources->OnUpdateCommitted().Broadcast(*this);

			SendCmdListIfReady();

			const bool bProxyIgnored = !ProxyBuilder.IsValid();
			TFuture<ERealtimeMeshProxyUpdateStatus> Result = bProxyIgnored
				? MakeFulfilledPromise<ERealtimeMeshProxyUpdateStatus>(ERealtimeMeshProxyUpdateStatus::NoProxy).GetFuture()
				: ProxyBuilder.Commit(Mesh.ToSharedRef());

			const TOptional<FBoxSphereBounds3f> NewBounds = Mesh->GetLocalBounds(*this);
			const bool bBoundsChanged = !AreBoundsEqual(BoundsAtStart, NewBounds);

			bCommitted = true;

			// Release this context's lock first; the handlers run on the game thread.
			WriteGuard.Unlock();
			ClearLockMode();
			if (bBoundsChanged)
			{
				BroadcastBoundsChangedOnGameThread(Resources);
			}
			return Result;
		}

		SendCmdListIfReady();
		bCommitted = true;
		return MakeFulfilledPromise<ERealtimeMeshProxyUpdateStatus>(ERealtimeMeshProxyUpdateStatus::NoProxy).GetFuture();
	}


	namespace
	{
		// The task is skipped; the commit's other tasks still apply.
		void LogMissingElement(const TCHAR* ElementType, const FString& Key, const FText& MessageFormat)
		{
			UE_LOG(LogRealtimeMesh, Error, TEXT("Failed to find %s %s"), ElementType, *Key);
			FMessageLog("RealtimeMesh").Error(FText::Format(MessageFormat, FText::FromString(Key)));
		}
	}

	void FRealtimeMeshTaskBuilderBase::RunTasks(FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh)
	{
		for (auto& Task : Tasks)
		{
			Task(LockContext, Mesh);
		}
		// Cleared so a later Execute/Commit on the same builder doesn't re-run applied tasks.
		Tasks.Empty();
	}

	void FRealtimeMeshTaskBuilderBase::AddMeshTask(TaskFunctionType&& Function)
	{
		Tasks.Add(MoveTemp(Function));
	}

	void FRealtimeMeshTaskBuilderBase::AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMeshLOD&)>&& Function)
	{
		AddMeshTask([LODKey, Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh)
		{
			const FRealtimeMeshLODPtr LOD = Mesh.GetLOD(LockContext, LODKey);

			if (LOD.IsValid())
			{
				Func(LockContext, *LOD.Get());
			}
			else
			{
				LogMissingElement(TEXT("LOD"), LODKey.ToString(), LOCTEXT("RealtimeMeshTaskBuilder_LODTask", "RealtimeMeshTaskBuilder_LODTask: Failed to find LOD {0}"));
			}
		});
	}

	void FRealtimeMeshTaskBuilderBase::AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMeshBufferSet&)>&& Function)
	{
		AddLODTask(BufferSetKey.LOD(), [BufferSetKey, Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshLOD& LOD)
		{
			const FRealtimeMeshBufferSetPtr BufferSet = LOD.GetBufferSet(LockContext, BufferSetKey);

			if (BufferSet.IsValid())
			{
				Func(LockContext, *BufferSet.Get());
			}
			else
			{
				LogMissingElement(TEXT("BufferSet"), BufferSetKey.ToString(), LOCTEXT("RealtimeMeshTaskBuilder_BufferSetTask", "RealtimeMeshTaskBuilder_BufferSetTask: Failed to find BufferSet {0}"));
			}
		});
	}

	void FRealtimeMeshTaskBuilderBase::AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRealtimeMeshLockContext&, const FRealtimeMeshSection&)>&& Function)
	{
		AddBufferSetTask(SectionKey.BufferSet(), [SectionKey, Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSet& BufferSet)
		{
			const FRealtimeMeshSectionPtr Section = BufferSet.GetSection(LockContext, SectionKey);

			if (Section.IsValid())
			{
				Func(LockContext, *Section.Get());
			}
			else
			{
				LogMissingElement(TEXT("Section"), SectionKey.ToString(), LOCTEXT("RealtimeMeshTaskBuilder_Section", "RealtimeMeshTaskBuilder_Section: Failed to find Section {0}"));
			}
		});
	}


	void FRealtimeMeshAccessor::Execute(const TSharedRef<const FRealtimeMesh>& Mesh)
	{
		FRealtimeMeshAccessContext LockContext(Mesh);
		RunTasks(LockContext, *Mesh);
	}


	// These casts are safe: Commit always passes an FRealtimeMeshUpdateContext, and the elements
	// are mutable objects that the base task signature merely views as const.

	void FRealtimeMeshUpdateBuilder::AddMeshTask(TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMesh&)>&& Function)
	{
		FRealtimeMeshTaskBuilderBase::AddMeshTask([Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMesh& Mesh)
		{
			RMC_CHECK_LOCK_CONTEXT(LockContext, Mesh.GetContext()->GetGuard(), ERealtimeMeshLockMode::Write);
			Func(static_cast<FRealtimeMeshUpdateContext&>(LockContext), const_cast<FRealtimeMesh&>(Mesh));
		});
	}

	void FRealtimeMeshUpdateBuilder::AddLODTask(const FRealtimeMeshLODKey& LODKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMeshLOD&)>&& Function)
	{
		FRealtimeMeshTaskBuilderBase::AddLODTask(LODKey, [Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshLOD& LOD)
		{
			Func(static_cast<FRealtimeMeshUpdateContext&>(LockContext), const_cast<FRealtimeMeshLOD&>(LOD));
		});
	}

	void FRealtimeMeshUpdateBuilder::AddBufferSetTask(const FRealtimeMeshBufferSetKey& BufferSetKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMeshBufferSet&)>&& Function)
	{
		FRealtimeMeshTaskBuilderBase::AddBufferSetTask(BufferSetKey, [Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshBufferSet& BufferSet)
		{
			Func(static_cast<FRealtimeMeshUpdateContext&>(LockContext), const_cast<FRealtimeMeshBufferSet&>(BufferSet));
		});
	}

	void FRealtimeMeshUpdateBuilder::AddSectionTask(const FRealtimeMeshSectionKey& SectionKey, TUniqueFunction<void(FRealtimeMeshUpdateContext&, FRealtimeMeshSection&)>&& Function)
	{
		FRealtimeMeshTaskBuilderBase::AddSectionTask(SectionKey, [Func = MoveTemp(Function)](FRealtimeMeshLockContext& LockContext, const FRealtimeMeshSection& Section)
		{
			Func(static_cast<FRealtimeMeshUpdateContext&>(LockContext), const_cast<FRealtimeMeshSection&>(Section));
		});
	}

	TFuture<ERealtimeMeshProxyUpdateStatus> FRealtimeMeshUpdateBuilder::Commit(const TSharedRef<FRealtimeMesh>& Mesh)
	{
		FRealtimeMeshUpdateContext UpdateContext(Mesh);
		RunTasks(UpdateContext, *Mesh);
		return UpdateContext.Commit();
	}
}

#undef LOCTEXT_NAMESPACE
