// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderProxy/RealtimeMeshComponentProxy.h"
#include "RenderProxy/RealtimeMeshStaticRayTracing.h"

namespace RealtimeMesh
{
	class FRealtimeMesh;
	class FRealtimeMeshProxy;

	REALTIMEMESHCOMPONENT_API const TCHAR* LexToString(ERealtimeMeshVersionSwitch Switch);

	/** Whether the scene proxies of a mesh have to be recreated for a version switch. */
	inline bool NeedsRecreate(ERealtimeMeshVersionSwitch Switch)
	{
		return Switch != ERealtimeMeshVersionSwitch::BetweenFrames && Switch != ERealtimeMeshVersionSwitch::AtStaticMeshRegather;
	}

	/** What a scene proxy fixed when it was created or added to its scene, besides the version it draws. */
	struct FRealtimeMeshSceneProxyFacts
	{
		bool bHasVelocityStreams = false;
		bool bStaticRayTracingRelevant = false;
		// While bStaticRayTracingRelevant: the geometry of each LOD from LOD 0 that the scene cached.
		TArray<const FRayTracingGeometry*> StaticRayTracingGeometries;
		// The renderer has gathered its static mesh batches (DrawStaticElements).
		bool bStaticElementsGathered = false;
		// Slots below this have a material of the component's; the others draw with the default material.
		int32 NumMaterialSlots = TNumericLimits<int32>::Max();
		// The material relevance it was built with already includes the default material's.
		bool bMaterialRelevanceCoversDefaultMaterial = true;
	};

	/**
	 * How scene proxies built from Current can come to draw Next. SceneProxy is null for the check that covers the
	 * whole mesh: components waiting for a scene proxy, and Nanite scene proxies, which never switch.
	 */
	REALTIMEMESHCOMPONENT_API ERealtimeMeshVersionSwitch GetVersionSwitch(const FRealtimeMeshProxy& Current, const FRealtimeMeshProxy& Next, const FRealtimeMeshSceneProxyFacts* SceneProxy);

	/** GetVersionSwitch with PlanNext giving Next's static ray tracing plan (PlanStaticRayTracing), asked only for a static scene proxy. */
	REALTIMEMESHCOMPONENT_API ERealtimeMeshVersionSwitch GetVersionSwitch(const FRealtimeMeshProxy& Current, const FRealtimeMeshProxy& Next, const FRealtimeMeshSceneProxyFacts* SceneProxy,
		TFunctionRef<FRealtimeMeshStaticRayTracingPlan()> PlanNext);

	/** Whether any buffer set of the version has a PositionPrev stream that yields motion vectors on this engine. */
	bool VersionHasVelocityStreams(const FRealtimeMeshProxy& Version);

	/** Whether a section of the version uses a material slot outside [0, NumMaterialSlots). */
	bool VersionUsesMaterialSlotsFrom(const FRealtimeMeshProxy& Version, int32 NumMaterialSlots);

	/** Keeps a version alive until the renderer has finished every frame that may still use it. */
	void RetireVersion(TSharedPtr<const FRealtimeMeshProxy>&& Version);

	/**
	 * The live regular scene proxies of every mesh, so the versions the render thread publishes reach them. Scene
	 * proxies register when they're added to a scene and unregister when they're removed.
	 */
	namespace SceneProxyRegistry
	{
		void Register(FRealtimeMeshComponentSceneProxy& SceneProxy);
		void Unregister(FRealtimeMeshComponentSceneProxy& SceneProxy);

		/**
		 * Render thread: a registered scene proxy now waits for something OnEndFrame_RenderThread checks
		 * (WaitsForEndOfFrameCheck_RenderThread). Only the scene proxies added here are checked; one that stops waiting
		 * is dropped by the next check.
		 */
		void AddToEndOfFrameCheck(FRealtimeMeshComponentSceneProxy& SceneProxy);

		// Stops the end-of-frame check for overdue static mesh regathers. Module shutdown.
		void Shutdown();

		/**
		 * Render thread, end of every engine frame: a scene proxy whose static mesh regather never came (its component's
		 * transform update didn't reach the scene) is recreated instead, and one that waited for its mesh's ray tracing
		 * geometry to settle is recreated as a static one. Exported for measurements.
		 */
		REALTIMEMESHCOMPONENT_API void OnEndFrame_RenderThread();

		// Render frames a scene proxy waits for its static mesh regather before it's recreated instead.
		constexpr uint64 MaxFramesWaitingForStaticMeshRegather = 8;

		/**
		 * Render thread: asks the game thread to recreate as static, at most MaxRecreates (no limit if 0 or less), scene
		 * proxies whose mesh's ray tracing geometry has settled by Now (RecreateIfStaticRayTracingSettled_RenderThread).
		 * The rest wait for a later call, so meshes edited together don't all recreate in one frame. Returns how many asked.
		 */
		REALTIMEMESHCOMPONENT_API int32 RecreateSettledSceneProxies(uint64 Now, int32 MaxRecreates);

		/** Logs every registered scene proxy's ray tracing path (r.RealtimeMesh.RayTracing.ListSceneProxies). Any thread. */
		REALTIMEMESHCOMPONENT_API void LogRayTracingPaths();

		/** How many scene proxies of the mesh with this context are registered. For tests. */
		REALTIMEMESHCOMPONENT_API int32 NumRegistered(const FRealtimeMeshContext& Context);

		/** How many scene proxies the end-of-frame check looks at. For tests. */
		REALTIMEMESHCOMPONENT_API int32 NumInEndOfFrameCheck();

		/**
		 * Render thread, once Next has replaced Previous as the mesh's render proxy. Every scene proxy of the mesh
		 * takes Next if it can; the game thread is then told to recreate the mesh's scene proxies if any can't, or
		 * else to send their transforms, which refreshes what the renderer keeps per primitive and is when scene
		 * proxies waiting for a static mesh regather switch.
		 */
		void OnVersionPublished(const FRealtimeMesh& Mesh, const FRealtimeMeshProxy& Previous, const TSharedRef<const FRealtimeMeshProxy>& Next);

		/** The game-thread notification of a published version: recreate the mesh's scene proxies, or send their transforms. */
		struct FPublishNotification
		{
			bool bPending = false;
			bool bRecreateSceneProxies = false;

			/** Game thread: broadcasts it if pending. */
			void Broadcast(const TWeakPtr<const FRealtimeMesh>& MeshWeak) const;
		};

		/**
		 * Render thread. While one is in scope, OnVersionPublished leaves its notification in Notification instead of
		 * posting a game-thread task for it, so the caller sends it with the task it posts anyway.
		 */
		struct FScopedDeferPublishNotification
		{
			FPublishNotification Notification;

			FScopedDeferPublishNotification();
			~FScopedDeferPublishNotification();
			UE_NONCOPYABLE(FScopedDeferPublishNotification);

		private:
			FScopedDeferPublishNotification* Outer;
		};
	}
}
