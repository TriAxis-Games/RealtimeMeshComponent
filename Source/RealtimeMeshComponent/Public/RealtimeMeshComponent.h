// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "RealtimeMesh.h"
#include "Components/MeshComponent.h"
#include "RealtimeMeshComponent.generated.h"


/**
*	Component that allows you to specify custom triangle mesh geometry for rendering and collision.
*/
UCLASS(ClassGroup=(Rendering, Common), HideCategories=(Object, Activation, "Components|Activation"), ShowCategories=(Mobility), Meta = (BlueprintSpawnableComponent))
class REALTIMEMESHCOMPONENT_API URealtimeMeshComponent : public UMeshComponent
{
	GENERATED_BODY()

private:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, ReplicatedUsing = OnRep_RealtimeMesh, Category = RealtimeMesh, Meta = (AllowPrivateAccess = "true", DisplayName = "RealtimeMesh"))
	TObjectPtr<URealtimeMesh> RealtimeMesh;

	/**
	 * Experimental: replicate this component's managed mesh (Simple, Procedural or Dynamic) from the server
	 * to clients. Needs RMC Pro's experimental mesh replication and the UnrealNet plugin, and does nothing
	 * without them. Set it on both the server's and the clients' copies (it doesn't replicate), on an owner
	 * that replicates.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "RealtimeMesh|Replication", Meta = (AllowPrivateAccess = "true"))
	bool bReplicateMeshData = false;

public:
	DECLARE_MULTICAST_DELEGATE_TwoParams(FRealtimeMeshComponentSyncCandidateEvent, URealtimeMeshComponent*, bool /*bCandidate*/);

	/**
	 * Fires when a component may have become (bCandidate=true) or stopped being (false) a mesh-sync
	 * candidate (register/unregister, mesh change, SetReplicateMeshData). Game thread only.
	 */
	static FRealtimeMeshComponentSyncCandidateEvent& OnMeshSyncCandidateChanged();

	/** Whether Replicate Mesh Data (experimental, needs RMC Pro's mesh replication and UnrealNet) is on. */
	UFUNCTION(BlueprintCallable, Category = "Components|RealtimeMeshComponent")
	bool ShouldReplicateMeshData() const { return bReplicateMeshData; }

	/** Turns Replicate Mesh Data (experimental, needs RMC Pro's mesh replication and UnrealNet) on or off. */
	UFUNCTION(BlueprintCallable, Category = "Components|RealtimeMeshComponent")
	void SetReplicateMeshData(bool bNewReplicateMeshData);

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "RealtimeMesh")
	bool KeepMomentumOnCollisionUpdate = false;

	/**
	 * Refresh navigation for this component on each collision update. Disable for frequently updated
	 * collision to avoid constant navmesh rebuilds. Always skipped if the component can't affect navigation.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "RealtimeMesh")
	bool bUpdateNavigationOnCollisionUpdate = true;

private:
	FDelegateHandle BoundsChangedHandle;
	FDelegateHandle RenderDataChangedHandle;
	FDelegateHandle CollisionBodyUpdatedHandle;

	// The mesh the handles above are bound to, which replication or serialization can leave different from RealtimeMesh.
	TWeakObjectPtr<URealtimeMesh> BoundMesh;

	// Cached mesh-space bounds so per-frame CalcBounds avoids the mesh read lock. Invalidated on
	// mesh swap and on bounds/render-data change.
	mutable FBoxSphereBounds CachedLocalBounds = FBoxSphereBounds(FSphere(FVector::ZeroVector, 1));
	mutable bool bCachedLocalBoundsValid = false;

	// Whether the scene proxy may hold collision view shapes, so a collision update with none to draw sends nothing.
	bool bCollisionViewMayHaveShapes = false;

	// Whether the transform the scene proxy was created with mirrors (a negative determinant).
	bool bSceneProxyMirrored = false;

	// False, with an error logged, when MeshClass is set but isn't a RequiredClass.
	bool CheckMeshClassIsA(UClass* MeshClass, UClass* RequiredClass) const;

public:

	URealtimeMeshComponent();

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Component")
	void SetRealtimeMesh(URealtimeMesh* NewMesh);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Component", meta=(DeterminesOutputType="MeshClass"))
	URealtimeMesh* InitializeRealtimeMesh(UPARAM(meta = (AllowAbstract = "false")) TSubclassOf<URealtimeMesh> MeshClass);

	/** Typed InitializeRealtimeMesh. Returns null, and keeps the current mesh, if MeshClass is null, abstract or not a MeshType. */
	template <typename MeshType>
	MeshType* InitializeRealtimeMesh(TSubclassOf<URealtimeMesh> MeshClass = MeshType::StaticClass())
	{
		if (!CheckMeshClassIsA(MeshClass, MeshType::StaticClass()))
		{
			return nullptr;
		}
		return Cast<MeshType>(InitializeRealtimeMesh(MeshClass));
	}

	/** Returns the RealtimeMesh associated with this component, or nullptr if none is set. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Component")
	URealtimeMesh* GetRealtimeMesh() const
	{
		if (IsValid(RealtimeMesh))
		{
			return RealtimeMesh;
		}
		return nullptr;
	}

	/** The RealtimeMesh as RealtimeMeshType, or nullptr if none is set. Asserts if it is another type; see TryGetRealtimeMeshAs. */
	template<typename RealtimeMeshType>
	RealtimeMeshType* GetRealtimeMeshAs() const
	{
		if (IsValid(RealtimeMesh))
		{
			return CastChecked<RealtimeMeshType>(RealtimeMesh);
		}
		return nullptr;
	}

	/** The RealtimeMesh as RealtimeMeshType, or nullptr if none is set or it is another type. */
	template<typename RealtimeMeshType>
	RealtimeMeshType* TryGetRealtimeMeshAs() const { return Cast<RealtimeMeshType>(GetRealtimeMesh()); }

	UFUNCTION()
	void OnRep_RealtimeMesh(class URealtimeMesh *OldRealtimeMesh);

public:
	void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override
	{
		// No per-asset texture-streaming info yet; this would need to come from the mesh's materials.
		return Super::GetStreamingRenderAssetInfo(LevelContext, OutStreamingRenderAssets);
	}

	virtual void OnRegister() override;
	virtual void OnUnregister() override;


	//~ Begin USceneComponent Interface.
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

	virtual bool IsSupportedForNetworking() const override
	{
		return true;
	}

	//~ End USceneComponent Interface.

	//~ Begin UPrimitiveComponent Interface.
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual class UBodySetup* GetBodySetup() override;
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual void SendRenderTransform_Concurrent() override;
	//~ End UPrimitiveComponent Interface.
public:
	//~ Begin UMeshComponent Interface
	virtual int32 GetMaterialIndex(FName MaterialSlotName) const override;
	virtual FName GetMaterialSlotName(uint32 Index) const;
	virtual TArray<FName> GetMaterialSlotNames() const override;
	virtual bool IsMaterialSlotNameValid(FName MaterialSlotName) const override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;
	/** True when the component draws through Nanite and r.Nanite.MaterialOverrides is on; it then draws with its materials' Nanite overrides. */
	virtual bool UseNaniteOverrideMaterials() const override;
	/** A slot's material before any Nanite override: the component's override material, else the mesh's. */
	UMaterialInterface* GetNaniteAuditMaterial(int32 ElementIndex) const;
	/** GetNaniteAuditMaterial for each of the GetNumMaterials slots, reading the mesh's slots once. */
	void GetNaniteAuditMaterials(TArray<UMaterialInterface*>& OutMaterials) const;
	/**
	 * Whether a Nanite scene proxy of this component would be in hardware ray tracing: the mesh has Nanite data and
	 * regular LODs with ray tracing geometry, ray tracing is allowed and the engine's Nanite ray tracing is off
	 * (r.RayTracing.Nanite.Mode 0). The regular LODs are then ray traced with the slot materials (before Nanite overrides).
	 */
	bool RayTracesThroughNaniteProxy() const;
	//~ End UMeshComponent Interface

	//~ Begin UPrimitiveComponent Interface
	virtual int32 GetNumMaterials() const override;
	virtual UMaterialInterface* GetMaterial(int32 ElementIndex) const override;
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) override;
	//~ End UPrimitiveComponent Interface

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	/** Game thread, after the mesh's local bounds changed and this component's bounds were updated. */
	virtual void OnMeshBoundsChanged() { }

private:
	virtual void BindToEvents(URealtimeMesh* RealtimeMesh);
	virtual void UnbindFromEvents(URealtimeMesh* RealtimeMesh);

	virtual void HandleBoundsUpdated(URealtimeMesh* IncomingMesh);
	virtual void HandleMeshRenderingDataChanged(URealtimeMesh* IncomingMesh, bool bShouldProxyRecreate);
	virtual void HandleCollisionBodyUpdated(URealtimeMesh* RealtimeMesh, UBodySetup* BodySetup);

	virtual void UpdateCollision();

	// Sends the body's simple shapes to the live scene proxy for the collision view (non-shipping builds).
	void UpdateCollisionView(const UBodySetup* BodySetup);

	friend class FRealtimeMeshDetailsCustomization;
};
