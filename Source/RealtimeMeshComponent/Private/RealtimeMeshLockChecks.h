// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "Data/RealtimeMeshUpdateBuilder.h"

// Verifies that the lock context passed to a data-layer accessor or mutator holds the lock of the mesh it is called on,
// in the mode it needs. Off where checks are compiled out (Shipping, Test).
#ifndef RMC_LOCK_CONTEXT_CHECKS
#define RMC_LOCK_CONTEXT_CHECKS DO_CHECK
#endif

namespace RealtimeMesh::Private
{
	// A context made with FRealtimeMeshLockContext's default constructor (by a subclass outside the plugin) records no
	// guard and can't be verified.
	FORCEINLINE bool IsLockContextValidFor(const FRealtimeMeshLockContext& LockContext, const FRealtimeMeshGuard& Guard, ERealtimeMeshLockMode RequiredMode)
	{
		return LockContext.GetGuard() == nullptr || LockContext.Covers(Guard, RequiredMode);
	}
}

#if RMC_LOCK_CONTEXT_CHECKS
namespace RealtimeMesh::Private
{
	// Counts a misuse and returns whether to report it (an ensure); a test expecting misuse turns the report off.
	REALTIMEMESHCOMPONENT_API bool NoteLockContextMisuse();

	// Misuses noted since startup, for tests.
	REALTIMEMESHCOMPONENT_API uint64 GetLockContextMisuseCount();

	// While one exists on a thread, misuse on that thread is counted but not reported.
	struct REALTIMEMESHCOMPONENT_API FScopedExpectLockContextMisuse
	{
		FScopedExpectLockContextMisuse();
		~FScopedExpectLockContextMisuse();
		UE_NONCOPYABLE(FScopedExpectLockContextMisuse);
	};
}

#define RMC_CHECK_LOCK_CONTEXT(LockContext, Guard, RequiredMode) \
	ensureMsgf(::RealtimeMesh::Private::IsLockContextValidFor((LockContext), (Guard), (RequiredMode)) || !::RealtimeMesh::Private::NoteLockContextMisuse(), \
		TEXT("The lock context doesn't hold this mesh's lock %s (it holds %s)"), \
		(RequiredMode) == ::RealtimeMesh::ERealtimeMeshLockMode::Write ? TEXT("for writing") : TEXT("for reading"), \
		(LockContext).GetGuard() != &(Guard) ? TEXT("another mesh's lock") : \
		(LockContext).GetLockMode() == ::RealtimeMesh::ERealtimeMeshLockMode::None ? TEXT("no lock any more") : TEXT("only the read lock"))
#else
#define RMC_CHECK_LOCK_CONTEXT(LockContext, Guard, RequiredMode) ((void)0)
#endif

// For members of the data-layer classes, which reach their mesh's guard through Context.
#define RMC_CHECK_READ_CONTEXT(LockContext) RMC_CHECK_LOCK_CONTEXT(LockContext, Context->GetGuard(), ::RealtimeMesh::ERealtimeMeshLockMode::Read)
#define RMC_CHECK_WRITE_CONTEXT(UpdateContext) RMC_CHECK_LOCK_CONTEXT(UpdateContext, Context->GetGuard(), ::RealtimeMesh::ERealtimeMeshLockMode::Write)
