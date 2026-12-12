// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RealtimeMeshGuard.h"

#include "Data/RealtimeMeshData.h"
#include "Data/RealtimeMeshShared.h"
#include "RealtimeMeshUpdateDiagnostics.h"
#include "RealtimeMeshLockChecks.h"

#include <atomic>

namespace RealtimeMesh
{
	namespace Threading::Private
	{
		static thread_local TMap<FRealtimeMeshGuard*, FRealtimeMeshGuardThreadState> ActiveThreadLocks;

		// Zero-depth entries are kept to avoid per-cycle insert/remove churn; this caps how many a thread
		// retains so destroyed guards can't grow the map without bound.
		constexpr int32 PersistentLockEntryBudget = 64;

#if RMC_UPDATE_DIAGNOSTICS
		static thread_local uint64 ThreadLockCount = 0;
		FORCEINLINE void CountLock() { ++ThreadLockCount; }
#else
		FORCEINLINE void CountLock() { }
#endif
	}

	uint64 Diagnostics::GetThreadGuardLockCount()
	{
#if RMC_UPDATE_DIAGNOSTICS
		return Threading::Private::ThreadLockCount;
#else
		return 0;
#endif
	}
	
	void FRealtimeMeshGuard::ReadLock()
	{
		Threading::Private::CountLock();
		Threading::Private::FRealtimeMeshGuardThreadState& State = Threading::Private::ActiveThreadLocks.FindOrAdd(this);
		State.ReadDepth++;

		const uint32 ThisThreadId = FPlatformTLS::GetCurrentThreadId();

		// Skip the inner lock if this thread already holds the write lock.
		if (CurrentWriterThreadId.Load() != ThisThreadId && State.ReadDepth == 1)
		{
			InnerLock.ReadLock();
		}
	}
	
	void FRealtimeMeshGuard::WriteLock()
	{
		Threading::Private::CountLock();
		Threading::Private::FRealtimeMeshGuardThreadState& State = Threading::Private::ActiveThreadLocks.FindOrAdd(this);
		State.WriteDepth++;
		
		const uint32 ThisThreadId = FPlatformTLS::GetCurrentThreadId();

		if (CurrentWriterThreadId.Load() != ThisThreadId)
		{
			// Read->write upgrade isn't supported.
			check(State.ReadDepth == 0);

			InnerLock.WriteLock();
			CurrentWriterThreadId.Store(ThisThreadId);
		}
	}
	
	void FRealtimeMeshGuard::ReadUnlock()
	{
		Threading::Private::FRealtimeMeshGuardThreadState* State = Threading::Private::ActiveThreadLocks.Find(this);
		checkf(State != nullptr, TEXT("ReadUnlock called when the thread doesn't hold the lock."));
		checkf(State->ReadDepth > 0, TEXT("ReadUnlock called when the thread doesn't hold the lock."));
		State->ReadDepth--;

		const uint32 ThisThreadId = FPlatformTLS::GetCurrentThreadId();

		if (CurrentWriterThreadId.Load() != ThisThreadId && State->ReadDepth == 0)
		{
			InnerLock.ReadUnlock();
		}

		// Keep the zero-depth entry (treated as not held) unless past the budget.
		if (State->ReadDepth == 0 && State->WriteDepth == 0 && Threading::Private::ActiveThreadLocks.Num() > Threading::Private::PersistentLockEntryBudget)
		{
			Threading::Private::ActiveThreadLocks.Remove(this);
		}
	}

	void FRealtimeMeshGuard::WriteUnlock()
	{
		const uint32 ThisThreadId = FPlatformTLS::GetCurrentThreadId();

		if (CurrentWriterThreadId.Load() == ThisThreadId)
		{
			Threading::Private::FRealtimeMeshGuardThreadState* State = Threading::Private::ActiveThreadLocks.Find(this);
			checkf(State != nullptr, TEXT("WriteUnlock called when the thread doesn't hold the lock."));
			checkf(State->WriteDepth > 0, TEXT("WriteUnlock called when the thread doesn't hold the lock."));
			State->WriteDepth--;

			if (State->WriteDepth == 0)
			{
				CurrentWriterThreadId.Store(0);
				InnerLock.WriteUnlock();

				// Write->read downgrade: reads taken while writing never acquired the inner read lock, so
				// acquire it now for the eventual ReadUnlock. Must come after the write unlock, since
				// FRWLock can't be read-locked by the thread holding its write lock (deadlock).
				if (State->ReadDepth > 0)
				{
					InnerLock.ReadLock();
				}
			}

			// The zero-depth entry is deliberately left in the map (see ReadUnlock).
			if (State->ReadDepth == 0 && State->WriteDepth == 0 && Threading::Private::ActiveThreadLocks.Num() > Threading::Private::PersistentLockEntryBudget)
			{
				Threading::Private::ActiveThreadLocks.Remove(this);
			}
		}
		else
		{
			checkf(false, TEXT("WriteUnlock called when the thread doesn't hold the lock."));
		}
	}

	bool FRealtimeMeshGuard::IsWriteLocked()
	{
		// Find, not FindOrAdd, so queries never insert TLS entries.
		const Threading::Private::FRealtimeMeshGuardThreadState* State = Threading::Private::ActiveThreadLocks.Find(this);
		const uint32 ThisThreadId = FPlatformTLS::GetCurrentThreadId();
		return State != nullptr && State->WriteDepth > 0 && CurrentWriterThreadId.Load() == ThisThreadId;
	}

	bool FRealtimeMeshGuard::IsReadLocked()
	{
		const Threading::Private::FRealtimeMeshGuardThreadState* State = Threading::Private::ActiveThreadLocks.Find(this);
		const uint32 ThisThreadId = FPlatformTLS::GetCurrentThreadId();
		return State != nullptr && (State->ReadDepth > 0 || (State->WriteDepth > 0 && CurrentWriterThreadId.Load() == ThisThreadId));
	}


	FRealtimeMeshScopeGuardRead::FRealtimeMeshScopeGuardRead(FRealtimeMeshGuard& InGuard, bool bLockImmediately)
		: Guard(InGuard)
		  , bIsLocked(false)
	{
		if (bLockImmediately)
		{
			Guard.ReadLock();
			bIsLocked = true;
		}
	}

	FRealtimeMeshScopeGuardRead::FRealtimeMeshScopeGuardRead(const FRealtimeMeshContextRef& InContext, bool bLockImmediately)
		: FRealtimeMeshScopeGuardRead(InContext->GetGuard(), bLockImmediately)
	{ }

	FRealtimeMeshScopeGuardRead::FRealtimeMeshScopeGuardRead(const FRealtimeMeshPtr& InMesh, bool bLockImmediately)
		: FRealtimeMeshScopeGuardRead(InMesh->GetContext(), bLockImmediately)
	{ }


	FRealtimeMeshScopeGuardWrite::FRealtimeMeshScopeGuardWrite(FRealtimeMeshGuard& InGuard, bool bLockImmediately)
		: Guard(InGuard)
		  , bIsLocked(false)
	{
		if (bLockImmediately)
		{
			Guard.WriteLock();
			bIsLocked = true;
		}
	}

	FRealtimeMeshScopeGuardWrite::FRealtimeMeshScopeGuardWrite(const FRealtimeMeshContextRef& InContext, bool bLockImmediately)
		: FRealtimeMeshScopeGuardWrite(InContext->GetGuard(), bLockImmediately)
	{ }
	
	FRealtimeMeshScopeGuardWrite::FRealtimeMeshScopeGuardWrite(const FRealtimeMeshPtr& InMesh, bool bLockImmediately)
		: FRealtimeMeshScopeGuardWrite(InMesh->GetContext(), bLockImmediately)
	{ }

	FRealtimeMeshScopeGuardWriteCheck::FRealtimeMeshScopeGuardWriteCheck(const FRealtimeMeshContextRef& Context): FRealtimeMeshScopeGuardWriteCheck(Context->GetGuard())
	{
	}

	FRealtimeMeshScopeGuardReadCheck::FRealtimeMeshScopeGuardReadCheck(const FRealtimeMeshContextRef& Context): FRealtimeMeshScopeGuardReadCheck(Context->GetGuard())
	{
	}

#if RMC_LOCK_CONTEXT_CHECKS
	namespace Private
	{
		namespace
		{
			std::atomic<uint64> GLockContextMisuseCount{ 0 };
			thread_local int32 GExpectLockContextMisuseDepth = 0;
		}

		bool NoteLockContextMisuse()
		{
			GLockContextMisuseCount.fetch_add(1, std::memory_order_relaxed);
			return GExpectLockContextMisuseDepth == 0;
		}

		uint64 GetLockContextMisuseCount()
		{
			return GLockContextMisuseCount.load(std::memory_order_relaxed);
		}

		FScopedExpectLockContextMisuse::FScopedExpectLockContextMisuse()
		{
			++GExpectLockContextMisuseDepth;
		}

		FScopedExpectLockContextMisuse::~FScopedExpectLockContextMisuse()
		{
			--GExpectLockContextMisuseDepth;
		}
	}
#endif
}
