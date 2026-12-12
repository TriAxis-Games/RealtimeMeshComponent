// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RealtimeMeshSectionProxy.h"
#include "PrimitiveSceneProxy.h"
#include "SceneManagement.h"
#include "Core/RealtimeMeshEngineCompat.h"

#include <atomic>

class UBodySetup;
class URealtimeMeshComponent;
class FRayTracingInstanceCollector;
struct FKAggregateGeom;
struct FRayTracingInstance;

namespace RealtimeMesh
{
	class FRealtimeMeshDebugVertexFactory;

	/** How a scene proxy comes to draw a newer version of its mesh. */
	enum class ERealtimeMeshVersionSwitch : uint8
	{
		// It switches on the render thread, between frames.
		BetweenFrames,
		// It switches when the scene next gathers its static mesh batches: at the transform update the component
		// sends after the publish.
		AtStaticMeshRegather,

		// The rest need the scene proxy recreated, each for what can't change under a live one.
		InitialVersion,
		NaniteResources,
		DistanceField,
		CardRepresentation,
		CrossesEmpty,
		VelocityStreams,
		StaticRayTracing,
		StaticDrawPathWithLumenCards,
		MaterialRelevance,
	};

	/**
	 * The LOD of Version that Bounds draw at in View, as RMC's scene proxies pick it: among the LODs that draw
	 * (FRealtimeMeshProxy::GetLODForScreenRadiusSquared), with the view's LOD distance factor and the static mesh LOD
	 * distance scalability setting applied. At or after MinLOD, unless no LOD that draws is: then the last one.
	 * INDEX_NONE when no LOD draws. Render thread, or the parallel tasks that gather ray tracing instances.
	 */
	REALTIMEMESHCOMPONENT_API int32 ComputeRealtimeMeshLOD(const FRealtimeMeshProxy& Version, const FBoxSphereBounds& Bounds, const FSceneView& View, int32 MinLOD = 0);

#if RHI_RAYTRACING
#if RMC_ENGINE_HAS_RAY_TRACING_FGEOMETRYGROUPHANDLE
	using FRealtimeMeshRayTracingGeometryGroup = RayTracing::FGeometryGroupHandle;
#else
	using FRealtimeMeshRayTracingGeometryGroup = RayTracing::GeometryGroupHandle;
#endif

	inline FRealtimeMeshRayTracingGeometryGroup MakeNullRayTracingGeometryGroup()
	{
#if RMC_ENGINE_RAY_TRACING_GROUP_HANDLE_IS_STRUCT
		return FRealtimeMeshRayTracingGeometryGroup();
#else
		return INDEX_NONE;
#endif
	}

	inline bool IsNullRayTracingGeometryGroup(const FRealtimeMeshRayTracingGeometryGroup& Group)
	{
#if RMC_ENGINE_RAY_TRACING_GROUP_HANDLE_IS_STRUCT
		return Group.IsNull();
#else
		return Group == INDEX_NONE;
#endif
	}

	/** Whether r.RayTracing.Geometry.RealtimeMeshes lets Realtime Meshes into ray tracing. Render thread, or the parallel tasks that gather ray tracing instances. */
	REALTIMEMESHCOMPONENT_API bool ShouldRayTraceRealtimeMeshes();

	/** Whether Version has ray tracing geometry in a LOD that draws: what GatherRealtimeMeshRayTracingInstances can add. */
	REALTIMEMESHCOMPONENT_API bool HasRealtimeMeshRayTracingGeometry(const FRealtimeMeshProxy& Version);

	/**
	 * Whether a Nanite scene proxy of Version has a ray tracing representation (its regular LODs): ray tracing is
	 * allowed, the engine's Nanite ray tracing is off (r.RayTracing.Nanite.Mode 0, which would read ray tracing data
	 * from the Nanite resources) and Version has ray tracing geometry.
	 */
	REALTIMEMESHCOMPONENT_API bool IsRayTracedThroughNaniteSceneProxy(const FRealtimeMeshProxy& Version);

	/**
	 * Call on the render thread when the ray tracing instances SceneProxy submits change (another version, a new
	 * transform): makes the scene recompute the instance flags it keeps for the primitive, which some engine versions
	 * only ever add to.
	 */
	REALTIMEMESHCOMPONENT_API void OnRealtimeMeshRayTracingInstancesChanged(FPrimitiveSceneProxy& SceneProxy);

	/**
	 * The ray tracing instances a scene proxy builds from the version it draws, kept so that every frame after the
	 * first one that picks a LOD hands the renderer views of them instead of building mesh batches again. Invalidate
	 * it on the render thread, between frames, whenever the version or anything else the mesh batches depend on
	 * changes; instances already handed out live until the frame in flight is done.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshRayTracingInstanceCache
	{
	public:
		struct FInstance
		{
			const FRayTracingGeometry* Geometry = nullptr;
			TArray<FMeshBatch> Materials;
		};

		FRealtimeMeshRayTracingInstanceCache();

		void Invalidate();

		/** LODIndex's instances, made by Build the first time it's asked for. Callable from parallel gathering tasks. */
		const TArray<FInstance>& FindOrBuild(int32 LODIndex, TFunctionRef<void(TArray<FInstance>&)> Build);

		// The instances per LOD; defined in the implementation.
		struct FData;

	private:
		TSharedPtr<FData> Data;
	};

	/**
	 * Adds the ray tracing instances of Version that SceneProxy shows to Collector; call it from
	 * GetDynamicRayTracingInstances, which 5.6-5.8 call on parallel tasks by default (this only reads the immutable
	 * version and SceneProxy). Takes the LOD SceneProxy's bounds draw at in the collector's first view
	 * (ComputeRealtimeMeshLOD), or the next one with ray tracing geometry, and adds, for every view, one instance per
	 * buffer set of it with ray tracing geometry, with a material for each of its main pass sections: the section's slot
	 * material in Materials, or the default material for a slot without one. Ray traced shadows follow SceneProxy's
	 * shadow settings and each section's bCastsShadow. PlaceInstance sets an instance's transforms; returning false
	 * skips that instance. Adds nothing while ShouldRayTraceRealtimeMeshes is false. Geometry the renderer can't use
	 * yet (evicted on 5.8, or with a build pending where the renderer drops it) is referenced instead, and its build
	 * raised in priority. With a Cache, the materials are built once per LOD and handed out as views (MaterialsView),
	 * so PlaceInstance should set views too (InstanceTransformsView) or the transform count only.
	 */
	REALTIMEMESHCOMPONENT_API void GatherRealtimeMeshRayTracingInstances(FRayTracingInstanceCollector& Collector, const FPrimitiveSceneProxy& SceneProxy,
		const FRealtimeMeshProxy& Version, const FRealtimeMeshMaterialProxyMap& Materials, TFunctionRef<bool(FRayTracingInstance&)> PlaceInstance,
		FRealtimeMeshRayTracingInstanceCache* Cache = nullptr);
#endif

	/** Runtime mesh scene proxy */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshComponentSceneProxy : public FPrimitiveSceneProxy
	{
	private:
		// The published version this scene proxy draws. A newer one replaces it on the render thread when this
		// scene proxy can draw it without being recreated (OfferVersion_RenderThread).
		TSharedRef<const FRealtimeMeshProxy> RealtimeMeshProxy;

		// A newer version to switch to when the scene gathers the static mesh batches again (OnTransformChanged).
		TSharedPtr<const FRealtimeMeshProxy> VersionAtStaticMeshRegather;
		// Render frame VersionAtStaticMeshRegather was set in, for the fallback that recreates a scene proxy whose
		// switch never happens.
		uint64 VersionAtStaticMeshRegatherFrame = 0;

		// The component, for the game-thread requests the scene proxy makes itself. Only dereferenced on the game thread.
		TWeakObjectPtr<URealtimeMeshComponent> OwningComponent;

		FRealtimeMeshMaterialProxyMap MaterialMap;


#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		// A copy of the body's simple shapes for the collision view (null when there are none to draw). Collision
		// updates replace the body, so the component sends a new copy instead of the render thread reading the UBodySetup.
		TSharedPtr<const FKAggregateGeom> CollisionGeometry;
#endif

		FMaterialRelevance MaterialRelevance;

		// Slots below this have a material; sections using any other slot draw with the default material.
		int32 NumMaterialSlots = 0;

		uint32 bAnyMaterialUsesDithering : 1;
		// MaterialRelevance already holds everything the default material's relevance would add.
		uint32 bMaterialRelevanceCoversDefaultMaterial : 1;
		uint32 bSupportsRayTracing : 1;
		uint32 bHasVelocityStreams : 1;
		// Registered to receive the versions the render thread publishes.
		uint32 bReceivesPublishedVersions : 1;
		// Set while ApplyWorldOffset or ApplyLateUpdateTransform move the scene proxy: they call OnTransformChanged
		// without the scene removing the static mesh batches.
		uint32 bInTransformWithoutStaticMeshUpdate : 1;
		// The scene caches this scene proxy's ray tracing instances (static ray tracing relevant). Fixed before the scene
		// proxy is added to a scene (EnableStaticRayTracing).
		uint32 bStaticRayTracing : 1;
		// Its creator let it be ray traced statically (EnableStaticRayTracing).
		uint32 bStaticRayTracingEnabled : 1;
		// Render thread: dynamic only until the mesh's ray tracing geometry settles; the version drawn could be static.
		uint32 bStaticRayTracingWhenSettled : 1;
		// Render thread: asked the game thread to recreate this scene proxy as a static one.
		uint32 bStaticRayTracingRequested : 1;

		// Set once the renderer has gathered the static mesh batches, which it keeps until the primitive is removed.
		std::atomic<bool> bStaticElementsGathered = false;

#if RHI_RAYTRACING
		FRealtimeMeshRayTracingInstanceCache RayTracingInstances;

		// While bStaticRayTracing: the geometry of each LOD from LOD 0, all in StaticRayTracingGroup, as the scene caches
		// them. Every version this scene proxy draws has these same geometries, which keeps them alive.
		TArray<const FRayTracingGeometry*> StaticRayTracingGeometries;
		FRealtimeMeshRayTracingGeometryGroup StaticRayTracingGroup = MakeNullRayTracingGeometryGroup();
#endif

	public:
		FRealtimeMeshComponentSceneProxy(URealtimeMeshComponent* Component, const TSharedRef<const FRealtimeMeshProxy>& InRealtimeMeshProxy);

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		/** A copy of the body's simple shapes for the collision view; null when it has none to draw (none, or complex as simple). */
		static TSharedPtr<const FKAggregateGeom> MakeCollisionViewGeometry(const UBodySetup* BodySetup);

		void SetCollisionGeometry_RenderThread(const TSharedPtr<const FKAggregateGeom>& InGeometry) { CollisionGeometry = InGeometry; }
		const FKAggregateGeom* GetCollisionGeometry_RenderThread() const { return CollisionGeometry.Get(); }
#endif

		virtual ~FRealtimeMeshComponentSceneProxy() override;

		virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override;
		virtual void DestroyRenderThreadResources() override;

		virtual bool CanBeOccluded() const override;

		virtual int32 GetLOD(const FSceneView* View) const override;

		virtual uint32 GetMemoryFootprint(void) const override;


		virtual SIZE_T GetTypeHash() const override;

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;

		virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override;


		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap,
		                                    FMeshElementCollector& Collector) const override;

		virtual void GetDistanceFieldAtlasData(const FDistanceFieldVolumeData*& OutDistanceFieldData, float& SelfShadowBias) const override;
#if RMC_ENGINE_PROXY_OVERRIDES_DISTANCE_FIELD_INSTANCE_DATA
		virtual void GetDistanceFieldInstanceData(TArray<FRenderTransform>& InstanceLocalToPrimitiveTransforms) const override;
#endif
		virtual bool HasDistanceFieldRepresentation() const override;
		virtual bool HasDynamicIndirectShadowCasterRepresentation() const override;

		virtual const FCardRepresentationData* GetMeshCardRepresentation() const override;
		
#if RHI_RAYTRACING
		virtual bool IsRayTracingRelevant() const override { return true; }
		virtual bool HasRayTracingRepresentation() const override { return bSupportsRayTracing; }
		virtual bool IsRayTracingStaticRelevant() const override;
#if RMC_ENGINE_PROXY_ADDS_RAY_TRACING_COMPUTE_LOD
		virtual ERayTracingPrimitiveFlags GetRayTracingPrimitiveFlags() override;
#endif

		virtual TArray<FRayTracingGeometry*> GetStaticRayTracingGeometries() const override;
#if RMC_ENGINE_HAS_STATIC_RAY_TRACING_INSTANCES
		virtual void GetStaticRayTracingInstances(struct FStaticRayTracingInstances& OutRayTracingInstances) override;
#elif !RMC_ENGINE_STATIC_RAY_TRACING_FROM_STATIC_BATCHES
		virtual ERayTracingPrimitiveFlags GetCachedRayTracingInstance(FRayTracingInstance& OutRayTracingInstance) override;
#endif
		virtual FRealtimeMeshRayTracingGeometryGroup GetRayTracingGeometryGroupHandle() const override;

		virtual void GetDynamicRayTracingInstances(class FRayTracingInstanceCollector& Collector) override;
#endif // RHI_RAYTRACING

		/** The mesh version this scene proxy draws. Render thread. */
		const TSharedRef<const FRealtimeMeshProxy>& GetRealtimeMeshProxy() const { return RealtimeMeshProxy; }

		/**
		 * Render thread, between frames: a newer version of the mesh was published. Returns how this scene proxy
		 * comes to draw it. BetweenFrames: it draws it from the next frame. AtStaticMeshRegather: it draws it once the
		 * scene gathers its static mesh batches again, at the next transform update. Anything else: it keeps its
		 * version and has to be recreated.
		 */
		ERealtimeMeshVersionSwitch OfferVersion_RenderThread(const TSharedRef<const FRealtimeMeshProxy>& NewVersion);

		virtual void OnTransformChanged(FRHICommandListBase& RHICmdList) override;
		virtual void ApplyWorldOffset(FRHICommandListBase& RHICmdList, FVector InOffset) override;
		virtual void ApplyLateUpdateTransform(FRHICommandListBase& RHICmdList, const FMatrix& LateUpdateTransform) override;

		/**
		 * Render thread. Whether a version offered for the next static mesh regather has been waiting since before
		 * Frame - MaxFrames; if so the scene proxy stops waiting and asks the game thread to recreate it.
		 */
		bool RecreateIfStaticMeshRegatherOverdue_RenderThread(uint64 Frame, uint64 MaxFrames);

		/**
		 * Render thread. Whether this scene proxy is dynamic only until its mesh's ray tracing geometry settles, the version
		 * it draws could be ray traced statically, and the geometry has stayed the same for the settle frames
		 * (r.RealtimeMesh.RayTracing.StaticSettleFrames) when RMC's count of ended engine frames is Now; if so it asks the
		 * game thread, once, to recreate it.
		 */
		bool RecreateIfStaticRayTracingSettled_RenderThread(uint64 Now);

		/**
		 * Render thread. Whether either check above could still ask for something: a version waits for the static mesh
		 * regather, or the scene proxy waits for its mesh's ray tracing geometry to settle and hasn't asked yet.
		 */
		bool WaitsForEndOfFrameCheck_RenderThread() const;

		/**
		 * Lets the scene cache this scene proxy's ray tracing instances, when the version it draws can be ray traced
		 * statically (one Static, not CPU- or compute-writable buffer set per LOD) and r.RealtimeMesh.RayTracing.Static is
		 * on. The scene then never calls GetDynamicRayTracingInstances for it. Without this call a scene proxy is ray
		 * traced through GetDynamicRayTracingInstances every frame. Call it once, right after constructing the scene
		 * proxy and before it's handed to the scene (CreateSceneProxy), and only for a scene proxy whose ray tracing is
		 * what this class's GetDynamicRayTracingInstances would give: URealtimeMeshComponent does for its regular scene
		 * proxy, the instanced component doesn't.
		 */
		void EnableStaticRayTracing();

		/**
		 * Render thread: how this scene proxy is ray traced and, when not statically, why (not enabled, a console
		 * variable, what keeps the version it draws from being ray traced statically, or settling), for logs.
		 */
		FString DescribeRayTracingPath_RenderThread() const;

	protected:

		SIZE_T GetAllocatedSize(void) const;

		/**
		 * Lets a subclass draw a mesh batch as several instances. Called for every batch the static and dynamic
		 * paths build, once it is otherwise complete (screen sizes included). Return false to skip the batch.
		 */
		virtual bool SetupMeshBatchInstancing(FMeshBatch& MeshBatch) const { return true; }

		/** Per-call state a subclass builds for the dynamic path (released by the collector at the end of the frame). */
		struct FDynamicInstancing : public FOneFrameResource
		{
		};

		/**
		 * Called once at the start of GetDynamicMeshElements; a subclass that draws instances can work out per-view
		 * state there (allocated with Collector.AllocateOneFrameResource) and get it back in the two calls below.
		 */
		virtual const FDynamicInstancing* BeginDynamicInstancing(const TArray<const FSceneView*>& Views, uint32 VisibilityMap, FMeshElementCollector& Collector) const { return nullptr; }

		/** Whether the dynamic path draws a LOD in a view: the one LOD picked from the primitive's bounds, by default. */
		virtual bool ShouldDrawDynamicLOD(const FDynamicInstancing* Instancing, int32 ViewIndex, const FLODMask& LODMask, int32 LODIndex) const { return LODMask.ContainsLOD(LODIndex); }

		/** SetupMeshBatchInstancing for a dynamic-path batch in a view. */
		virtual bool SetupDynamicMeshBatchInstancing(const FDynamicInstancing* Instancing, int32 ViewIndex, FMeshBatch& MeshBatch) const { return SetupMeshBatchInstancing(MeshBatch); }

#if RHI_RAYTRACING
		/**
		 * Places a ray tracing instance of this mesh: once, at the primitive's transform (a view of it), by default.
		 * Return false to submit nothing. Set views or a transform count rather than filling InstanceTransforms, which
		 * would allocate every frame.
		 */
		virtual bool SetupRayTracingInstancePlacement(FRayTracingInstance& RayTracingInstance) const;
#endif

		/**
		 * Where the collision view draws this mesh: once, at the primitive's transform, by default. Render thread;
		 * the view must stay valid for the rest of the call that asked for it.
		 */
		virtual TConstArrayView<FMatrix> GetCollisionViewTransforms() const { return MakeArrayView(&GetLocalToWorld(), 1); }

		/** Whether any buffer set has a PositionPrev stream (the proxy then always draws velocity). */
		bool HasVelocityStreams() const { return bHasVelocityStreams; }

		UE_DEPRECATED(5.8, "Unused by RMC. Use GetRealtimeMeshProxy()->GetFirstLODIndex().")
		int8 GetCurrentFirstLOD() const;

		/** The LOD RMC picks for bounds (Origin, SphereRadius) in View, among the LODs that draw (FRealtimeMeshProxy::GetLODForScreenRadiusSquared). */
		int8 ComputeStaticMeshLOD(const FVector4& Origin, const float SphereRadius, const FSceneView& View, int32 MinLOD, float FactorScale) const;
		
		void DrawDebugVectorsDynamic(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const;
		
	private:
		// Debug vertex factories by buffer set, kept so they aren't recreated every frame. The weak pointer tells a
		// live buffer set from a new one at the same address. Guarded by DebugVertexFactoryLock, as
		// GetDynamicMeshElements can run on parallel tasks.
		mutable TMap<const FRealtimeMeshBufferSetProxy*, TPair<TWeakPtr<const FRealtimeMeshBufferSetProxy>, TSharedPtr<FRealtimeMeshDebugVertexFactory>>> DebugVertexFactoryCache;
		mutable FCriticalSection DebugVertexFactoryLock;
		// Factories replaced in the cache during a gather, which can run on a task thread; released on the render
		// thread at the next version switch.
		mutable TArray<TSharedPtr<FRealtimeMeshDebugVertexFactory>> RetiredDebugVertexFactories;
		
		TSharedPtr<FRealtimeMeshDebugVertexFactory> GetOrCreateDebugVertexFactory(const FRealtimeMeshBufferSetProxy* BufferSet, uint32 DebugMode, float LineLength, FRHICommandList& RHICmdList) const;

		// Replaces the drawn version and retires the previous one.
		void SwitchVersion(const TSharedRef<const FRealtimeMeshProxy>& NewVersion);

		/**
		 * One section's mesh batch, as every draw path builds it, all but instancing. MaterialOverride replaces the
		 * section's material when set. False when there's nothing to draw.
		 */
		bool BuildMeshBatch(FMeshBatch& MeshBatch, const FRealtimeMeshBufferSetProxy& BufferSet, const FRealtimeMeshSectionProxy& Section, FMaterialRenderProxy* MaterialOverride,
			const TRange<float>& LODScreenSizes, bool bAllowDitheredLODTransition, bool bCastShadowInView) const;

		int8 ComputeTemporalStaticMeshLOD(const FVector4& Origin, const float SphereRadius, const FSceneView& View, int32 MinLOD, float FactorScale, int32 SampleIndex) const;
		FLODMask GetLODMask(const FSceneView* View) const;
	};
}
