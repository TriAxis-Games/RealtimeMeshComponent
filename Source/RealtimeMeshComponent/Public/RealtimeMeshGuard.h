// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"

namespace RealtimeMesh
{
	namespace Threading::Private
	{
		// Per-thread recursive read/write depth for one guard (16 bits each).
		class FRealtimeMeshGuardThreadState
		{
		public:
			FRealtimeMeshGuardThreadState()
				: WriteDepth(0)
				, ReadDepth(0)
			{
			}

			uint16 WriteDepth;
			uint16 ReadDepth;
		};
	}


	
	/**
	 * Recursive read/write lock protecting realtime mesh data. A thread may nest reads and writes, and
	 * read while writing, but upgrading a held read lock to write is a check() failure.
	 * Fairness follows the underlying FRWLock.
	 *
	 * Releasing the last write lock while still holding reads (write->read downgrade) is not atomic:
	 * the write lock is released, then the read lock taken, so another writer can run in between.
	 * Re-check anything read under the write lock before relying on it under the read lock.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshGuard
	{
	public:
		FRealtimeMeshGuard()
			: CurrentWriterThreadId(0)
		{ }

		~FRealtimeMeshGuard() { }

		FRealtimeMeshGuard(const FRealtimeMeshGuard& InOther) = delete;
		FRealtimeMeshGuard(FRealtimeMeshGuard&& InOther) = delete;
		FRealtimeMeshGuard& operator=(const FRealtimeMeshGuard& InOther) = delete;
		FRealtimeMeshGuard& operator=(FRealtimeMeshGuard&& InOther) = delete;

		void ReadLock();
		void WriteLock();
		void ReadUnlock();
		void WriteUnlock();

		bool IsWriteLocked();
		bool IsReadLocked();

	private:
		TAtomic<uint32> CurrentWriterThreadId;
		FRWLock InnerLock;
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshScopeGuardRead
	{
	public:
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardRead(FRealtimeMeshGuard& InGuard, bool bLockImmediately = true);
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardRead(const FRealtimeMeshContextRef& InContext, bool bLockImmediately = true);
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardRead(const FRealtimeMeshPtr& InMesh, bool bLockImmediately = true);

		void Lock()
		{
			check(!bIsLocked)
			Guard.ReadLock();
			bIsLocked = true;
		}

		void Unlock()
		{
			check(bIsLocked);
			Guard.ReadUnlock();
			bIsLocked = false;
		}

		~FRealtimeMeshScopeGuardRead()
		{
			if (bIsLocked)
			{
				Guard.ReadUnlock();
			}
		}

	private:
		FRealtimeMeshGuard& Guard;
		bool bIsLocked;

		UE_NONCOPYABLE(FRealtimeMeshScopeGuardRead);
	};


	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshScopeGuardWrite
	{
	public:
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardWrite(FRealtimeMeshGuard& InGuard, bool bLockImmediately = true);
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardWrite(const FRealtimeMeshContextRef& InContext, bool bLockImmediately = true);
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardWrite(const FRealtimeMeshPtr& InMesh, bool bLockImmediately = true);

		void Lock()
		{
			check(!bIsLocked)
			Guard.WriteLock();
			bIsLocked = true;
		}

		void Unlock()
		{
			check(bIsLocked);
			Guard.WriteUnlock();
			bIsLocked = false;
		}

		~FRealtimeMeshScopeGuardWrite()
		{
			if (bIsLocked)
			{
				Guard.WriteUnlock();
			}
		}

	private:
		FRealtimeMeshGuard& Guard;
		bool bIsLocked;

		UE_NONCOPYABLE(FRealtimeMeshScopeGuardWrite);
	};

	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshScopeGuardWriteCheck
	{		
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardWriteCheck(FRealtimeMeshGuard& InGuard)
			: Guard(InGuard)
		{
			check(Guard.IsWriteLocked());
		}
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardWriteCheck(const FRealtimeMeshContextRef& Context);

		~FRealtimeMeshScopeGuardWriteCheck()
		{
			check(Guard.IsWriteLocked());
		}
		
	private:
		UE_NONCOPYABLE(FRealtimeMeshScopeGuardWriteCheck);

		FRealtimeMeshGuard& Guard;
	};
	
	struct REALTIMEMESHCOMPONENT_API FRealtimeMeshScopeGuardReadCheck
	{		
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardReadCheck(FRealtimeMeshGuard& InGuard)
			: Guard(InGuard)
		{
			check(Guard.IsReadLocked());
		}
		UE_NODISCARD_CTOR explicit FRealtimeMeshScopeGuardReadCheck(const FRealtimeMeshContextRef& Context);

		~FRealtimeMeshScopeGuardReadCheck()
		{
			check(Guard.IsReadLocked());
		}
		
	private:
		UE_NONCOPYABLE(FRealtimeMeshScopeGuardReadCheck);

		FRealtimeMeshGuard& Guard;
	};
}
