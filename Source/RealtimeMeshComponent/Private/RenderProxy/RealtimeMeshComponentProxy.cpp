// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "RenderProxy/RealtimeMeshComponentProxy.h"
#include "Core/RealtimeMeshEngineCompat.h"
#include "RenderProxy/RealtimeMeshGPUScene.h"
#include "RealtimeMeshGuard.h"

#include "MaterialDomain.h"
#include "RenderProxy/RealtimeMeshProxy.h"
#include "RealtimeMeshComponent.h"
#include "Materials/Material.h"
#include "PhysicsEngine/BodySetup.h"
#include "PrimitiveSceneProxy.h"
#include "UnrealEngine.h"
#include "SceneManagement.h"
#include "RayTracingInstance.h"
#include "RealtimeMeshComponentModule.h"
#include "RealtimeMeshSceneViewExtension.h"
#include "RenderProxy/RealtimeMeshLODProxy.h"
#include "RenderProxy/RealtimeMeshBufferSetProxy.h"
#include "RenderProxy/RealtimeMeshDebugVertexFactory.h"
#include "Data/RealtimeMeshShared.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "RealtimeMeshUpdateDiagnostics.h"
#include "RenderProxy/RealtimeMeshVersionAdoption.h"
#include "RenderProxy/RealtimeMeshStaticRayTracing.h"
#include "PrimitiveSceneInfo.h"
#include "Async/Async.h"
#include "RenderDeferredCleanup.h"
#include "Rendering/NaniteInterface.h"

DECLARE_CYCLE_STAT(TEXT("RealtimeMeshComponentSceneProxy - Get Dynamic Mesh Elements"), STAT_RealtimeMeshComponentSceneProxy_GetDynamicMeshElements, STATGROUP_RealtimeMesh);
DECLARE_CYCLE_STAT(TEXT("RealtimeMeshComponentSceneProxy - Draw Static Mesh Elements"), STAT_RealtimeMeshComponentSceneProxy_DrawStaticMeshElements, STATGROUP_RealtimeMesh);
DECLARE_CYCLE_STAT(TEXT("RealtimeMeshComponentSceneProxy - Get Dynamic Ray Tracing Instances"), STAT_RealtimeMeshComponentSceneProxy_GetDynamicRayTracingInstances,
                   STATGROUP_RealtimeMesh);

// Scene proxies cached statically by the scene take the change when they're recreated.
static TAutoConsoleVariable<int32> CVarRayTracingRealtimeMesh(
	TEXT("r.RayTracing.Geometry.RealtimeMeshes"),
	1,
	TEXT("Include realtime meshes in ray tracing effects (default = 1 (realtime meshes enabled in ray tracing))"),
	FConsoleVariableDelegate::CreateStatic(&RealtimeMesh::RecreateSceneProxiesForRayTracingPath));

TAutoConsoleVariable<int32> CVarRealtimeMeshShowNormals(
	TEXT("r.RealtimeMesh.ShowNormals"),
	0,
	TEXT("Show normals for realtime meshes (0 = off, 1 = on)"));

TAutoConsoleVariable<int32> CVarRealtimeMeshShowTangents(
	TEXT("r.RealtimeMesh.ShowTangents"),
	0,
	TEXT("Show tangents for realtime meshes (0 = off, 1 = on)"));

TAutoConsoleVariable<int32> CVarRealtimeMeshShowBinormals(
	TEXT("r.RealtimeMesh.ShowBinormals"),
	0,
	TEXT("Show binormals for realtime meshes (0 = off, 1 = on)"));

static TAutoConsoleVariable<int32> CVarRealtimeMeshShowVertexColors(
	TEXT("r.RealtimeMesh.ShowVertexColors"),
	0,
	TEXT("Show vertex colors for realtime meshes (0 = off, 1 = on)"));

TAutoConsoleVariable<float> CVarRealtimeMeshDebugLineLength(
	TEXT("r.RealtimeMesh.DebugLineLength"),
	5.0f,
	TEXT("Length of debug lines for normals/tangents/binormals"));

namespace RealtimeMesh
{	
	FRealtimeMeshComponentSceneProxy::FRealtimeMeshComponentSceneProxy(URealtimeMeshComponent* Component, const TSharedRef<const FRealtimeMeshProxy>& InRealtimeMeshProxy)
		: FPrimitiveSceneProxy(Component)
		  , RealtimeMeshProxy(InRealtimeMeshProxy)
		  , OwningComponent(Component)
		  , bAnyMaterialUsesDithering(false)
		  , bMaterialRelevanceCoversDefaultMaterial(true)
		  , bHasVelocityStreams(false)
		  , bReceivesPublishedVersions(false)
		  , bInTransformWithoutStaticMeshUpdate(false)
		  , bStaticRayTracing(false)
		  , bStaticRayTracingEnabled(false)
		  , bStaticRayTracingWhenSettled(false)
		  , bStaticRayTracingRequested(false)
	{
		check(Component->GetRealtimeMesh() != nullptr);
		Diagnostics::CountUpdatePathEvent(Diagnostics::EUpdatePathEvent::SceneProxyCreated);

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		CollisionGeometry = MakeCollisionViewGeometry(Component->GetBodySetup());
#endif

		auto GetRelevance = [this](const UMaterialInterface* Mat)
		{
#if RMC_ENGINE_MATERIAL_RELEVANCE_BY_SHADER_PLATFORM
			return Mat->GetRelevance_Concurrent(GetScene().GetShaderPlatform());
#else
			return Mat->GetRelevance_Concurrent(GetScene().GetFeatureLevel());
#endif
		};

		// The component's GetNumMaterials and GetMaterial, which subclasses may override, called under one hold of the
		// mesh's read lock: their own reads of the mesh nest in it instead of each taking the lock.
		TArray<UMaterialInterface*, TInlineAllocator<16>> SlotMaterials;
		{
			const FRealtimeMeshScopeGuardRead MeshReadGuard(Component->GetRealtimeMesh()->GetMesh()->GetContext());
			NumMaterialSlots = Component->GetNumMaterials();
			SlotMaterials.Reserve(NumMaterialSlots);
			for (int32 MaterialIndex = 0; MaterialIndex < NumMaterialSlots; MaterialIndex++)
			{
				SlotMaterials.Add(Component->GetMaterial(MaterialIndex));
			}
		}
		for (int32 MaterialIndex = 0; MaterialIndex < NumMaterialSlots; MaterialIndex++)
		{
			UMaterialInterface* Mat = SlotMaterials[MaterialIndex];
			if (Mat == nullptr)
			{
				Mat = UMaterial::GetDefaultMaterial(MD_Surface);
			}
			MaterialMap.SetMaterial(MaterialIndex, Mat->GetRenderProxy());
			MaterialMap.SetMaterialSupportsDither(MaterialIndex, Mat->IsDitheredLODTransition());
			MaterialRelevance |= GetRelevance(Mat);
			bAnyMaterialUsesDithering |= Mat->IsDitheredLODTransition();
		}

		// Sections whose slot has no material draw with the default material, so its relevance belongs here too:
		// without bOpaque the scene gathers the primitive for no shadow depths, velocity, distance field or Lumen.
		const FMaterialRelevance DefaultMaterialRelevance = GetRelevance(UMaterial::GetDefaultMaterial(MD_Surface));
		if (VersionUsesMaterialSlotsFrom(*RealtimeMeshProxy, NumMaterialSlots))
		{
			MaterialRelevance |= DefaultMaterialRelevance;
		}
		FMaterialRelevance WithDefaultMaterial = MaterialRelevance;
		WithDefaultMaterial |= DefaultMaterialRelevance;
		bMaterialRelevanceCoversDefaultMaterial = WithDefaultMaterial.Raw == MaterialRelevance.Raw;

		const auto FeatureLevel = GetScene().GetFeatureLevel();

		// The local vertex factory reads primitive data from GPUScene, so skip primitive uniform buffer updates.
		bVFRequiresPrimitiveUniformBuffer = !UseGPUSceneForFeatureLevel(FeatureLevel);
		bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer = true;
		bVerifyUsedMaterials = false;
		
		// A PositionPrev stream means the surface deforms under a static transform; force velocity output
		// or TAA/TSR ghosts it. Without deformation motion vectors the stream gives no motion to write.
		bHasVelocityStreams = VersionHasVelocityStreams(*RealtimeMeshProxy);
		if (bHasVelocityStreams)
		{
			bAlwaysHasVelocity = true;
		}

		bSupportsDistanceFieldRepresentation = MaterialRelevance.bOpaque && !MaterialRelevance.bUsesSingleLayerWaterMaterial && RealtimeMeshProxy->HasDistanceFieldData();
		
		bCastsDynamicIndirectShadow = Component->bCastDynamicShadow && Component->CastShadow && Component->Mobility != EComponentMobility::Static;
		// UStaticMeshComponent's default DistanceFieldIndirectShadowMinVisibility.
		DynamicIndirectShadowMinVisibility = 0.1f;


		bSupportsRayTracing = RHI_RAYTRACING;

		if (MaterialRelevance.bOpaque && !MaterialRelevance.bUsesSingleLayerWaterMaterial)
		{
			UpdateVisibleInLumenScene();
		}

#if RMC_ENGINE_HAS_REDUNDANT_TRANSFORM_SKIP
		// After a publish the component sends a transform update, usually with the same transform and bounds. It has
		// to reach the scene: it refreshes what the renderer keeps per primitive (GPU Scene, shadow caches) and is
		// when a version waiting for a static mesh regather is switched to.
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		bCanSkipRedundantTransformUpdates = false;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
	}

	FRealtimeMeshComponentSceneProxy::~FRealtimeMeshComponentSceneProxy()
	{
		// The scene calls DestroyRenderThreadResources before deleting a scene proxy it added; this covers one
		// destroyed without being removed.
		if (bReceivesPublishedVersions)
		{
			SceneProxyRegistry::Unregister(*this);
		}
	}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	TSharedPtr<const FKAggregateGeom> FRealtimeMeshComponentSceneProxy::MakeCollisionViewGeometry(const UBodySetup* BodySetup)
	{
		// Complex-as-simple bodies draw no simple shapes.
		if (!BodySetup || BodySetup->GetCollisionTraceFlag() == CTF_UseComplexAsSimple || BodySetup->AggGeom.GetElementCount() == 0)
		{
			return nullptr;
		}
		return MakeShared<const FKAggregateGeom>(BodySetup->AggGeom);
	}
#endif

	void FRealtimeMeshComponentSceneProxy::CreateRenderThreadResources(FRHICommandListBase& RHICmdList)
	{
		FPrimitiveSceneProxy::CreateRenderThreadResources(RHICmdList);

		bReceivesPublishedVersions = true;
		SceneProxyRegistry::Register(*this);
	}

	void FRealtimeMeshComponentSceneProxy::DestroyRenderThreadResources()
	{
		if (bReceivesPublishedVersions)
		{
			SceneProxyRegistry::Unregister(*this);
			bReceivesPublishedVersions = false;
		}

		FPrimitiveSceneProxy::DestroyRenderThreadResources();
	}

	ERealtimeMeshVersionSwitch FRealtimeMeshComponentSceneProxy::OfferVersion_RenderThread(const TSharedRef<const FRealtimeMeshProxy>& NewVersion)
	{
		check(IsInRenderingThread());

		FRealtimeMeshSceneProxyFacts Facts;
		Facts.bHasVelocityStreams = bHasVelocityStreams;
#if RHI_RAYTRACING
		Facts.bStaticRayTracingRelevant = IsRayTracingStaticRelevant();
		Facts.StaticRayTracingGeometries = StaticRayTracingGeometries;
#endif
		Facts.bStaticElementsGathered = bStaticElementsGathered.load(std::memory_order_relaxed);
		Facts.NumMaterialSlots = NumMaterialSlots;
		Facts.bMaterialRelevanceCoversDefaultMaterial = bMaterialRelevanceCoversDefaultMaterial;
		const ERealtimeMeshVersionSwitch Switch = GetVersionSwitch(*RealtimeMeshProxy, *NewVersion, &Facts);

		if (Switch == ERealtimeMeshVersionSwitch::BetweenFrames)
		{
			// A version waiting for a static mesh regather is superseded by one that leaves the static path as it is.
			if (VersionAtStaticMeshRegather.IsValid())
			{
				RetireVersion(MoveTemp(VersionAtStaticMeshRegather));
				bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer = true;
			}
			if (RealtimeMeshProxy != NewVersion)
			{
				SwitchVersion(NewVersion);
			}
		}
		else if (Switch == ERealtimeMeshVersionSwitch::AtStaticMeshRegather)
		{
			RetireVersion(MoveTemp(VersionAtStaticMeshRegather));
			VersionAtStaticMeshRegather = NewVersion;
			VersionAtStaticMeshRegatherFrame = GFrameCounterRenderThread;
			SceneProxyRegistry::AddToEndOfFrameCheck(*this);
			// Read by the scene when it applies a transform update: false makes it remove the static mesh batches
			// before calling OnTransformChanged and gather them again after. The game thread is told of the version
			// (SceneProxyRegistry), and the component sends that update; without it the end-of-frame check recreates
			// the scene proxy.
			bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer = false;
		}
		return Switch;
	}

	bool FRealtimeMeshComponentSceneProxy::RecreateIfStaticMeshRegatherOverdue_RenderThread(uint64 Frame, uint64 MaxFrames)
	{
		check(IsInRenderingThread());
		if (!VersionAtStaticMeshRegather.IsValid() || Frame < VersionAtStaticMeshRegatherFrame + MaxFrames)
		{
			return false;
		}

		// Asked again after another MaxFrames if this scene proxy is still around then.
		VersionAtStaticMeshRegatherFrame = Frame;
		AsyncTask(ENamedThreads::GameThread, [Component = OwningComponent]()
		{
			if (URealtimeMeshComponent* Resolved = Component.Get())
			{
				Resolved->MarkRenderStateDirty();
			}
		});
		return true;
	}

	bool FRealtimeMeshComponentSceneProxy::RecreateIfStaticRayTracingSettled_RenderThread(uint64 Now)
	{
		check(IsInRenderingThread());
		if (!bStaticRayTracingWhenSettled || bStaticRayTracingRequested
			|| RealtimeMeshProxy->GetContext()->GetRayTracingState().GetFramesSinceGeometryChange(Now) < GetStaticRayTracingSettleFrames())
		{
			return false;
		}

		bStaticRayTracingRequested = true;
		AsyncTask(ENamedThreads::GameThread, [Component = OwningComponent]()
		{
			if (URealtimeMeshComponent* Resolved = Component.Get())
			{
				Resolved->MarkRenderStateDirty();
			}
		});
		return true;
	}

	bool FRealtimeMeshComponentSceneProxy::WaitsForEndOfFrameCheck_RenderThread() const
	{
		return VersionAtStaticMeshRegather.IsValid() || (bStaticRayTracingWhenSettled && !bStaticRayTracingRequested);
	}

	FString FRealtimeMeshComponentSceneProxy::DescribeRayTracingPath_RenderThread() const
	{
		check(IsInRenderingThread());
#if RHI_RAYTRACING
		FRealtimeMeshRayTracingPathInputs Inputs;
		Inputs.bStaticEnabled = IsStaticRayTracingEnabled();
		Inputs.bRayTracingEnabled = IsRayTracingEnabled() && ShouldRayTraceRealtimeMeshes();
		Inputs.Plan = PlanStaticRayTracing(*RealtimeMeshProxy).Result;
		Inputs.FramesSinceGeometryChange = RealtimeMeshProxy->GetContext()->GetRayTracingState().GetFramesSinceGeometryChange(GetStaticRayTracingSettleClock());
		Inputs.SettleFrames = GetStaticRayTracingSettleFrames();
		FRealtimeMeshRayTracingPathState State;
		State.bStatic = bStaticRayTracing;
		State.bEnabledByCreator = bStaticRayTracingEnabled;
		State.bWaitsToBecomeStatic = bStaticRayTracingWhenSettled;
		State.bRecreateRequested = bStaticRayTracingRequested;
		return DescribeRayTracingPath(State, Inputs);
#else
		return TEXT("not ray traced: built without ray tracing");
#endif
	}

	void FRealtimeMeshComponentSceneProxy::EnableStaticRayTracing()
	{
		check(!GetPrimitiveSceneInfo());
		bStaticRayTracingEnabled = true;
#if RHI_RAYTRACING
		// Static ray tracing relevance is read once by the scene, as are the geometries before 5.8: decided here for the
		// life of this scene proxy. A version whose geometries differ recreates it (GetVersionSwitch).
		const FRealtimeMeshStaticRayTracingPlan StaticPlan = PlanStaticRayTracing(*RealtimeMeshProxy);
		FRealtimeMeshRayTracingPathInputs PathInputs;
		PathInputs.bStaticEnabled = IsStaticRayTracingEnabled();
		PathInputs.bRayTracingEnabled = IsRayTracingEnabled() && CVarRayTracingRealtimeMesh.GetValueOnAnyThread() != 0;
		PathInputs.Plan = StaticPlan.Result;
		PathInputs.FramesSinceGeometryChange = RealtimeMeshProxy->GetContext()->GetRayTracingState().GetFramesSinceGeometryChange(GetStaticRayTracingSettleClock());
		PathInputs.SettleFrames = GetStaticRayTracingSettleFrames();
		const ERealtimeMeshRayTracingPath RayTracingPath = ChooseRayTracingPath(PathInputs);
		if (RayTracingPath == ERealtimeMeshRayTracingPath::Static)
		{
			bStaticRayTracing = true;
			StaticRayTracingGeometries = StaticPlan.Geometries;
			StaticRayTracingGroup = StaticPlan.Group;
		}
		bStaticRayTracingWhenSettled = RayTracingPath == ERealtimeMeshRayTracingPath::DynamicUntilSettled;
#endif
	}

	void FRealtimeMeshComponentSceneProxy::OnTransformChanged(FRHICommandListBase& RHICmdList)
	{
		FPrimitiveSceneProxy::OnTransformChanged(RHICmdList);
		// The ray tracing instances don't depend on the transform (see BuildRayTracingInstances), so they're kept.

		// Besides ApplyWorldOffset and ApplyLateUpdateTransform, only the scene calls this for a scene proxy it has
		// added, from a transform update. While bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer is false it applies
		// that update by removing the static mesh batches before this call and gathering new ones after it
		// (FScene::UpdateAllPrimitiveSceneInfos, 5.5-5.8). The empty list confirms the old batches are gone.
		const FPrimitiveSceneInfo* SceneInfo = GetPrimitiveSceneInfo();
		if (VersionAtStaticMeshRegather.IsValid() && !bInTransformWithoutStaticMeshUpdate && SceneInfo && SceneInfo->StaticMeshes.IsEmpty())
		{
			SwitchVersion(VersionAtStaticMeshRegather.ToSharedRef());
			VersionAtStaticMeshRegather.Reset();
			bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer = true;
		}
	}

	void FRealtimeMeshComponentSceneProxy::ApplyWorldOffset(FRHICommandListBase& RHICmdList, FVector InOffset)
	{
		bInTransformWithoutStaticMeshUpdate = true;
		FPrimitiveSceneProxy::ApplyWorldOffset(RHICmdList, InOffset);
		bInTransformWithoutStaticMeshUpdate = false;
	}

	void FRealtimeMeshComponentSceneProxy::ApplyLateUpdateTransform(FRHICommandListBase& RHICmdList, const FMatrix& LateUpdateTransform)
	{
		bInTransformWithoutStaticMeshUpdate = true;
		FPrimitiveSceneProxy::ApplyLateUpdateTransform(RHICmdList, LateUpdateTransform);
		bInTransformWithoutStaticMeshUpdate = false;
	}

	void FRealtimeMeshComponentSceneProxy::SwitchVersion(const TSharedRef<const FRealtimeMeshProxy>& NewVersion)
	{
		TSharedPtr<const FRealtimeMeshProxy> PreviousVersion = RealtimeMeshProxy;
		RealtimeMeshProxy = NewVersion;
		// Keyed by buffer set; the previous version's buffer sets may go away and their addresses be reused.
		{
			FScopeLock Lock(&DebugVertexFactoryLock);
			DebugVertexFactoryCache.Empty();
			RetiredDebugVertexFactories.Empty();
		}
#if RHI_RAYTRACING
		// A static scene proxy only switches to versions with the geometries the scene cached; a static draw path change
		// re-caches its ray tracing state at the static mesh regather.
		if (!bStaticRayTracing)
		{
			RayTracingInstances.Invalidate();
			OnRealtimeMeshRayTracingInstancesChanged(*this);
			// Planned only for a scene proxy that could become static: the plan walks every render entry of the version.
			bStaticRayTracingWhenSettled = bStaticRayTracingEnabled && IsStaticRayTracingEnabled() && IsRayTracingEnabled() && ShouldRayTraceRealtimeMeshes()
				&& PlanStaticRayTracing(*NewVersion).IsStatic();
			if (bStaticRayTracingWhenSettled && bReceivesPublishedVersions)
			{
				SceneProxyRegistry::AddToEndOfFrameCheck(*this);
			}
		}
#endif
		// Frames already submitted may still be using it.
		RetireVersion(MoveTemp(PreviousVersion));
		// The path tracer accumulates over frames and resets on primitive adds and moves, neither of which a switch is.
		GetScene().InvalidatePathTracedOutput();
	}

	bool FRealtimeMeshComponentSceneProxy::CanBeOccluded() const
	{
		return !MaterialRelevance.bDisableDepthTest;
	}

	SIZE_T FRealtimeMeshComponentSceneProxy::GetTypeHash() const
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	FPrimitiveViewRelevance FRealtimeMeshComponentSceneProxy::GetViewRelevance(const FSceneView* View) const
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bShadowRelevance = IsShadowCast(View);

		// Debug visualization draws on the dynamic path.
		const bool bShowNormals = CVarRealtimeMeshShowNormals.GetValueOnRenderThread() != 0;
		const bool bShowTangents = CVarRealtimeMeshShowTangents.GetValueOnRenderThread() != 0;
		const bool bShowBinormals = CVarRealtimeMeshShowBinormals.GetValueOnRenderThread() != 0;
		const bool bShowVertexColors = CVarRealtimeMeshShowVertexColors.GetValueOnRenderThread() != 0;
		const bool bDebugVisualizationActive = bShowNormals || bShowTangents || bShowBinormals || bShowVertexColors;
		
		// The vertex color view replaces the sections' materials, which only the dynamic path can do.
		const bool bForceDynamicPath = IsRichView(*View->Family) || IsSelected() || View->Family->EngineShowFlags.Wireframe || bShowVertexColors;

		Result.bStaticRelevance = !bForceDynamicPath && RealtimeMeshProxy->GetDrawMask().IsSet(ERealtimeMeshDrawMask::DrawStatic);
		Result.bDynamicRelevance = bForceDynamicPath || RealtimeMeshProxy->GetDrawMask().IsSet(ERealtimeMeshDrawMask::DrawDynamic) || bDebugVisualizationActive;

		Result.bRenderInMainPass = ShouldRenderInMainPass();
		Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
		Result.bRenderCustomDepth = ShouldRenderCustomDepth();
		MaterialRelevance.SetPrimitiveViewRelevance(Result);
		Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
		// Not IsMovable(): a PositionPrev stream sets bAlwaysHasVelocity for meshes that deform under a fixed transform.
		Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
		return Result;
	}

	inline void SetupMeshBatchForRuntimeVirtualTexture(FMeshBatch& MeshBatch)
	{
		MeshBatch.CastShadow = 0;
		MeshBatch.bUseAsOccluder = 0;
		MeshBatch.bUseForDepthPass = 0;
		MeshBatch.bUseForMaterial = 0;
		MeshBatch.bDitheredLODTransition = 0;
		MeshBatch.bRenderToVirtualTexture = 1;
	}

	namespace
	{
		// What a mesh batch takes from its scene proxy and draw path besides the buffer set and section.
		struct FRealtimeMeshBatchSettings
		{
			const FRealtimeMeshMaterialProxyMap& Materials;
			// Replaces the section's material when set.
			FMaterialRenderProxy* MaterialOverride = nullptr;
			FRHIUniformBuffer* PrimitiveUniformBuffer = nullptr;
			TRange<float> LODScreenSizes = TRange<float>(0.0f, TNumericLimits<float>::Max());
			// Raster batches: the transform mirrors. Ray tracing batches: the component reverses culling.
			bool bReverseCulling = false;
			// For ray tracing: the batch keeps the index buffer the BLAS is built from (normal winding) and carries
			// bReverseCulling as it is, which the renderer turns into the instance's TriangleCullReverse flag.
			bool bRayTracing = false;
			bool bAllowDitheredLODTransition = false;
			bool bCastDynamicShadow = true;
			bool bCastShadowInView = true;
		};

		// One section's mesh batch, as every draw path and the ray tracing instances build it, all but instancing.
		bool BuildRealtimeMeshBatch(FMeshBatch& MeshBatch, const FRealtimeMeshBufferSetProxy& BufferSet, const FRealtimeMeshSectionProxy& Section, const FRealtimeMeshBatchSettings& Settings)
		{
			FMaterialRenderProxy* MaterialProxy = Settings.MaterialOverride ? Settings.MaterialOverride : Settings.Materials.GetMaterial(Section.GetMaterialSlot());
			MeshBatch.MaterialRenderProxy = MaterialProxy ? MaterialProxy : UMaterial::GetDefaultMaterial(MD_Surface)->GetRenderProxy();

			// Unused by InitializeMeshBatch, and empty, so it allocates nothing.
			FRealtimeMeshResourceReferenceList NoResources;
			if (!BufferSet.InitializeMeshBatch(MeshBatch, NoResources, Settings.bRayTracing ? false : Settings.bReverseCulling) || !Section.InitializeMeshBatch(MeshBatch, Settings.PrimitiveUniformBuffer))
			{
				return false;
			}
			if (Settings.bRayTracing)
			{
				MeshBatch.ReverseCulling = Settings.bReverseCulling;
			}
			check(MeshBatch.VertexFactory && MeshBatch.VertexFactory->IsInitialized());
			check(MeshBatch.Elements[0].IndexBuffer && MeshBatch.Elements[0].IndexBuffer->IsInitialized());

			MeshBatch.bDitheredLODTransition &= Settings.bAllowDitheredLODTransition && Settings.Materials.GetMaterialSupportsDither(Section.GetMaterialSlot());

			// The buffer set's batch carries what any of its sections does; each section's batch does what that section does.
			const FRealtimeMeshDrawMask SectionMask = Section.GetDrawMask();
			const bool bMainPass = SectionMask.ShouldRenderMainPass();
			MeshBatch.bUseForMaterial = bMainPass;
			MeshBatch.bUseForDepthPass = bMainPass;
			MeshBatch.bUseAsOccluder = bMainPass;
			MeshBatch.CastShadow = SectionMask.ShouldRenderShadow() && Settings.bCastDynamicShadow && Settings.bCastShadowInView;
#if RHI_RAYTRACING
			MeshBatch.CastRayTracedShadow = SectionMask.ShouldRenderShadow() && Settings.bCastDynamicShadow;
#endif
			FMeshBatchElement& BatchElement = MeshBatch.Elements[0];
			BatchElement.MinScreenSize = Settings.LODScreenSizes.GetLowerBoundValue();
			BatchElement.MaxScreenSize = Settings.LODScreenSizes.GetUpperBoundValue();
			return true;
		}
	}

	bool FRealtimeMeshComponentSceneProxy::BuildMeshBatch(FMeshBatch& MeshBatch, const FRealtimeMeshBufferSetProxy& BufferSet, const FRealtimeMeshSectionProxy& Section,
		FMaterialRenderProxy* MaterialOverride, const TRange<float>& LODScreenSizes, bool bAllowDitheredLODTransition, bool bCastShadowInView) const
	{
		FRealtimeMeshBatchSettings Settings{ MaterialMap };
		Settings.MaterialOverride = MaterialOverride;
		Settings.PrimitiveUniformBuffer = GetUniformBuffer();
		Settings.LODScreenSizes = LODScreenSizes;
		Settings.bReverseCulling = IsLocalToWorldDeterminantNegative();
		Settings.bAllowDitheredLODTransition = bAllowDitheredLODTransition;
		Settings.bCastDynamicShadow = bCastDynamicShadow;
		Settings.bCastShadowInView = bCastShadowInView;
		return BuildRealtimeMeshBatch(MeshBatch, BufferSet, Section, Settings);
	}

	void FRealtimeMeshComponentSceneProxy::DrawStaticElements(FStaticPrimitiveDrawInterface* PDI)
	{
		SCOPE_CYCLE_COUNTER(STAT_RealtimeMeshComponentSceneProxy_DrawStaticMeshElements);
		Diagnostics::CountUpdatePathEvent(Diagnostics::EUpdatePathEvent::StaticElementsGathered);
		bStaticElementsGathered.store(true, std::memory_order_relaxed);

		// The scene keeps these batches until it gathers new ones or removes the primitive. The drawn version keeps
		// their vertex factories and buffers alive meanwhile: a version this scene proxy switches to without a
		// regather has the same buffer set nodes on its static path (HaveSameStaticDrawPath), and nodes never change
		// their vertex factory or buffers.

		for (const int32 LODIndex : RealtimeMeshProxy->GetActiveStaticLODIndices())
		{
			const auto& LODSlot = RealtimeMeshProxy->GetLODs()[LODIndex];
			if (!LODSlot.IsValid())
			{
				continue;
			}
			const FRealtimeMeshLODProxy* LOD = LODSlot.Get();

			FLODMask LODMask;
			LODMask.SetLOD(LODIndex);

			const auto LODScreenSizes = RealtimeMeshProxy->GetScreenSizeRangeForLOD(LODIndex);
			const auto& BufferSets = LOD->GetBufferSets();
			const auto& Sections = LOD->GetSections();
			const bool bAllowDitheredLODTransition = bAnyMaterialUsesDithering && !IsMovable() && LODMask.IsDithered();

#if RHI_RAYTRACING && RMC_ENGINE_STATIC_RAY_TRACING_FROM_STATIC_BATCHES
			// The scene builds a static scene proxy's ray tracing mesh commands from these batches, one per segment of the
			// LOD's geometry, which each batch names.
			TArray<int32, TInlineAllocator<16>> SegmentBySection;
			if (bStaticRayTracing)
			{
				SegmentBySection.Init(INDEX_NONE, Sections.Num());
				const TArray<FRealtimeMeshRenderEntry>& RayTracingEntries = LOD->GetRayTracingRenderEntries();
				if (RayTracingEntries.Num() > 0)
				{
					const FRealtimeMeshRayTracingSectionLayout Layout = BufferSets[RayTracingEntries[0].BufferSetIndex]->GetRayTracingBuildSignature().GetLayout();
					for (int32 Index = 0; Index < RayTracingEntries.Num() && Index < Layout.SectionSegments.Num(); ++Index)
					{
						SegmentBySection[RayTracingEntries[Index].SectionIndex] = Layout.SectionSegments[Index];
					}
				}
			}
#endif

			for (const FRealtimeMeshRenderEntry& Entry : LOD->GetStaticRenderEntries())
			{
				FMeshBatch MeshBatch;
				MeshBatch.bWireframe = false;
				if (!BuildMeshBatch(MeshBatch, *BufferSets[Entry.BufferSetIndex], *Sections[Entry.SectionIndex], nullptr, LODScreenSizes, bAllowDitheredLODTransition, true)
					|| !SetupMeshBatchInstancing(MeshBatch))
				{
					continue;
				}
#if RHI_RAYTRACING && RMC_ENGINE_STATIC_RAY_TRACING_FROM_STATIC_BATCHES
				if (SegmentBySection.IsValidIndex(Entry.SectionIndex) && SegmentBySection[Entry.SectionIndex] != INDEX_NONE)
				{
					MeshBatch.SegmentIndex = SegmentBySection[Entry.SectionIndex];
				}
#endif

				// A section that isn't drawn in the main pass isn't drawn into runtime virtual textures either.
				if (RuntimeVirtualTextureMaterialTypes.Num() > 0 && MeshBatch.bUseForMaterial)
				{
					FMeshBatch RVTMeshBatch(MeshBatch);
					SetupMeshBatchForRuntimeVirtualTexture(RVTMeshBatch);
					for (ERuntimeVirtualTextureMaterialType MaterialType : RuntimeVirtualTextureMaterialTypes)
					{
						RVTMeshBatch.RuntimeVirtualTextureMaterialType = (uint32)MaterialType;
						PDI->DrawMesh(RVTMeshBatch, RealtimeMeshProxy->GetLODScreenSize(LODIndex));
					}
				}

				PDI->DrawMesh(MeshBatch, RealtimeMeshProxy->GetLODScreenSize(LODIndex));
			}
		}
	}

	void FRealtimeMeshComponentSceneProxy::DrawDebugVectorsDynamic(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const
	{
		const float LineLength = CVarRealtimeMeshDebugLineLength.GetValueOnRenderThread();
		// TBN bitmask only; vertex colors are handled on their own path.
		uint32 DebugMode = 0;
		if (CVarRealtimeMeshShowNormals.GetValueOnRenderThread() != 0) DebugMode |= FRealtimeMeshDebugVertexFactory::Normals;
		if (CVarRealtimeMeshShowTangents.GetValueOnRenderThread() != 0) DebugMode |= FRealtimeMeshDebugVertexFactory::Tangents;
		if (CVarRealtimeMeshShowBinormals.GetValueOnRenderThread() != 0) DebugMode |= FRealtimeMeshDebugVertexFactory::Binormals;
		const uint32 NumDebugModes = FMath::CountBits(DebugMode);
		if (NumDebugModes == 0)
		{
			return;
		}

		// Prefer a material that renders interpolated vertex colors, falling back to a wireframe-tinted proxy.
		FMaterialRenderProxy* DebugMaterial = nullptr;
		if (GEngine->VertexColorViewModeMaterial_ColorOnly)
		{
			DebugMaterial = GEngine->VertexColorViewModeMaterial_ColorOnly->GetRenderProxy();
		}
		else if (GEngine->VertexColorMaterial)
		{
			DebugMaterial = GEngine->VertexColorMaterial->GetRenderProxy();
		}
		else if (GEngine->WireframeMaterial)
		{
			DebugMaterial = new FColoredMaterialRenderProxy(GEngine->WireframeMaterial->GetRenderProxy(), FLinearColor(0.0f, 0.8f, 1.0f));
			Collector.RegisterOneFrameMaterialProxy(DebugMaterial);
		}
		if (!DebugMaterial)
		{
			return;
		}

		// One debug draw per buffer set of each LOD the view draws, regardless of section count; Static and Dynamic
		// buffer sets alike.
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			if (!(VisibilityMap & (1 << ViewIndex)) || !IsShown(Views[ViewIndex]))
			{
				continue;
			}
#if RMC_ENGINE_HAS_FROZEN_VIEW_MATRICES_GUARD
			FFrozenSceneViewMatricesGuard FrozenMatricesGuard(*const_cast<FSceneView*>(Views[ViewIndex]));
#endif
			const FLODMask LODMask = GetLODMask(Views[ViewIndex]);

			for (const int32 LODIndex : RealtimeMeshProxy->GetActiveLODIndices())
			{
				const auto& LODSlot = RealtimeMeshProxy->GetLODs()[LODIndex];
				if (!LODMask.ContainsLOD(LODIndex) || !LODSlot.IsValid())
				{
					continue;
				}
				const FRealtimeMeshLODProxy& LOD = *LODSlot;

				for (const int32 BufferSetIndex : LOD.GetActiveBufferSetIndices())
				{
					const FRealtimeMeshBufferSetProxy* BufferSet = LOD.GetBufferSets()[BufferSetIndex].Get();
					if (!BufferSet->GetStream(FRealtimeMeshStreams::Position) || !BufferSet->GetStream(FRealtimeMeshStreams::Tangents))
					{
						continue;
					}

					const TSharedPtr<FRealtimeMeshDebugVertexFactory> DebugVertexFactory = GetOrCreateDebugVertexFactory(BufferSet, DebugMode, LineLength, Collector.GetRHICommandList());
					if (!DebugVertexFactory.IsValid() || !DebugVertexFactory->IsInitialized() || DebugVertexFactory->GetValidRange().NumVertices() == 0)
					{
						continue;
					}

					// One line per vertex per debug mode. The shared index buffer only holds MaxDebugVertices lines;
					// further vertices go unvisualized.
					const uint32 NumLines = FMath::Min<uint32>(DebugVertexFactory->GetValidRange().NumVertices() * NumDebugModes, FRealtimeMeshDebugLineIndexBuffer::MaxDebugVertices);

					FMeshBatch& DebugMeshBatch = Collector.AllocateMesh();
					DebugMeshBatch.MaterialRenderProxy = DebugMaterial;
					DebugMeshBatch.VertexFactory = DebugVertexFactory.Get();
					DebugMeshBatch.Type = PT_LineList;
					DebugMeshBatch.DepthPriorityGroup = SDPG_World;
					DebugMeshBatch.bCanApplyViewModeOverrides = false;
					DebugMeshBatch.bUseWireframeSelectionColoring = false;
					DebugMeshBatch.bWireframe = false;

					FMeshBatchElement& BatchElement = DebugMeshBatch.Elements[0];
					FRealtimeMeshResourceReferenceList DebugResources;
					bool bDepthOnly = false;
					bool bMatrixInverted = false;
					BatchElement.IndexBuffer = &DebugVertexFactory->GetIndexBuffer(bDepthOnly, bMatrixInverted, DebugResources);
					BatchElement.FirstIndex = 0;
					BatchElement.NumPrimitives = NumLines;
					BatchElement.MinVertexIndex = 0;
					// 2 vertices per line, from the clamped NumLines (not the source vertex count).
					BatchElement.MaxVertexIndex = 2 * NumLines - 1;
					BatchElement.BaseVertexIndex = 0;
					BatchElement.NumInstances = 1;
					BatchElement.InstancedLODIndex = 0;
					BatchElement.InstancedLODRange = 0;
					// Required for GPU Scene.
					BatchElement.PrimitiveUniformBuffer = GetUniformBuffer();

					Collector.AddMesh(ViewIndex, DebugMeshBatch);
				}
			}
		}
	}

	void FRealtimeMeshComponentSceneProxy::GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap,
	                                                              FMeshElementCollector& Collector) const
	{
		SCOPE_CYCLE_COUNTER(STAT_RealtimeMeshComponentSceneProxy_GetDynamicMeshElements);

		const bool bWireframe = AllowDebugViewmodes() && ViewFamily.EngineShowFlags.Wireframe;
		const bool bShowVertexColors = CVarRealtimeMeshShowVertexColors.GetValueOnRenderThread() != 0;

		// Once per call, not per entry; the collector frees it at end of frame.
		FColoredMaterialRenderProxy* WireframeMaterialInstance = nullptr;
		if (bWireframe && GEngine->WireframeMaterial)
		{
			WireframeMaterialInstance = new FColoredMaterialRenderProxy(GEngine->WireframeMaterial->GetRenderProxy(), FLinearColor(0.0f, 0.16f, 1.0f));
			Collector.RegisterOneFrameMaterialProxy(WireframeMaterialInstance);
		}

		// The vertex color view wins over wireframe, which wins over the sections' materials.
		FMaterialRenderProxy* MaterialOverride = bWireframe ? WireframeMaterialInstance : nullptr;
		if (bShowVertexColors && GEngine->VertexColorViewModeMaterial_ColorOnly)
		{
			MaterialOverride = GEngine->VertexColorViewModeMaterial_ColorOnly->GetRenderProxy();
		}

		const FDynamicInstancing* Instancing = BeginDynamicInstancing(Views, VisibilityMap, Collector);

		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			const FSceneView* View = Views[ViewIndex];
			// As GetViewRelevance decides it, which leaves the static path out of these views.
			const bool bForceDynamicPath = IsRichView(*Views[ViewIndex]->Family) || bWireframe || IsSelected() || bShowVertexColors;

			if (!IsShown(View) || !(VisibilityMap & (1 << ViewIndex)))
			{
				continue;
			}

#if RMC_ENGINE_HAS_FROZEN_VIEW_MATRICES_GUARD
			FFrozenSceneViewMatricesGuard FrozenMatricesGuard(*const_cast<FSceneView*>(Views[ViewIndex]));
#endif
			FLODMask LODMask = GetLODMask(View);

			const TArrayView<const int32> LODIndices = bForceDynamicPath
				? RealtimeMeshProxy->GetActiveLODIndices()
				: RealtimeMeshProxy->GetActiveDynamicLODIndices();

			for (const int32 LODIndex : LODIndices)
			{
				if (!ShouldDrawDynamicLOD(Instancing, ViewIndex, LODMask, LODIndex))
				{
					continue;
				}
				const auto& LODSlot = RealtimeMeshProxy->GetLODs()[LODIndex];
				if (!LODSlot.IsValid())
				{
					continue;
				}
				const FRealtimeMeshLODProxy* LOD = LODSlot.Get();

				const auto LODScreenSizes = RealtimeMeshProxy->GetScreenSizeRangeForLOD(LODIndex);
				const auto& BufferSets = LOD->GetBufferSets();
				const auto& Sections = LOD->GetSections();
				const TArray<FRealtimeMeshRenderEntry>& Entries = bForceDynamicPath
					? LOD->GetAllRenderEntries()
					: LOD->GetDynamicRenderEntries();
				const bool bAllowDitheredLODTransition = bAnyMaterialUsesDithering && !IsMovable() && LODMask.IsDithered();

				for (const FRealtimeMeshRenderEntry& Entry : Entries)
				{
					FMeshBatch& MeshBatch = Collector.AllocateMesh();
					MeshBatch.bWireframe = bWireframe;
					if (!BuildMeshBatch(MeshBatch, *BufferSets[Entry.BufferSetIndex], *Sections[Entry.SectionIndex], MaterialOverride, LODScreenSizes, bAllowDitheredLODTransition, true)
						|| !SetupDynamicMeshBatchInstancing(Instancing, ViewIndex, MeshBatch))
					{
						continue;
					}

					Collector.AddMesh(ViewIndex, MeshBatch);
				}
			}
		}
		
		DrawDebugVectorsDynamic(Views, ViewFamily, VisibilityMap, Collector);


#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			if (VisibilityMap & (1 << ViewIndex))
			{
				// Simple collision as wireframe, unless complex is used as simple.
				if (ViewFamily.EngineShowFlags.Collision && IsCollisionEnabled() && CollisionGeometry.IsValid())
				{
					const FColor CollisionColor = GetSelectionColor(FColor(157, 149, 223, 255), IsSelected(), IsHovered()).ToFColor(true);
					for (const FMatrix& CollisionTransform : GetCollisionViewTransforms())
					{
						CollisionGeometry->GetAggGeom(FTransform(CollisionTransform), CollisionColor, NULL, false, false, DrawsVelocity(), ViewIndex, Collector);
					}
				}

				RenderBounds(Collector.GetPDI(ViewIndex), ViewFamily.EngineShowFlags, GetBounds(), IsSelected());
			}
		}
#endif
	}

	void FRealtimeMeshComponentSceneProxy::GetDistanceFieldAtlasData(const FDistanceFieldVolumeData*& OutDistanceFieldData, float& SelfShadowBias) const
	{
		OutDistanceFieldData = RealtimeMeshProxy->GetDistanceFieldData();
		SelfShadowBias = DistanceFieldSelfShadowBias;
	}

#if RMC_ENGINE_PROXY_OVERRIDES_DISTANCE_FIELD_INSTANCE_DATA
	void FRealtimeMeshComponentSceneProxy::GetDistanceFieldInstanceData(TArray<FRenderTransform>& InstanceLocalToPrimitiveTransforms) const
	{
		check(InstanceLocalToPrimitiveTransforms.IsEmpty());

		if (RealtimeMeshProxy->HasDistanceFieldData())
		{
			InstanceLocalToPrimitiveTransforms.Add(FRenderTransform::Identity);
		}
	}
#endif

	bool FRealtimeMeshComponentSceneProxy::HasDistanceFieldRepresentation() const
	{
		bool bCastsDS = CastsDynamicShadow();
		bool bAffectsDFLighting = AffectsDistanceFieldLighting();
		bool bHasDF = RealtimeMeshProxy->HasDistanceFieldData();
		
		return bCastsDS && bAffectsDFLighting && bHasDF;
	}

	bool FRealtimeMeshComponentSceneProxy::HasDynamicIndirectShadowCasterRepresentation() const
	{
		return bCastsDynamicIndirectShadow && HasDistanceFieldRepresentation();
	}

	const FCardRepresentationData* FRealtimeMeshComponentSceneProxy::GetMeshCardRepresentation() const
	{
		return RealtimeMeshProxy->GetCardRepresentation();
	}


#if RHI_RAYTRACING
	bool FRealtimeMeshComponentSceneProxy::IsRayTracingStaticRelevant() const
	{
		return bStaticRayTracing;
	}

#if RMC_ENGINE_PROXY_ADDS_RAY_TRACING_COMPUTE_LOD
	ERayTracingPrimitiveFlags FRealtimeMeshComponentSceneProxy::GetRayTracingPrimitiveFlags()
	{
		ERayTracingPrimitiveFlags Flags = FPrimitiveSceneProxy::GetRayTracingPrimitiveFlags();
		// Without ComputeLOD the static gather traces LOD 0 at every distance.
		constexpr ERayTracingPrimitiveFlags NotCached = ERayTracingPrimitiveFlags::Dynamic | ERayTracingPrimitiveFlags::Exclude | ERayTracingPrimitiveFlags::Skip
			| ERayTracingPrimitiveFlags::UnsupportedProxyType;
		if (!EnumHasAnyFlags(Flags, NotCached))
		{
			Flags |= ERayTracingPrimitiveFlags::ComputeLOD;
		}
		return Flags;
	}
#endif

	TArray<FRayTracingGeometry*> FRealtimeMeshComponentSceneProxy::GetStaticRayTracingGeometries() const
	{
		// 5.5-5.7 ask every scene proxy for these when it's added (on the game thread) and keep them for its life.
		TArray<FRayTracingGeometry*> Geometries;
		if (bStaticRayTracing)
		{
			Geometries.Reserve(StaticRayTracingGeometries.Num());
			for (const FRayTracingGeometry* Geometry : StaticRayTracingGeometries)
			{
				Geometries.Add(const_cast<FRayTracingGeometry*>(Geometry));
			}
		}
		return Geometries;
	}

	FRealtimeMeshRayTracingGeometryGroup FRealtimeMeshComponentSceneProxy::GetRayTracingGeometryGroupHandle() const
	{
		// The scene registers a scene proxy with this group when it adds it, references the group while the primitive is
		// in ray tracing (reference-based residency) and has the scene re-cache the proxy's ray tracing state when a
		// geometry in it is built.
		return StaticRayTracingGroup;
	}


	void FRealtimeMeshComponentSceneProxy::GetDynamicRayTracingInstances(class FRayTracingInstanceCollector& Collector)
	{
		SCOPE_CYCLE_COUNTER(STAT_RealtimeMeshComponentSceneProxy_GetDynamicRayTracingInstances);
		Diagnostics::FScopedRayTracingInstanceGather GatherDiagnostics;

		GatherRealtimeMeshRayTracingInstances(Collector, *this, *RealtimeMeshProxy, MaterialMap, [this](FRayTracingInstance& RayTracingInstance)
		{
			return SetupRayTracingInstancePlacement(RayTracingInstance);
		}, &RayTracingInstances);
	}

	bool ShouldRayTraceRealtimeMeshes()
	{
		return CVarRayTracingRealtimeMesh.GetValueOnRenderThread() != 0;
	}

	bool HasRealtimeMeshRayTracingGeometry(const FRealtimeMeshProxy& Version)
	{
		for (const int32 LODIndex : Version.GetActiveLODIndices())
		{
			if (Version.GetLODs()[LODIndex]->GetDrawMask().ShouldRenderInRayTracing())
			{
				return true;
			}
		}
		return false;
	}

	struct FRealtimeMeshRayTracingInstanceCache::FData
	{
		FCriticalSection Lock;
		std::atomic<bool> bBuilt[REALTIME_MESH_MAX_LODS] = {};
		TArray<FInstance> LODs[REALTIME_MESH_MAX_LODS];
	};

	namespace
	{
		// Keeps instances handed out as views alive until the frame in flight is done.
		struct FRetiredRayTracingInstances final : FDeferredCleanupInterface
		{
			explicit FRetiredRayTracingInstances(TSharedPtr<FRealtimeMeshRayTracingInstanceCache::FData>&& InData)
				: Data(MoveTemp(InData))
			{
			}
			TSharedPtr<FRealtimeMeshRayTracingInstanceCache::FData> Data;
		};
	}

	FRealtimeMeshRayTracingInstanceCache::FRealtimeMeshRayTracingInstanceCache()
		: Data(MakeShared<FData>())
	{
	}

	void FRealtimeMeshRayTracingInstanceCache::Invalidate()
	{
		bool bAnyBuilt = false;
		for (const std::atomic<bool>& bBuilt : Data->bBuilt)
		{
			bAnyBuilt |= bBuilt.load(std::memory_order_relaxed);
		}
		if (bAnyBuilt)
		{
			BeginCleanup(new FRetiredRayTracingInstances(MoveTemp(Data)));
			Data = MakeShared<FData>();
		}
	}

	const TArray<FRealtimeMeshRayTracingInstanceCache::FInstance>& FRealtimeMeshRayTracingInstanceCache::FindOrBuild(int32 LODIndex, TFunctionRef<void(TArray<FInstance>&)> Build)
	{
		check(LODIndex >= 0 && LODIndex < REALTIME_MESH_MAX_LODS);
		FData& Current = *Data;
		if (!Current.bBuilt[LODIndex].load(std::memory_order_acquire))
		{
			FScopeLock Lock(&Current.Lock);
			if (!Current.bBuilt[LODIndex].load(std::memory_order_relaxed))
			{
				Build(Current.LODs[LODIndex]);
				Current.bBuilt[LODIndex].store(true, std::memory_order_release);
			}
		}
		return Current.LODs[LODIndex];
	}

	namespace
	{
		// One instance per buffer set of LOD with ray tracing geometry, one material per main pass section in it.
		// bReverseCulling: the component's own choice only (IsCullingReversedByComponent), never the transform's determinant.
		// Rays see a triangle's facing in object space, which an instance transform that mirrors doesn't change, and the
		// renderer takes a dynamic instance's TriangleCullReverse flag from its batches' ReverseCulling
		// (BuildRayTracingInstanceMaskAndFlags), as it takes a cached mesh command's from IsCullingReversedByComponent
		// (SetupRayTracingMeshCommandMaskAndStatus, 5.5-5.8). Engine static meshes do the same for both paths.
		void BuildRayTracingInstances(const FPrimitiveSceneProxy& SceneProxy, const FRealtimeMeshProxy& Version, int32 LODIndex, const FRealtimeMeshMaterialProxyMap& Materials,
			TArray<FRealtimeMeshRayTracingInstanceCache::FInstance>& OutInstances, bool bReverseCulling)
		{
			const FRealtimeMeshLODProxy* LOD = Version.GetLODs()[LODIndex].Get();

			FRealtimeMeshBatchSettings BatchSettings{ Materials };
			BatchSettings.PrimitiveUniformBuffer = SceneProxy.GetUniformBuffer();
			BatchSettings.LODScreenSizes = Version.GetScreenSizeRangeForLOD(LODIndex);
			BatchSettings.bReverseCulling = bReverseCulling;
			BatchSettings.bRayTracing = true;
			BatchSettings.bCastDynamicShadow = SceneProxy.CastsDynamicShadow();

			const auto& BufferSets = LOD->GetBufferSets();
			const auto& Sections = LOD->GetSections();
			const TArray<FRealtimeMeshRenderEntry>& RTEntries = LOD->GetRayTracingRenderEntries();

			// Entries are grouped by buffer set, in the order its geometry's layout lists their segments.
			for (int32 Cursor = 0; Cursor < RTEntries.Num();)
			{
				const int32 GroupBufferSetIndex = RTEntries[Cursor].BufferSetIndex;
				const int32 GroupStart = Cursor;
				while (Cursor < RTEntries.Num() && RTEntries[Cursor].BufferSetIndex == GroupBufferSetIndex)
				{
					++Cursor;
				}
				const FRealtimeMeshBufferSetProxy* BufferSet = BufferSets[GroupBufferSetIndex].Get();
				check(BufferSet->GetVertexFactory().IsValid() && BufferSet->GetVertexFactory()->IsInitialized());
				const FRealtimeMeshRayTracingSectionLayout Layout = BufferSet->GetRayTracingBuildSignature().GetLayout();
				const int32 NumSections = Cursor - GroupStart;
				if (!ensureMsgf(Layout.SectionSegments.Num() == NumSections, TEXT("Ray tracing geometry of %s doesn't list the sections its LOD ray traces."), *BufferSet->GetKey().ToString()))
				{
					continue;
				}

				// One batch per section, then one material per segment (the renderer checks the counts match), each with
				// its segment index. A gap (a disabled segment, which has no primitives) is never hit; it takes a
				// neighbouring section's batch so the instance's mask and opacity are what the sections make them.
				TArray<FMeshBatch> SectionBatches;
				SectionBatches.SetNum(NumSections);
				TBitArray<> bBuilt(false, NumSections);
				for (int32 Section = 0; Section < NumSections; ++Section)
				{
					bBuilt[Section] = BuildRealtimeMeshBatch(SectionBatches[Section], *BufferSet, *Sections[RTEntries[GroupStart + Section].SectionIndex], BatchSettings);
					SectionBatches[Section].bWireframe = false;
				}
				const int32 AnyBuilt = bBuilt.Find(true);
				const TArray<int32> SegmentSections = Layout.GetSegmentMaterialSections();
				if (AnyBuilt == INDEX_NONE || SegmentSections.Num() != Layout.Segments.Num())
				{
					continue;
				}
				TArray<FMeshBatch> SegmentMaterials;
				SegmentMaterials.Reserve(SegmentSections.Num());
				for (int32 Segment = 0; Segment < SegmentSections.Num(); ++Segment)
				{
					const int32 Section = SegmentSections[Segment];
					FMeshBatch& Material = SegmentMaterials.Add_GetRef(SectionBatches[bBuilt.IsValidIndex(Section) && bBuilt[Section] ? Section : AnyBuilt]);
					Material.SegmentIndex = Segment;
				}

				FRealtimeMeshRayTracingInstanceCache::FInstance& Instance = OutInstances.AddDefaulted_GetRef();
				Instance.Geometry = BufferSet->GetRayTracingGeometry();
				check(Instance.Geometry);
				Instance.Materials = MoveTemp(SegmentMaterials);
			}
		}
	}

	void OnRealtimeMeshRayTracingInstancesChanged(FPrimitiveSceneProxy& SceneProxy)
	{
#if !RMC_ENGINE_RESETS_DYNAMIC_RAY_TRACING_INSTANCE_FLAGS
		// Rebuilding the cached state resets the flags (FPrimitiveSceneInfo::UpdateCachedRayTracingInstance), so a
		// mesh that no longer has every section casting shadows isn't left forced opaque, which would skip the
		// any-hit shader that keeps shadow rays off its other sections.
		if (SceneProxy.GetPrimitiveSceneInfo())
		{
			SceneProxy.GetScene().UpdateCachedRayTracingState(&SceneProxy);
		}
#endif
	}

	bool IsRayTracedThroughNaniteSceneProxy(const FRealtimeMeshProxy& Version)
	{
		return IsRayTracingAllowed() && ::Nanite::GetRayTracingMode() == ::Nanite::ERayTracingMode::Fallback && HasRealtimeMeshRayTracingGeometry(Version);
	}

	void GatherRealtimeMeshRayTracingInstances(FRayTracingInstanceCollector& Collector, const FPrimitiveSceneProxy& SceneProxy, const FRealtimeMeshProxy& Version,
		const FRealtimeMeshMaterialProxyMap& Materials, TFunctionRef<bool(FRayTracingInstance&)> PlaceInstance, FRealtimeMeshRayTracingInstanceCache* Cache)
	{
		if (!ShouldRayTraceRealtimeMeshes())
		{
			return;
		}

#if RMC_ENGINE_RAY_TRACING_COLLECTOR_PER_VIEW
		// No single reference view: use the first active view, as engine proxies do.
		const TConstArrayView<const FSceneView*> RayTracingViews = Collector.GetViews();
		const uint32 RayTracingVisibilityMap = Collector.GetVisibilityMap();
		const int32 FirstActiveViewIndex = FMath::CountTrailingZeros(RayTracingVisibilityMap);
		checkf(RayTracingViews.IsValidIndex(FirstActiveViewIndex), TEXT("GetDynamicRayTracingInstances called with no active view."));
		const FSceneView* ReferenceView = RayTracingViews[FirstActiveViewIndex];
#else
		const FSceneView* ReferenceView = Collector.GetReferenceView();
#endif
		// The LOD the view picks, or the next one with ray tracing geometry, as engine proxies fall forward to the next
		// LOD with valid geometry.
		const int32 PickedLODIndex = ComputeRealtimeMeshLOD(Version, SceneProxy.GetBounds(), *ReferenceView);
		int32 LODIndex = INDEX_NONE;
		for (const int32 ActiveLODIndex : Version.GetActiveLODIndices())
		{
			if (ActiveLODIndex >= PickedLODIndex && Version.GetLODs()[ActiveLODIndex]->GetDrawMask().ShouldRenderInRayTracing())
			{
				LODIndex = ActiveLODIndex;
				break;
			}
		}
		if (PickedLODIndex == INDEX_NONE || LODIndex == INDEX_NONE)
		{
			return;
		}

		TArray<FRealtimeMeshRayTracingInstanceCache::FInstance> FrameInstances;
		const TArray<FRealtimeMeshRayTracingInstanceCache::FInstance>* Instances = &FrameInstances;
		if (Cache)
		{
			Instances = &Cache->FindOrBuild(LODIndex, [&](TArray<FRealtimeMeshRayTracingInstanceCache::FInstance>& OutInstances)
			{
				BuildRayTracingInstances(SceneProxy, Version, LODIndex, Materials, OutInstances, SceneProxy.IsCullingReversedByComponent());
			});
		}
		else
		{
			BuildRayTracingInstances(SceneProxy, Version, LODIndex, Materials, FrameInstances, SceneProxy.IsCullingReversedByComponent());
		}

		for (const FRealtimeMeshRayTracingInstanceCache::FInstance& Instance : *Instances)
		{
			const FRayTracingGeometry* RayTracingGeometry = Instance.Geometry;
#if RMC_ENGINE_RAY_TRACING_GEOMETRY_HAS_INITIALIZER_GETTER
			const FRayTracingGeometryInitializer& Initializer = RayTracingGeometry->GetInitializer();
#else
			const FRayTracingGeometryInitializer& Initializer = RayTracingGeometry->Initializer;
#endif
			check(Initializer.TotalPrimitiveCount > 0 && Initializer.IndexBuffer.IsValid());

			// Reference-based residency evicts geometry the TLAS stops referencing (e.g. while hidden), leaving no RHI object.
#if RMC_ENGINE_PROXY_REFERENCES_RAY_TRACING_GEOMETRY
			// Proxies reference evicted geometry themselves and skip the instance until it is resident again.
			if (RayTracingGeometry->IsEvicted())
			{
				Collector.AddReferencedGeometry(RayTracingGeometry->GetGeometryHandle());
				continue;
			}
			checkf(RayTracingGeometry->GetRHI(), TEXT("Ray tracing instance must have a valid geometry."));
#endif
#if RMC_ENGINE_SKIPS_RAY_TRACING_INSTANCES_WITH_PENDING_BUILDS
			// The renderer drops (with an ensure) an instance whose geometry still has a build queued, which a build
			// budget (r.RayTracing.Geometry.MaxBuiltPrimitivesPerFrame) leaves for later frames. Engine proxies skip it
			// and raise the build's priority; the reference keeps it resident meanwhile.
			if (RayTracingGeometry->HasPendingBuildRequest())
			{
				RayTracingGeometry->BoostBuildPriority();
				Collector.AddReferencedGeometry(RayTracingGeometry->GetGeometryHandle());
				continue;
			}
#endif
#if RMC_ENGINE_PROXY_REFERENCES_RAY_TRACING_GEOMETRY
			if (!RayTracingGeometry->IsValid() || !RayTracingGeometry->IsInitialized())
			{
				continue;
			}
#else
			// Before 5.8 the renderer references every submitted instance's geometry and only then skips an evicted
			// one (RayTracing.cpp, AddInstancesToScene), so an evicted geometry's instance is still submitted, or the
			// geometry would never become resident again.
			checkf(RayTracingGeometry->GetRHI() || RayTracingGeometry->IsEvicted(), TEXT("Ray tracing instance must have a valid geometry."));
			if (!RayTracingGeometry->IsInitialized() || (!RayTracingGeometry->IsValid() && !RayTracingGeometry->IsEvicted()))
			{
				continue;
			}
#endif
			// An instance with no materials trips engine asserts.
			if (Instance.Materials.IsEmpty())
			{
				continue;
			}

			FRayTracingInstance RayTracingInstance;
			RayTracingInstance.Geometry = RayTracingGeometry;
			if (!PlaceInstance(RayTracingInstance))
			{
				continue;
			}
			if (Cache)
			{
				RayTracingInstance.MaterialsView = Instance.Materials;
			}
			else
			{
				RayTracingInstance.Materials = Instance.Materials;
			}

#if RMC_ENGINE_RAY_TRACING_COLLECTOR_PER_VIEW
			for (int32 ViewIndex = 0; ViewIndex < RayTracingViews.Num(); ++ViewIndex)
			{
				if ((RayTracingVisibilityMap & (1u << ViewIndex)) != 0)
				{
					Collector.AddRayTracingInstance(ViewIndex, RayTracingInstance);
				}
			}
#else
			Collector.AddRayTracingInstance(MoveTemp(RayTracingInstance));
#endif
		}
	}
#endif

#if RHI_RAYTRACING
#if !RMC_ENGINE_STATIC_RAY_TRACING_FROM_STATIC_BATCHES
	namespace
	{
		/** The ray tracing materials of a static scene proxy's LOD, one per segment of Geometry (the LOD's only one), as the dynamic path builds them. */
		bool BuildStaticRayTracingMaterials(const FPrimitiveSceneProxy& SceneProxy, const FRealtimeMeshProxy& Version, const FRealtimeMeshMaterialProxyMap& Materials,
			int32 LODIndex, const FRayTracingGeometry* Geometry, TArray<FMeshBatch>& OutMaterials)
		{
			TArray<FRealtimeMeshRayTracingInstanceCache::FInstance> Instances;
			BuildRayTracingInstances(SceneProxy, Version, LODIndex, Materials, Instances, SceneProxy.IsCullingReversedByComponent());
			if (!ensureMsgf(Instances.Num() == 1 && Instances[0].Geometry == Geometry && !Instances[0].Materials.IsEmpty(),
				TEXT("LOD %d of %s doesn't have the ray tracing geometry its scene proxy was made with."), LODIndex, *Version.GetContext()->GetMeshName().ToString()))
			{
				return false;
			}
			OutMaterials = MoveTemp(Instances[0].Materials);
			return true;
		}
	}
#endif

#if RMC_ENGINE_HAS_STATIC_RAY_TRACING_INSTANCES
	void FRealtimeMeshComponentSceneProxy::GetStaticRayTracingInstances(FStaticRayTracingInstances& OutRayTracingInstances)
	{
		// Called on parallel tasks whenever the scene caches this primitive's ray tracing state: at a static mesh
		// regather, and when a geometry in its group is built or made resident again.
		if (!bStaticRayTracing)
		{
			return;
		}
		OutRayTracingInstances.LODs.SetNum(StaticRayTracingGeometries.Num());
		for (int32 LODIndex = 0; LODIndex < StaticRayTracingGeometries.Num(); ++LODIndex)
		{
			FRayTracingInstance& Instance = OutRayTracingInstances.LODs[LODIndex].Instances.AddDefaulted_GetRef();
			Instance.Geometry = StaticRayTracingGeometries[LODIndex];
			// The scene reads the first instance of every LOD.
			if (!BuildStaticRayTracingMaterials(*this, *RealtimeMeshProxy, MaterialMap, LODIndex, StaticRayTracingGeometries[LODIndex], Instance.Materials))
			{
				OutRayTracingInstances.LODs.Reset();
				return;
			}
		}
	}
#elif !RMC_ENGINE_STATIC_RAY_TRACING_FROM_STATIC_BATCHES
	ERayTracingPrimitiveFlags FRealtimeMeshComponentSceneProxy::GetCachedRayTracingInstance(FRayTracingInstance& OutRayTracingInstance)
	{
		// Called on parallel tasks whenever the scene caches this primitive's ray tracing state. Every LOD's materials in
		// one list, each batch with its LOD and segment index.
		const ERayTracingPrimitiveFlags Flags = FPrimitiveSceneProxy::GetCachedRayTracingInstance(OutRayTracingInstance);
		constexpr ERayTracingPrimitiveFlags NotCached = ERayTracingPrimitiveFlags::Dynamic | ERayTracingPrimitiveFlags::Exclude | ERayTracingPrimitiveFlags::Skip
			| ERayTracingPrimitiveFlags::UnsupportedProxyType;
		if (!bStaticRayTracing || EnumHasAnyFlags(Flags, NotCached))
		{
			return Flags;
		}
		for (int32 LODIndex = 0; LODIndex < StaticRayTracingGeometries.Num(); ++LODIndex)
		{
			TArray<FMeshBatch> Materials;
			if (!BuildStaticRayTracingMaterials(*this, *RealtimeMeshProxy, MaterialMap, LODIndex, StaticRayTracingGeometries[LODIndex], Materials))
			{
				OutRayTracingInstance.Materials.Reset();
				return ERayTracingPrimitiveFlags::Exclude;
			}
			OutRayTracingInstance.Materials.Append(MoveTemp(Materials));
		}
		return Flags;
	}
#endif

	bool FRealtimeMeshComponentSceneProxy::SetupRayTracingInstancePlacement(FRayTracingInstance& RayTracingInstance) const
	{
		// A view of the scene proxy's own transform, which only changes between frames.
		RayTracingInstance.InstanceTransformsView = MakeArrayView(&GetLocalToWorld(), 1);
		return true;
	}
#endif

	int8 FRealtimeMeshComponentSceneProxy::GetCurrentFirstLOD() const
	{
		return RealtimeMeshProxy->GetFirstLODIndex();
	}

	int8 FRealtimeMeshComponentSceneProxy::ComputeTemporalStaticMeshLOD(const FVector4& Origin, const float SphereRadius, const FSceneView& View, int32 MinLOD, float FactorScale,
	                                                                    int32 SampleIndex) const
	{
#if RMC_ENGINE_VIEW_MATRICES_HAS_VIEW_TO_CLIP
		const FMatrix& ViewToClip = View.ViewMatrices.GetViewToClip();
#else
		const FMatrix& ViewToClip = View.ViewMatrices.GetProjectionMatrix();
#endif
		const float ScreenRadiusSquared = ComputeBoundsScreenRadiusSquared(Origin, SphereRadius, View.GetTemporalLODOrigin(SampleIndex), ViewToClip)
			* FactorScale * FactorScale * View.LODDistanceFactor * View.LODDistanceFactor;

		const int32 LODIndex = RealtimeMeshProxy->GetLODForScreenRadiusSquared(ScreenRadiusSquared, MinLOD);
		return static_cast<int8>(LODIndex != INDEX_NONE ? LODIndex : MinLOD);
	}

	int8 FRealtimeMeshComponentSceneProxy::ComputeStaticMeshLOD(const FVector4& Origin, const float SphereRadius, const FSceneView& View, int32 MinLOD, float FactorScale) const
	{
		const FSceneView& LODView = GetLODView(View);
		const float ScreenRadiusSquared = ComputeBoundsScreenRadiusSquared(Origin, SphereRadius, LODView) * FactorScale * FactorScale * LODView.LODDistanceFactor * LODView.
			LODDistanceFactor;

		const int32 LODIndex = RealtimeMeshProxy->GetLODForScreenRadiusSquared(ScreenRadiusSquared, MinLOD);
		return static_cast<int8>(LODIndex != INDEX_NONE ? LODIndex : MinLOD);
	}


	namespace
	{
		float GetStaticMeshLODInvScreenSizeScale()
		{
			const FCachedSystemScalabilityCVars CachedSystemScalabilityCVars = GetCachedScalabilityCVars();
			return CachedSystemScalabilityCVars.StaticMeshLODDistanceScale != 0.f ? 1.0f / CachedSystemScalabilityCVars.StaticMeshLODDistanceScale : 1.0f;
		}
	}

	FLODMask FRealtimeMeshComponentSceneProxy::GetLODMask(const FSceneView* View) const
	{
		FLODMask Result;

		if (View->DrawDynamicFlags & EDrawDynamicFlags::ForceLowestLOD)
		{
			Result.SetLOD(RealtimeMeshProxy->GetLastLODIndex());
		}
#if WITH_EDITOR
		else if (View->Family && View->Family->EngineShowFlags.LOD == 0)
		{
			Result.SetLOD(FMath::Max(RealtimeMeshProxy->GetFirstLODIndex(), 0));
		}
#endif
		else
		{
			const FBoxSphereBounds& ProxyBounds = GetBounds();
			bool bUseDithered = RealtimeMeshProxy->GetLastLODIndex() != INDEX_NONE && bAnyMaterialUsesDithering;

			const float InvScreenSizeScale = GetStaticMeshLODInvScreenSizeScale();

			int32 ClampedMinLOD = 0;

			if (bUseDithered)
			{
				for (int32 Sample = 0; Sample < 2; Sample++)
				{
					Result.SetLODSample(ComputeTemporalStaticMeshLOD(ProxyBounds.Origin, ProxyBounds.SphereRadius, *View, ClampedMinLOD, InvScreenSizeScale, Sample), Sample);
				}
			}
			else
			{
				Result.SetLOD(ComputeStaticMeshLOD(ProxyBounds.Origin, ProxyBounds.SphereRadius, *View, ClampedMinLOD, InvScreenSizeScale));
			}
		}

		return Result;
	}

	int32 FRealtimeMeshComponentSceneProxy::GetLOD(const FSceneView* View) const
	{
		const int32 LODIndex = ComputeRealtimeMeshLOD(*RealtimeMeshProxy, GetBounds(), *View);
		return LODIndex != INDEX_NONE ? LODIndex : 0;
	}

	int32 ComputeRealtimeMeshLOD(const FRealtimeMeshProxy& Version, const FBoxSphereBounds& Bounds, const FSceneView& View, int32 MinLOD)
	{
		const float InvScreenSizeScale = GetStaticMeshLODInvScreenSizeScale();
		const FSceneView& LODView = GetLODView(View);
		const float ScreenRadiusSquared = ComputeBoundsScreenRadiusSquared(Bounds.Origin, Bounds.SphereRadius, LODView)
			* FMath::Square(InvScreenSizeScale * LODView.LODDistanceFactor);
		return Version.GetLODForScreenRadiusSquared(ScreenRadiusSquared, MinLOD);
	}

	uint32 FRealtimeMeshComponentSceneProxy::GetMemoryFootprint() const
	{
		return (sizeof(*this) + GetAllocatedSize());
	}

	SIZE_T FRealtimeMeshComponentSceneProxy::GetAllocatedSize() const
	{
		return (FPrimitiveSceneProxy::GetAllocatedSize());
	}

	TSharedPtr<FRealtimeMeshDebugVertexFactory> FRealtimeMeshComponentSceneProxy::GetOrCreateDebugVertexFactory(const FRealtimeMeshBufferSetProxy* BufferSet, uint32 DebugMode, float LineLength, FRHICommandList& RHICmdList) const
	{
		FScopeLock Lock(&DebugVertexFactoryLock);

		if (auto* Existing = DebugVertexFactoryCache.Find(BufferSet))
		{
			if (Existing->Key.Pin().Get() == BufferSet && Existing->Value.IsValid())
			{
				FRealtimeMeshDebugVertexFactory& ExistingVF = *Existing->Value;
				if (ExistingVF.GetDebugMode() != DebugMode || ExistingVF.GetLineLength() != LineLength)
				{
					ExistingVF.SetDebugMode(DebugMode);
					ExistingVF.SetLineLength(LineLength);
					ExistingVF.RefreshUniformBuffer();
				}
				return Existing->Value;
			}
			// A new buffer set at a dead one's address. The cache only holds the drawn version's buffer sets and
			// SwitchVersion empties it, so this is defensive; the old factory waits for the render thread.
			RetiredDebugVertexFactories.Add(MoveTemp(Existing->Value));
		}

		TSharedPtr<FRealtimeMeshDebugVertexFactory> DebugVertexFactory = MakeShared<FRealtimeMeshDebugVertexFactory>(GetScene().GetFeatureLevel());
		DebugVertexFactory->SetDebugMode(DebugMode);
		DebugVertexFactory->SetLineLength(LineLength);

		TMap<FRealtimeMeshStreamKey, TSharedPtr<FRealtimeMeshGPUBuffer>> BufferMap;
		
		if (auto PositionBuffer = BufferSet->GetStream(FRealtimeMeshStreams::Position))
		{
			BufferMap.Add(FRealtimeMeshStreams::Position, PositionBuffer);
		}
		if (auto TangentBuffer = BufferSet->GetStream(FRealtimeMeshStreams::Tangents))
		{
			BufferMap.Add(FRealtimeMeshStreams::Tangents, TangentBuffer);
		}
		if (auto ColorBuffer = BufferSet->GetStream(FRealtimeMeshStreams::Color))
		{
			BufferMap.Add(FRealtimeMeshStreams::Color, ColorBuffer);
		}

		DebugVertexFactory->Initialize(RHICmdList, BufferMap);

		DebugVertexFactoryCache.Add(BufferSet, { BufferSet->AsWeak(), DebugVertexFactory });

		return DebugVertexFactory;
	}
}
