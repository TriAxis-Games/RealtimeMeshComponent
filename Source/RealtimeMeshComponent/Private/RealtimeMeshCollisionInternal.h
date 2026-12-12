// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// Test-only access to managed mesh collision rebuilds. Not in Shipping or Test builds.
#ifndef RMC_COLLISION_TEST_HOOKS
#define RMC_COLLISION_TEST_HOOKS !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
#endif

#if RMC_COLLISION_TEST_HOOKS
namespace RealtimeMesh
{
	class FRealtimeMeshManaged;
}

namespace RealtimeMesh::CollisionInternal
{
	/**
	 * Runs on the thread cooking a managed mesh's collision rebuild, after the geometry is read and before it is
	 * cooked, with the mesh being rebuilt, so a test can hold a rebuild in flight. An unset function clears it.
	 */
	REALTIMEMESHCOMPONENT_API void SetRebuildCookHookForTests(TFunction<void(const FRealtimeMeshManaged&)> Hook);

	/** What one mesh's collision rebuilds did since it was created. */
	struct FMeshCollisionStats
	{
		int32 RebuildsStarted = 0;
		int32 RebuildsApplied = 0;
		int32 RebuildsDiscarded = 0;
		// Buffer sets whose collision was read out of their streams (or from an override) and gave a mesh.
		int32 BufferSetsRead = 0;
		// Non-empty triangle meshes cooked: changed buffer sets and custom meshes.
		int32 TriangleMeshesCooked = 0;
		bool bRebuildInFlight = false;
		// A rebuild is asked for and not started yet.
		bool bRebuildPending = false;
	};

	REALTIMEMESHCOMPONENT_API FMeshCollisionStats GetMeshCollisionStatsForTests(const FRealtimeMeshManaged& Mesh);
}
#endif
