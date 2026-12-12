// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/RealtimeMeshCoreFwd.h"
#include "Core/RealtimeMeshBufferSetConfig.h"
#include "RenderProxy/RealtimeMeshComponentProxy.h"

#include <atomic>

class FRayTracingGeometry;
class IConsoleVariable;

namespace RealtimeMesh
{
	class FRealtimeMeshProxy;

	/** Whether a version can be ray traced from the scene's static cache, or the first reason it can't. */
	enum class ERealtimeMeshStaticRayTracing : uint8
	{
		Static,
		// No LOD draws.
		NoLODs,
		// The LODs that draw don't run from LOD 0 without a gap (5.5-5.7 stop at the first LOD without geometry).
		LODGap,
		// A LOD that draws has no buffer set to ray trace.
		LODWithoutRayTracing,
		// A LOD ray traces more than one buffer set: a geometry group holds one geometry per LOD.
		SeveralBufferSets,
		// The ray traced buffer set is Dynamic.
		DynamicBufferSet,
		// The ray traced buffer set is CPU- or compute-writable, so its BLAS can change without a new version.
		WritableBufferSet,
		// Where the scene builds the mesh commands from the static mesh batches (5.5-5.6): another buffer set has main
		// pass sections on the static path, whose commands would bind to this geometry's segments.
		OtherStaticSections,
		// The buffer set has no built geometry for its ray traced sections (yet, or ray tracing is off).
		NoGeometry,
		// Where the scene builds the mesh commands from the static mesh batches (5.5-5.6): the geometry has segments for
		// the gaps between sections, which no batch covers.
		SegmentGaps,
		// The LODs' geometries aren't each in one geometry group at their LOD index.
		GeometryGroup,
	};

	REALTIMEMESHCOMPONENT_API const TCHAR* LexToString(ERealtimeMeshStaticRayTracing Value);

	/** What decides whether one LOD can be ray traced statically. Built from a version, or by a test. */
	struct FRealtimeMeshStaticRayTracingLOD
	{
		int32 LODIndex = INDEX_NONE;
		// Buffer sets with a section drawn in the main pass that ask for ray tracing geometry.
		int32 NumRayTracedBufferSets = 0;
		// The one ray traced buffer set's.
		ERealtimeMeshSectionDrawType DrawType = ERealtimeMeshSectionDrawType::Static;
		bool bWritable = false;
		// Another buffer set has a section drawn in the main pass on the static path.
		bool bOtherStaticMainPassSections = false;
		// The buffer set has a built geometry with one segment per ray traced section.
		bool bHasGeometry = false;
		// The geometry has disabled segments for gaps between sections.
		bool bSegmentGaps = false;
		// The geometry is in a group at this LOD's index, the same group as LOD 0's.
		bool bGeometryGrouped = false;
	};

	/**
	 * Whether LODs (the LODs that draw, in order) can be ray traced statically. bMaterialsFromStaticBatches: the scene
	 * builds the mesh commands from the static mesh batches (5.5-5.6) rather than from materials the scene proxy gives.
	 */
	REALTIMEMESHCOMPONENT_API ERealtimeMeshStaticRayTracing EvaluateStaticRayTracing(TConstArrayView<FRealtimeMeshStaticRayTracingLOD> LODs, bool bMaterialsFromStaticBatches);

	/**
	 * Whether a buffer set with Config can be ray traced statically: Static and neither CPU- nor compute-writable, so its
	 * BLAS never changes once built. Its geometry then joins a geometry group (FRealtimeMeshRayTracingState::AcquireGeometryGroup).
	 */
	inline bool CanJoinStaticRayTracingGroup(const FRealtimeMeshBufferSetConfig& Config)
	{
		return Config.DrawType == ERealtimeMeshSectionDrawType::Static && !Config.IsCPUWritable() && !Config.bComputeWritable;
	}

	/** How a version would be ray traced statically: one geometry per LOD from LOD 0, all in one geometry group. */
	struct FRealtimeMeshStaticRayTracingPlan
	{
		ERealtimeMeshStaticRayTracing Result = ERealtimeMeshStaticRayTracing::NoLODs;
		TArray<const FRayTracingGeometry*, TInlineAllocator<REALTIME_MESH_MAX_LODS>> Geometries;
#if RHI_RAYTRACING
		FRealtimeMeshRayTracingGeometryGroup Group = MakeNullRayTracingGeometryGroup();
#endif

		bool IsStatic() const { return Result == ERealtimeMeshStaticRayTracing::Static; }
	};

	/**
	 * The static ray tracing plan of Version. Any thread: it reads what a published version never changes (render lists,
	 * buffer set configs, draw masks and build signatures) and, of the geometries, their pointers, group handles and LOD
	 * indices, which are set before a geometry is initialized. It never reads a geometry's RHI state (IsValid), which the
	 * render thread changes on eviction and residency.
	 */
	REALTIMEMESHCOMPONENT_API FRealtimeMeshStaticRayTracingPlan PlanStaticRayTracing(const FRealtimeMeshProxy& Version);

	/**
	 * Whether a scene proxy whose scene cached CachedGeometries (one per LOD) can draw a version planned as Next without
	 * the scene caching anything else: Next is static and has the same geometries.
	 */
	REALTIMEMESHCOMPONENT_API bool KeepsStaticRayTracing(TConstArrayView<const FRayTracingGeometry*> CachedGeometries, const FRealtimeMeshStaticRayTracingPlan& Next);

	/** How a scene proxy is ray traced. */
	enum class ERealtimeMeshRayTracingPath : uint8
	{
		// GetDynamicRayTracingInstances, every frame.
		Dynamic,
		// Dynamic, recreated as Static once the mesh's ray tracing geometry has stayed the same for the settle frames.
		DynamicUntilSettled,
		// The scene caches the instances (static ray tracing relevant).
		Static,
	};

	REALTIMEMESHCOMPONENT_API const TCHAR* LexToString(ERealtimeMeshRayTracingPath Value);

	struct FRealtimeMeshRayTracingPathInputs
	{
		// r.RealtimeMesh.RayTracing.Static.
		bool bStaticEnabled = true;
		// Ray tracing is on and r.RayTracing.Geometry.RealtimeMeshes lets Realtime Meshes in.
		bool bRayTracingEnabled = true;
		ERealtimeMeshStaticRayTracing Plan = ERealtimeMeshStaticRayTracing::NoLODs;
		// Settle clock frames since a publish last replaced ray tracing geometry the mesh had (MAX_uint64: never).
		uint64 FramesSinceGeometryChange = MAX_uint64;
		// r.RealtimeMesh.RayTracing.StaticSettleFrames.
		uint64 SettleFrames = 0;
	};

	/** The path a scene proxy whose creator enabled static ray tracing (EnableStaticRayTracing) takes with Inputs; any other is Dynamic. */
	REALTIMEMESHCOMPONENT_API ERealtimeMeshRayTracingPath ChooseRayTracingPath(const FRealtimeMeshRayTracingPathInputs& Inputs);

	/** What a scene proxy holds about its own ray tracing path. */
	struct FRealtimeMeshRayTracingPathState
	{
		// It is static ray tracing relevant.
		bool bStatic = false;
		// Its creator called EnableStaticRayTracing.
		bool bEnabledByCreator = false;
		// It is dynamic only until its mesh's ray tracing geometry settles, and will then ask to be recreated.
		bool bWaitsToBecomeStatic = false;
		// It asked to be recreated as a static one.
		bool bRecreateRequested = false;
	};

	/** How a scene proxy in State is ray traced and, when it isn't statically, why, for logs. Inputs: the state now, the plan of the version it draws included. */
	REALTIMEMESHCOMPONENT_API FString DescribeRayTracingPath(const FRealtimeMeshRayTracingPathState& State, const FRealtimeMeshRayTracingPathInputs& Inputs);

	/** r.RealtimeMesh.RayTracing.Static. Any thread. */
	REALTIMEMESHCOMPONENT_API bool IsStaticRayTracingEnabled();

	/** r.RealtimeMesh.RayTracing.StaticSettleFrames. Any thread. */
	REALTIMEMESHCOMPONENT_API uint64 GetStaticRayTracingSettleFrames();

	/** r.RealtimeMesh.RayTracing.StaticRecreatesPerFrame: 0 or less for no limit. Any thread. */
	REALTIMEMESHCOMPONENT_API int32 GetStaticRayTracingRecreatesPerFrame();

	/**
	 * The clock the settle frames are counted on: engine frames ended, counted on the render thread at the end of every
	 * engine frame once an RMC scene proxy has been registered. One clock for the game and render threads (their own
	 * frame counters drift apart where a test ticks a world itself). Any thread.
	 */
	REALTIMEMESHCOMPONENT_API uint64 GetStaticRayTracingSettleClock();

	/** Render thread, at the end of an engine frame. */
	void AdvanceStaticRayTracingSettleClock();

	/**
	 * The sink of the console variables that decide a scene proxy's ray tracing path, which scene proxies take when
	 * they're created: recreates every Realtime Mesh component's render state. Game thread; ignored elsewhere.
	 */
	void RecreateSceneProxiesForRayTracingPath(IConsoleVariable* Variable);

	/** Ray tracing state of a mesh, shared by all its versions (FRealtimeMeshContext::GetRayTracingState). */
	class FRealtimeMeshRayTracingState
	{
	public:
		FRealtimeMeshRayTracingState() = default;
		~FRealtimeMeshRayTracingState();

		FRealtimeMeshRayTracingState(const FRealtimeMeshRayTracingState&) = delete;
		FRealtimeMeshRayTracingState& operator=(const FRealtimeMeshRayTracingState&) = delete;

		/** Render thread: Next replaced Previous as the mesh's render proxy when the settle clock read Frame. */
		REALTIMEMESHCOMPONENT_API void OnVersionPublished(const FRealtimeMeshProxy& Previous, const FRealtimeMeshProxy& Next, uint64 Frame);

		/**
		 * Whether a publish replaces ray tracing geometry: the geometries it ray traces (Before, After: in LOD and buffer set
		 * order) differ and there were some before.
		 */
		static REALTIMEMESHCOMPONENT_API bool ReplacesGeometry(TConstArrayView<const void*> Before, TConstArrayView<const void*> After);

		/** A publish replaced the mesh's ray tracing geometry when the settle clock read Frame. Any thread. */
		REALTIMEMESHCOMPONENT_API void NoteGeometryReplaced(uint64 Frame);

		/** Settle clock frames from the last publish that replaced ray tracing geometry the mesh had to Frame; MAX_uint64 if none has. Any thread. */
		REALTIMEMESHCOMPONENT_API uint64 GetFramesSinceGeometryChange(uint64 Frame) const;

#if RHI_RAYTRACING
		/**
		 * Render thread, for a new BLAS of LODIndex of a buffer set that can be ray traced statically: the geometry group
		 * it joins. A group takes one geometry per LOD, so once a LOD of the current group has had one, the next starts a
		 * new group (a previous version may still draw the old geometry). Every geometry and static scene proxy in a group
		 * holds a reference to it, so it lives as long as they do.
		 */
		FRealtimeMeshRayTracingGeometryGroup AcquireGeometryGroup(int32 LODIndex);
#endif

	private:
		// The settle clock + 1 at the last publish that replaced ray tracing geometry; 0 if none has.
		std::atomic<uint64> LastGeometryChange = 0;
#if RHI_RAYTRACING
		FCriticalSection GroupLock;
		FRealtimeMeshRayTracingGeometryGroup CurrentGroup = MakeNullRayTracingGeometryGroup();
		// LODs of CurrentGroup that have had a geometry.
		uint32 UsedGroupLODs = 0;
#endif
	};
}
