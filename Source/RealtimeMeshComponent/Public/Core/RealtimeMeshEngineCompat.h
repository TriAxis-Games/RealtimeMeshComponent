// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "Core/RealtimeMeshCoreFwd.h"

// Engine changes inside the supported range (5.5-5.9), named by what changed rather than by version. Each is 1 when
// the engine being compiled against has the capability. Test these instead of RMC_ENGINE_ABOVE/BELOW_x where the
// guard is about one of these changes.

// RHI

// Buffers are created from an FRHIBufferCreateDesc (RHICmdList.CreateBuffer(Desc)) instead of FRHIResourceCreateInfo.
#define RMC_ENGINE_HAS_BUFFER_CREATE_DESC RMC_ENGINE_ABOVE_5_6

// Rendering

// Vertex factories can output motion vectors for deforming meshes through the GPU-skin passthrough path
// (FGPUSkinPassThroughFactoryLooseParameters, SUPPORT_GPUSKIN_PASSTHROUGH).
#define RMC_ENGINE_HAS_DEFORMATION_MOTION_VECTORS RMC_ENGINE_ABOVE_5_6

// The local vertex factory reads bIsGPUSkinPassThrough from its uniform buffer instead of a loose shader parameter.
#define RMC_ENGINE_GPU_SKIN_PASSTHROUGH_IN_UNIFORM_BUFFER RMC_ENGINE_ABOVE_5_8

// UMaterialInterface::GetRelevance_Concurrent takes a shader platform instead of a feature level.
#define RMC_ENGINE_MATERIAL_RELEVANCE_BY_SHADER_PLATFORM RMC_ENGINE_ABOVE_5_7

// FFrozenSceneViewMatricesGuard exists and isn't deprecated.
#define RMC_ENGINE_HAS_FROZEN_VIEW_MATRICES_GUARD RMC_ENGINE_BELOW_5_7

// FMeshBatchElement has bIsSplineProxy.
#define RMC_ENGINE_MESH_BATCH_HAS_SPLINE_PROXY RMC_ENGINE_BELOW_5_8

// UseGPUScene takes only a shader platform (the overload that also takes a feature level is deprecated).
#define RMC_ENGINE_USE_GPU_SCENE_BY_SHADER_PLATFORM RMC_ENGINE_ABOVE_5_8

// GPU Scene is always on, on every shader platform and feature level, mobile included (UseGPUScene is deprecated and
// returns true). Vertex factory types declare GPU Scene support with EVertexFactoryFlags::SupportsGPUScene and query it
// with SupportsGPUScene(FeatureLevel) (SupportsPrimitiveIdStream is gone), and AddPrimitiveIdStreamElement takes one
// attribute index for every feature level.
#define RMC_ENGINE_GPU_SCENE_ALWAYS_ON RMC_ENGINE_ABOVE_5_9

// FViewMatrices has GetViewToClip() (GetProjectionMatrix() is deprecated).
#define RMC_ENGINE_VIEW_MATRICES_HAS_VIEW_TO_CLIP RMC_ENGINE_ABOVE_5_8

// Scene proxies

// FPrimitiveSceneProxy::GetDistanceFieldInstanceData can be overridden (it is final from 5.6).
#define RMC_ENGINE_PROXY_OVERRIDES_DISTANCE_FIELD_INSTANCE_DATA RMC_ENGINE_BELOW_5_6

// The scene takes instance updates from any primitive component (UpdatePrimitiveInstances(UPrimitiveComponent*),
// UpdateInstances_RenderThread without the static mesh bounds). Without it, they go through an instanced static mesh
// scene desc (FInstancedStaticMeshSceneDesc), which needs a static mesh for those bounds.
#define RMC_ENGINE_HAS_PRIMITIVE_INSTANCE_UPDATES RMC_ENGINE_ABOVE_5_6

// FPrimitiveSceneProxy::UpdateInstances_RenderThread can be overridden (it is final from 5.9). The base recomputes
// bAlwaysHasVelocity from the instance data flags alone, and from 5.9 no scene proxy hook runs after it.
#define RMC_ENGINE_PROXY_OVERRIDES_INSTANCE_UPDATES RMC_ENGINE_BELOW_5_9

// The scene can drop a transform update that changes neither the transform nor the bounds
// (r.SkipRedundantTransformUpdate, on by default before 5.8) unless the scene proxy clears
// bCanSkipRedundantTransformUpdates (deprecated in 5.8).
#define RMC_ENGINE_HAS_REDUNDANT_TRANSFORM_SKIP RMC_ENGINE_BELOW_5_9

// r.SkipRedundantTransformUpdate is on by default and not deprecated (touching it from code ensures from 5.8).
#define RMC_ENGINE_SKIPS_REDUNDANT_TRANSFORMS_BY_DEFAULT RMC_ENGINE_BELOW_5_8

// FPrimitiveSceneProxy::GetInstancingFadeOutParams exists.
#define RMC_ENGINE_HAS_INSTANCING_FADE_OUT_PARAMS RMC_ENGINE_ABOVE_5_8

// FPrimitiveSceneInfoData's last render times are read with GetLastRenderTime() (the fields are deprecated atomics).
#define RMC_ENGINE_PRIMITIVE_SCENE_DATA_HAS_RENDER_TIME_ACCESSORS RMC_ENGINE_ABOVE_5_8

// Ray tracing

// FRayTracingInstanceCollector is per view (GetViews, GetVisibilityMap, AddRayTracingInstance(ViewIndex, ...))
// instead of having one reference view.
#define RMC_ENGINE_RAY_TRACING_COLLECTOR_PER_VIEW RMC_ENGINE_ABOVE_5_7

// Ray tracing geometry residency is reference based: proxies reference evicted geometry through the collector and
// skip its instances until it is resident again.
#define RMC_ENGINE_PROXY_REFERENCES_RAY_TRACING_GEOMETRY RMC_ENGINE_ABOVE_5_8

// The renderer drops a dynamic ray tracing instance whose geometry has a pending build request (with an ensure)
// instead of forcing the build.
#define RMC_ENGINE_SKIPS_RAY_TRACING_INSTANCES_WITH_PENDING_BUILDS RMC_ENGINE_ABOVE_5_8

// The scene rebuilds a dynamic ray tracing primitive's instance flags from None each frame. Before, it only adds
// flags (FPrimitiveSceneInfo::UpdateCachedRayTracingInstanceMaskAndFlags, 5.5-5.6), so ForceOpaque from a frame
// where every segment cast shadows stays until the primitive's cached ray tracing state is rebuilt.
#define RMC_ENGINE_RESETS_DYNAMIC_RAY_TRACING_INSTANCE_FLAGS RMC_ENGINE_ABOVE_5_7

// The RHIs take the index size of a ray tracing geometry from FRayTracingGeometryInitializer::IndexBufferStride, and
// ensure when it is 0 with an index buffer. 5.8 has the field but reads the index buffer's stride.
#define RMC_ENGINE_RAY_TRACING_INITIALIZER_NEEDS_INDEX_STRIDE RMC_ENGINE_ABOVE_5_9

// FRayTracingGeometry's initializer is read through GetInitializer() (the Initializer member is deprecated).
#define RMC_ENGINE_RAY_TRACING_GEOMETRY_HAS_INITIALIZER_GETTER RMC_ENGINE_ABOVE_5_8

// A static ray tracing relevant scene proxy gives the scene its instances, materials included, through
// GetStaticRayTracingInstances, read again whenever the scene caches its ray tracing state. Before, the scene reads
// GetStaticRayTracingGeometries once, when it adds the primitive (FPrimitiveSceneInfo::StaticRayTracingGeometries).
#define RMC_ENGINE_HAS_STATIC_RAY_TRACING_INSTANCES RMC_ENGINE_ABOVE_5_8

// Before GetStaticRayTracingInstances, where the scene takes a static primitive's ray tracing materials from: the static
// mesh batches, one mesh command per batch bound to its SegmentIndex (CacheRayTracingPrimitive, which takes the
// materials GetCachedRayTracingInstance returns as a single LOD's). From 5.7 the materials of every LOD come from
// GetCachedRayTracingInstance, and the static batches are a fallback that ensures.
#define RMC_ENGINE_STATIC_RAY_TRACING_FROM_STATIC_BATCHES RMC_ENGINE_BELOW_5_7

// The scene picks a static ray tracing primitive's LOD per view only when GetRayTracingPrimitiveFlags returns
// ComputeLOD, which the static and skeletal mesh scene proxies add themselves; without it, it traces the first LOD from
// LOD 0 with a built geometry. Before, FPrimitiveSceneProxy::GetRayTracingPrimitiveFlags adds it for every static
// relevant scene proxy.
#define RMC_ENGINE_PROXY_ADDS_RAY_TRACING_COMPUTE_LOD RMC_ENGINE_ABOVE_5_9

// Ray tracing geometry groups are RayTracing::FGeometryGroupHandle (RayTracing::GeometryGroupHandle before).
#define RMC_ENGINE_HAS_RAY_TRACING_FGEOMETRYGROUPHANDLE RMC_ENGINE_ABOVE_5_6

// The geometry group handle is a struct (IsNull(), null when default constructed) instead of an int32 that is
// INDEX_NONE when null.
#define RMC_ENGINE_RAY_TRACING_GROUP_HANDLE_IS_STRUCT RMC_ENGINE_ABOVE_5_8

// Nanite resources (Nanite::FResources fields)

// ImposterIndex exists.
#define RMC_ENGINE_NANITE_HAS_IMPOSTER_INDEX RMC_ENGINE_BELOW_5_8

// Assembly fields AssemblyTransformOffset and NumHierarchyDwords exist.
#define RMC_ENGINE_NANITE_HAS_ASSEMBLIES RMC_ENGINE_ABOVE_5_6

// The runtime NumAssemblyTransforms count exists.
#define RMC_ENGINE_NANITE_HAS_ASSEMBLY_TRANSFORM_COUNT RMC_ENGINE_ABOVE_5_8

// Physics

// Shape collision filters are made with FPhysicsFilterBuilder and set with SetCombinedShapeFilterData, which keep the
// responses to collision channels 32 to 63 (CreateShapeFilterData, SetQueryData and SetSimData are deprecated and drop them).
#define RMC_ENGINE_HAS_PHYSICS_FILTER_BUILDER RMC_ENGINE_ABOVE_5_8

// Geometry (FDynamicMesh3)

// The topology change stamp can be switched off (SetTopologyChangeStampEnabled); reading it while off ensures.
#define RMC_ENGINE_DYNAMIC_MESH_TOPOLOGY_STAMP_OPTIONAL RMC_ENGINE_ABOVE_5_7
