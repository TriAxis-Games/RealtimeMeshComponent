// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreFwd.h"
#include "Runtime/Launch/Resources/Version.h"
#include "StaticMeshResources.h"
#include "Logging/LogMacros.h"
#include "UObject/ObjectMacros.h"
#include "RealtimeMeshCoreFwd.generated.h"


// Supported engines are 5.5-5.9, so the 5.4/5.5 macros are constant and kept only as public vocabulary.
#define RMC_ENGINE_ABOVE_5_4 (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 4))
#define RMC_ENGINE_BELOW_5_5 (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 5)
#define RMC_ENGINE_ABOVE_5_5 (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5))
#define RMC_ENGINE_BELOW_5_6 (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 6)
#define RMC_ENGINE_ABOVE_5_6 (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6))
#define RMC_ENGINE_BELOW_5_7 (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 7)
#define RMC_ENGINE_ABOVE_5_7 (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7))
#define RMC_ENGINE_BELOW_5_8 (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 8)
#define RMC_ENGINE_ABOVE_5_8 (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8))
#define RMC_ENGINE_BELOW_5_9 (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 9)
#define RMC_ENGINE_ABOVE_5_9 (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 9))
#define RMC_ENGINE_ABOVE_5_10 (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 10))

static_assert(RMC_ENGINE_ABOVE_5_5);

// Set by RealtimeMeshComponent.Build.cs (1 = Nanite::FResourcesProvider engine fork). Defaults to stock
// so headers still compile under build systems that don't supply it.
#ifndef RMC_NANITE_ENGINE_PROVIDER
	#define RMC_NANITE_ENGINE_PROVIDER 0
#endif
#ifndef RMC_NANITE_ENGINE_PROVIDER_VERSION
	#define RMC_NANITE_ENGINE_PROVIDER_VERSION 0
#endif

// Runtime Nanite needs either the provider fork or a stock engine whose GPU page layout the encoder has
// been validated against (5.5-5.9; see the version fence in NaniteEngineLayout.h before extending). Otherwise
// the Nanite module compiles to stubs. Must match TAN_NANITE_AVAILABLE (asserted in RealtimeMeshNaniteAdapter.cpp).
#define RMC_NANITE_AVAILABLE (RMC_NANITE_ENGINE_PROVIDER || (RMC_ENGINE_ABOVE_5_5 && !RMC_ENGINE_ABOVE_5_10))

#define REALTIME_MESH_MAX_TEX_COORDS MAX_STATIC_TEXCOORDS
#define REALTIME_MESH_MAX_LODS MAX_STATIC_MESH_LODS
#define REALTIME_MESH_MAX_LOD_INDEX (REALTIME_MESH_MAX_LODS - 1)

#define REALTIME_MESH_MAX_STREAM_ELEMENTS 8
#define REALTIME_MESH_NUM_INDICES_PER_PRIMITIVE 3

static_assert(REALTIME_MESH_MAX_STREAM_ELEMENTS >= REALTIME_MESH_MAX_TEX_COORDS, "REALTIME_MESH_MAX_STREAM_ELEMENTS must be large enough to contain REALTIME_MESH_MAX_TEX_COORDS");


REALTIMEMESHCOMPONENT_API DECLARE_LOG_CATEGORY_EXTERN(LogRealtimeMeshInterface, Warning, All);

namespace RealtimeMesh
{
	
	template <typename InElementType>
	using TFixedLODArray = TArray<InElementType, TFixedAllocator<REALTIME_MESH_MAX_LODS>>;
}



/** How an update reached the render proxy. */
UENUM(BlueprintType)
enum class ERealtimeMeshProxyUpdateStatus : uint8
{
	/** The mesh has no render proxy, so nothing was sent to one. Some calls also report a failure this way. */
	NoProxy,
	/** Nothing was sent to the render proxy: nothing needed to change, or the request was cancelled. */
	NoUpdate,
	/** The render proxy has the change. */
	Updated,
	/** A newer request replaced this one before it was applied, so it applied nothing. */
	Superseded,
};

enum class ERealtimeMeshBatchCreationFlags : uint8
{
	None = 0,
	ForceAllDynamic = 0x1,
	SkipStaticRayTracedSections = 0x2,
};
ENUM_CLASS_FLAGS(ERealtimeMeshBatchCreationFlags);

UENUM(BlueprintType)
enum class ERealtimeMeshOutcomePins : uint8
{
	Failure,
	Success
};