// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NaniteSceneProxy.h"
#include "RealtimeMeshCore.h"
#include "Features/IModularFeatures.h"
#include "Mesh/RealtimeMeshNaniteResourcesInterface.h"

class URealtimeMeshComponent;

namespace RealtimeMesh
{
	class FRealtimeMeshInstanceSceneData;

	struct IRealtimeMeshNaniteSceneProxy : public ::Nanite::FSceneProxyBase
	{
		explicit IRealtimeMeshNaniteSceneProxy(const UPrimitiveComponent* Component)
			: ::Nanite::FSceneProxyBase(Component)
		{
		}
	};

	class IRealtimeMeshNaniteSceneProxyManager : public IModuleInterface, public IModularFeature
	{
	public:
		static FName GetModularFeatureName()
		{
			return TEXT("RealtimeMeshNanite");
		}

		static bool IsNaniteSupportAvailable() { return IModularFeatures::Get().IsModularFeatureAvailable(GetModularFeatureName()); }
		static IRealtimeMeshNaniteSceneProxyManager& GetNaniteModule()
		{
			return IModularFeatures::Get().GetModularFeature<IRealtimeMeshNaniteSceneProxyManager>(GetModularFeatureName());
		}
		
		/**
		 * Whether the component gets a Nanite scene proxy. Asked when the scene proxy is created: it may set the
		 * Nanite material usage on the component's materials and log why a material can't draw through Nanite.
		 */
		virtual bool ShouldUseNanite(URealtimeMeshComponent* RealtimeMeshComponent) = 0;

		/**
		 * The same question without side effects (no material usage set, nothing logged), for getters such as
		 * GetMaterial. A material whose Nanite usage isn't set yet counts against Nanite here.
		 */
		virtual bool WouldUseNanite(const URealtimeMeshComponent* RealtimeMeshComponent)
		{
			return ShouldUseNanite(const_cast<URealtimeMeshComponent*>(RealtimeMeshComponent));
		}
		virtual IRealtimeMeshNaniteSceneProxy* CreateNewSceneProxy(URealtimeMeshComponent* Component, const RealtimeMesh::FRealtimeMeshProxyRef& InRealtimeMeshProxy) = 0;

		/** A Nanite proxy drawing the mesh once per instance in InstanceData, or null if it can't be drawn with Nanite. */
		virtual IRealtimeMeshNaniteSceneProxy* CreateNewInstancedSceneProxy(URealtimeMeshComponent* Component, const RealtimeMesh::FRealtimeMeshProxyRef& InRealtimeMeshProxy,
			const TSharedRef<FRealtimeMeshInstanceSceneData>& InstanceData)
		{
			return nullptr;
		}
	};
	
}