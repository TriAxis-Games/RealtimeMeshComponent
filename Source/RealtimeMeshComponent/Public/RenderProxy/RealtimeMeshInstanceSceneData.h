// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InstanceDataSceneProxy.h"
#include "HAL/CriticalSection.h"

namespace RealtimeMesh
{
	/** A copy of an instanced component's instances, taken on the game thread for the renderer. */
	struct FRealtimeMeshInstanceRenderData
	{
		// Instance to component space.
		TArray<FMatrix44f> InstanceToPrimitive;
		// Previous-frame instance to component space (relative to where the component was then), or empty.
		TArray<FMatrix44f> PrevInstanceToPrimitive;
		TArray<float> CustomData;
		int32 NumCustomDataFloats = 0;
		// One value per instance for the PerInstanceRandom material node.
		TArray<float> RandomIDs;
		// The mesh's own bounds, which every instance shares.
		FBoxSphereBounds MeshLocalBounds;

		int32 Num() const { return InstanceToPrimitive.Num(); }
	};

	/**
	 * A change to some of an instanced component's instances, for the renderer to apply without rewriting the rest.
	 * Instances are only added at the end: every instance past the current count is in both range lists.
	 */
	struct FRealtimeMeshInstanceRenderDataUpdate
	{
		// The instance count after the update; never less than before.
		int32 NumInstances = 0;
		// Runs (first instance, count) whose transforms changed, and their transforms run after run (the previous
		// transforms too, when the instances have them).
		TArray<TPair<int32, int32>> TransformRanges;
		TArray<FMatrix44f> InstanceToPrimitive;
		TArray<FMatrix44f> PrevInstanceToPrimitive;
		// Runs whose custom data changed, and their floats (NumCustomDataFloats per instance) run after run.
		TArray<TPair<int32, int32>> CustomDataRanges;
		TArray<float> CustomData;
		// PerInstanceRandom values of the instances past the current count.
		TArray<float> AddedRandomIDs;

		bool IsEmpty() const { return TransformRanges.IsEmpty() && CustomDataRanges.IsEmpty(); }
	};

	/** Instance-wide draw settings, the same for every instance. */
	struct FRealtimeMeshInstanceDrawSettings
	{
		float LODDistanceScale = 1.0f;
		float MinDrawDistance = 0.0f;
		float StartCullDistance = 0.0f;
		float EndCullDistance = 0.0f;
	};

	/**
	 * The GPU Scene instance data of an instanced Realtime Mesh scene proxy (regular or Nanite): the instances
	 * and the FInstanceSceneDataBuffers made from them. A scene proxy registers GetBuffers() with
	 * SetupInstanceSceneDataBuffers and calls SetPrimitiveTransform_RenderThread from OnTransformChanged; the
	 * component replaces the instances (SetInstances_RenderThread) or changes some of them (UpdateInstances_RenderThread,
	 * SetMeshLocalBounds_RenderThread) and then tells the scene. Changed only on the render thread once the proxy exists.
	 */
	class REALTIMEMESHCOMPONENT_API FRealtimeMeshInstanceSceneData
	{
	public:
		FRealtimeMeshInstanceSceneData(FRealtimeMeshInstanceRenderData&& InInstances, const FRealtimeMeshInstanceDrawSettings& InSettings, const FMatrix& InPrimitiveLocalToWorld);

		const FInstanceSceneDataBuffers* GetBuffers() const { return &Buffers; }
		const FRealtimeMeshInstanceRenderData& GetInstances() const { return Instances; }
		int32 Num() const { return Instances.Num(); }
		bool HasPrevTransforms() const { return Instances.Num() > 0 && Instances.PrevInstanceToPrimitive.Num() == Instances.Num(); }
		const FMatrix& GetPrimitiveLocalToWorld() const { return PrimitiveLocalToWorld; }

		FRealtimeMeshInstanceDrawSettings& GetSettings() { return Settings; }
		const FRealtimeMeshInstanceDrawSettings& GetSettings() const { return Settings; }

		void SetInstances_RenderThread(FRealtimeMeshInstanceRenderData&& InInstances);

		/**
		 * Applies a change to some instances, rewriting only their entries of the buffers (and every previous transform,
		 * after the primitive moved, as SetInstances_RenderThread does).
		 */
		void UpdateInstances_RenderThread(FRealtimeMeshInstanceRenderDataUpdate&& Update);

		/** The mesh's bounds changed: they are every instance's bounds in GPU Scene. Writes only those. */
		void SetMeshLocalBounds_RenderThread(const FBoxSphereBounds& NewMeshLocalBounds);

		/** Rewrites the buffers for a new primitive transform: GPU Scene keeps instances relative to the primitive. */
		void SetPrimitiveTransform_RenderThread(const FMatrix& NewPrimitiveLocalToWorld);

		/** The box corner distance of the mesh's bounds: GPU Scene keeps only the box, so this matches the GPU's LOD. */
		float GetGpuLodInstanceRadius() const { return Instances.MeshLocalBounds.BoxExtent.Length(); }

		bool GetInstanceDrawDistanceMinMax(FVector2f& OutDistanceMinMax) const;
		bool GetInstancingFadeOutParams(FVector2f& OutInstancingFadeOutParams) const;

		/** Instance to world for every instance (for the collision view), built on first use after a change. */
		TConstArrayView<FMatrix> GetInstanceToWorldTransforms() const;

		SIZE_T GetAllocatedSize() const;

	private:
		void WriteBuffers();
		// Previous-frame instance to relative world, as GPU Scene keeps it: relative to where the primitive was then.
		FRenderTransform MakePrevInstanceToPrimitiveRelative(int32 InstanceIndex, const FRenderTransform& PrevPrimitiveToRelativeWorld) const;
		FRenderTransform GetPrevPrimitiveToRelativeWorld(FInstanceSceneDataBuffers::FAccessTag AccessTag) const;

		FInstanceSceneDataBuffers Buffers;
		FRealtimeMeshInstanceRenderData Instances;
		FRealtimeMeshInstanceDrawSettings Settings;
		FMatrix PrimitiveLocalToWorld;
		// The primitive transform previous transforms are relative to: the one the buffers were last written for.
		FMatrix PrevPrimitiveLocalToWorld;

		// Built on first use; parallel dynamic-mesh gathering can ask from several threads at once.
		mutable FCriticalSection InstanceToWorldTransformsLock;
		mutable TArray<FMatrix> InstanceToWorldTransforms;
		mutable bool bInstanceToWorldTransformsValid = false;
	};
}
