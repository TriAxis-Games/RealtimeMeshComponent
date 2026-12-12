// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#include "Mesh/RealtimeMeshNaniteResourcesInterface.h"

#if RMC_NANITE_AVAILABLE

namespace RealtimeMesh
{
	FRealtimeMeshNaniteRegistration::FRealtimeMeshNaniteRegistration(const FRealtimeMeshNaniteRegistration& Other)
	{
		check(!Other.IsRegistered());
	}

	void FRealtimeMeshNaniteRegistration::Init(const FRealtimeMeshNaniteEngineResources& Resources, const UObject* OwningMesh, bool bHasValidData,
		bool bHasHierarchyNodes, TFunctionRef<void()> Register)
	{
		check(IsValid(OwningMesh));
		if (IsRegistered())
		{
			return;
		}

		if (!bHasValidData)
		{
			UE_LOG(LogRealtimeMesh, Warning, TEXT("Attempting to initialize Nanite resources with invalid data for mesh: %s"),
				*OwningMesh->GetName());
			return;
		}

		if (!bHasHierarchyNodes)
		{
			UE_LOG(LogRealtimeMesh, Warning, TEXT("Missing hierarchy nodes for Nanite mesh: %s"),
				*OwningMesh->GetName());
			return;
		}

		if (Resources.NumClusters == 0)
		{
			UE_LOG(LogRealtimeMesh, Warning, TEXT("Nanite mesh has 0 clusters for mesh: %s - this may cause render issues"),
				*OwningMesh->GetName());
		}

		Register();
		bIsInitialized.store(true, std::memory_order_relaxed);
#if !UE_BUILD_SHIPPING
		AuditOwnerName = OwningMesh->GetName();
#endif
		// One line per streaming-manager Add; with instance sharing this should fire once per Nanite data
		// change, not per proxy recreate. RuntimeResourceID isn't logged: it's assigned later on the render thread.
		UE_LOG(LogRealtimeMesh, Verbose, TEXT("Nanite InitResources (register) for mesh: %s"),
			*OwningMesh->GetName());
	}

	bool FRealtimeMeshNaniteRegistration::Release(const FRealtimeMeshNaniteEngineResources& Resources, TFunctionRef<bool()> Unregister)
	{
		if (!IsRegistered())
		{
			return false;
		}
#if !UE_BUILD_SHIPPING
		const uint32 DiagRuntimeResourceID = Resources.RuntimeResourceID;
#endif
		const bool bResult = Unregister();
		bIsInitialized.store(false, std::memory_order_relaxed);
		// One line per streaming-manager Remove (the last shared reference dropped).
#if !UE_BUILD_SHIPPING
		UE_LOG(LogRealtimeMesh, Verbose, TEXT("Nanite ReleaseResources (unregister) for mesh: %s [RuntimeResourceID=%u]"),
			*AuditOwnerName, DiagRuntimeResourceID);
#else
		(void)Resources;
		UE_LOG(LogRealtimeMesh, Verbose, TEXT("Nanite ReleaseResources (unregister)"));
#endif
		return bResult;
	}

	void FRealtimeMeshNaniteRegistration::ClearRuntimeState(FRealtimeMeshNaniteEngineResources& Resources) const
	{
		if (!ensure(!IsRegistered()))
		{
			return;
		}

		static const ::Nanite::FResources NullResources;
		Resources.RuntimeResourceID = NullResources.RuntimeResourceID;
		Resources.HierarchyOffset = NullResources.HierarchyOffset;
		Resources.RootPageIndex = NullResources.RootPageIndex;
#if RMC_ENGINE_NANITE_HAS_IMPOSTER_INDEX
		Resources.ImposterIndex = NullResources.ImposterIndex;
#endif
		Resources.NumHierarchyNodes = NullResources.NumHierarchyNodes;
		Resources.NumResidentClusters = NullResources.NumResidentClusters;
		Resources.PersistentHash = NullResources.PersistentHash;
#if RMC_ENGINE_NANITE_HAS_ASSEMBLIES
		Resources.AssemblyTransformOffset = NullResources.AssemblyTransformOffset;
		Resources.NumHierarchyDwords = NullResources.NumHierarchyDwords;
#endif
#if RMC_ENGINE_NANITE_HAS_ASSEMBLY_TRANSFORM_COUNT
		// RMC meshes carry no assembly transforms, so the default 0 is correct.
		Resources.NumAssemblyTransforms = NullResources.NumAssemblyTransforms;
#endif
#if RMC_ENGINE_ABOVE_5_9
		// Kept by the streaming manager while registered, as NumResidentClusters is.
		Resources.MaxRayTracingCutClusters = NullResources.MaxRayTracingCutClusters;
#endif
#if WITH_EDITOR
		// Set from the owner by the engine's InitResources.
		Resources.ResourceName = FString();
#endif
	}
}

#endif // RMC_NANITE_AVAILABLE
