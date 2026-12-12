// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"

class FRDGBuilder;
class FSceneInterface;
class FPrimitiveSceneProxy;

namespace RealtimeMesh
{
	class FRealtimeMeshContext;

	// Per-frame info handed to pre-render hooks (for animated / time-based GPU work).
	struct FRealtimeMeshRenderFrameInfo
	{
		float TimeSeconds = 0.0f;
		float DeltaSeconds = 0.0f;
		// View.Family->FrameNumber. A scene capture's is its scene's own count: it repeats across scenes and
		// doesn't advance in a world that only renders captures.
		uint32 FrameNumber = 0;
		// View.Family->FrameCounter. Must match ResolvedView.FrameCounter or the prev-position
		// (motion vector) uniform buffer stamped with it is ignored.
		uint32 FrameCounter = 0;
		// The scene the view family renders.
		const FSceneInterface* Scene = nullptr;
	};

	DECLARE_MULTICAST_DELEGATE_TwoParams(FRealtimeMeshPreRenderFrame, FRDGBuilder&, const FRealtimeMeshRenderFrameInfo&);

	/**
	 * Render-thread hook broadcast inside each frame's RDG graph before the base pass, for recording
	 * passes that generate or mutate mesh streams on the GPU.
	 *
	 * Add/Remove only on the render thread (enqueue a render command). Fires once per view family
	 * per world, so hooks that must run once per frame should guard on FrameCounter.
	 */
	REALTIMEMESHCOMPONENT_API FRealtimeMeshPreRenderFrame& OnRealtimeMeshPreRenderFrame();

	/**
	 * Render thread. Calls Func for every regular scene proxy that draws the mesh with this context and is in a scene
	 * (Nanite scene proxies aren't included). Func mustn't publish or create scene proxies.
	 */
	REALTIMEMESHCOMPONENT_API void ForEachRealtimeMeshSceneProxy_RenderThread(const FRealtimeMeshContext& Context, TFunctionRef<void(const FPrimitiveSceneProxy& SceneProxy)> Func);
}
