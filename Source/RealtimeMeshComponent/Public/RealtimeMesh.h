// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "RealtimeMeshCore.h"
#include "Data/RealtimeMeshData.h"
#include "RealtimeMeshCollisionLibrary.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "Templates/Function.h"
#include "RealtimeMesh.generated.h"


UCLASS(BlueprintType, Blueprintable, ConversionRoot, Abstract, ClassGroup = Rendering, HideCategories = (Object, Activation, Cooking))
class REALTIMEMESHCOMPONENT_API URealtimeMesh : public UObject
{
	GENERATED_UCLASS_BODY()
public:
	DECLARE_EVENT_OneParam(URealtimeMesh, FBoundsChangedEvent, URealtimeMesh*);

	DECLARE_EVENT_TwoParams(URealtimeMesh, FRenderDataChangedEvent, URealtimeMesh*, bool /*bShouldProxyRecreate*/);

	DECLARE_EVENT_TwoParams(URealtimeMesh, FCollisionBodyUpdated, URealtimeMesh*, UBodySetup*);

private:
	FBoundsChangedEvent BoundsChangedEvent;
	FRenderDataChangedEvent RenderDataChangedEvent;
	FCollisionBodyUpdated CollisionBodyUpdatedEvent;

public:
	FBoundsChangedEvent& OnBoundsChanged() { return BoundsChangedEvent; }
	/**
	 * Game thread, after the mesh's render data changed. bShouldProxyRecreate is true when components must recreate
	 * their scene proxies (URealtimeMeshComponent does). False means the scene proxies take the new version
	 * themselves, between frames or at a static mesh regather they ask for, and recreate themselves if that doesn't
	 * happen within a few frames: a listener doesn't have to do anything for them to draw it.
	 */
	FRenderDataChangedEvent& OnRenderDataChanged() { return RenderDataChangedEvent; }
	FCollisionBodyUpdated& OnCollisionBodyUpdated() { return CollisionBodyUpdatedEvent; }

protected:
	void BroadcastBoundsChangedEvent();
	void BroadcastRenderDataChangedEvent(bool bShouldRecreateProxies);
	void BroadcastCollisionBodyUpdatedEvent(UBodySetup* NewBodySetup);

	void DispatchToGameThread(TUniqueFunction<void(URealtimeMesh*)>&& Func);

	// SlotNameLookup is transient; rebuild it from MaterialSlots after loading or duplication.
	void RebuildSlotNameLookup();

	void Initialize(const TSharedRef<RealtimeMesh::FRealtimeMeshContext>& InContext,
	                const RealtimeMesh::FRealtimeMeshRef& InMesh);

protected:
	RealtimeMesh::FRealtimeMeshContextPtr Context;
	RealtimeMesh::FRealtimeMeshPtr MeshRef;

	UPROPERTY()
	TArray<FRealtimeMeshMaterialSlot> MaterialSlots;

	UPROPERTY(Transient)
	TMap<FName, int32> SlotNameLookup;

	UPROPERTY(Transient)
	TObjectPtr<UBodySetup> BodySetup;
	TArray<FRealtimeMeshCollisionMeshCookedUVData> UVData;

	/* Currently applied collision version; older async cooks are ignored. */
	int32 CurrentCollisionVersion;

	/* Shapes the body setup's bodies have before its triangle meshes (the simple shapes, when the engine makes them). */
	int32 CollisionTriangleMeshShapeOffset = 0;
	bool bWarnedAboutShapeCount = false;

public:
	/** The FRealtimeMesh data container backing this object. */
	RealtimeMesh::FRealtimeMeshRef GetMesh() const { return MeshRef.ToSharedRef(); }

	/** GetMesh() static-cast to a concrete FRealtimeMesh subclass. */
	template <typename MeshType>
	TSharedRef<MeshType> GetMeshAs() const { return StaticCastSharedRef<MeshType>(MeshRef.ToSharedRef()); }

	/** The current collision body setup (may be null). */
	UBodySetup* GetBodySetup() const { return BodySetup; }

	/**
	 * Get the UV at a hit location. Requires Support UV From Hit Results in project physics settings.
	 * ElementIndex is the hit's ElementIndex (the shape hit) on a body of this mesh that isn't welded to another;
	 * URealtimeMeshCollisionTools::FindCollisionUVRealtimeMesh also handles welded bodies.
	 *
	 * @return True if a UV was found.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	bool CalcTexCoordAtLocation(const FVector& BodySpaceLocation, int32 ElementIndex, int32 FaceIndex, int32 UVChannel, FVector2D& UV) const;

	/** As CalcTexCoordAtLocation, for the body setup's triangle mesh TriangleMeshIndex (its index in TriMeshGeometries). */
	bool CalcTexCoordAtLocationOnTriangleMesh(const FVector& BodySpaceLocation, int32 TriangleMeshIndex, int32 FaceIndex, int32 UVChannel, FVector2D& UV) const;


	/**
	 * Reset the RealtimeMesh, clearing its geometry, material slots, collision and UV data.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	virtual void Reset();

	/** Get the local-space bounds of the mesh. */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	virtual FBoxSphereBounds GetLocalBounds() const;

	/**
	 * Never called by the plugin, so a Blueprint implementation of it never runs. To build geometry when an
	 * actor is (re)constructed, implement ARealtimeMeshActor::OnGenerateMesh instead.
	 *
	 * @param TargetMesh The RealtimeMesh being generated.
	 */
	UFUNCTION(BlueprintCallable, BlueprintImplementableEvent, Category = "RealtimeMesh|Mesh|Events", meta = (DeprecatedFunction, DeprecationMessage = "Never called by the plugin. Implement OnGenerateMesh on ARealtimeMeshActor instead."))
	void OnGenerateMesh(URealtimeMesh* TargetMesh);


	/**
	 * Add a level of detail to the RealtimeMesh.
	 *
	 * @param Config The configuration for the level of detail.
	 * @return The key for the added level of detail.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	FRealtimeMeshLODKey AddLOD(const FRealtimeMeshLODConfig& Config);

	/**
	 * Updates the configuration for a level of detail in the RealtimeMesh.
	 *
	 * @param LODKey The key of the level of detail to update.
	 * @param Config The updated configuration for the level of detail.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	void UpdateLODConfig(FRealtimeMeshLODKey LODKey, const FRealtimeMeshLODConfig& Config);

	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	void RemoveTrailingLOD();


	/**
	 * Set up a material slot for the Realtime Mesh.
	 *
	 * @param MaterialSlot The slot index for the material.
	 * @param SlotName The name of the material slot. None makes an unnamed slot (not found by GetMaterialIndex).
	 * @param InMaterial The material to be assigned to the slot.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	void SetupMaterialSlot(int32 MaterialSlot, FName SlotName, UMaterialInterface* InMaterial = nullptr);

	/**
	 * Set the number of material slots. Shrinking removes trailing slots and their names; growing adds
	 * unnamed empty slots. Sections that reference a removed slot render with the default material.
	 *
	 * @param NewNumSlots The desired number of material slots.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	void SetNumMaterialSlots(int32 NewNumSlots);

	/**
	 * Get the index of a material slot by its name.
	 *
	 * @param MaterialSlotName The name of the material slot.
	 * @return The index of the material slot. Returns INDEX_NONE if the material slot does not exist.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	int32 GetMaterialIndex(FName MaterialSlotName) const;

	/**
	 * Get the name of the material slot at the specified index.
	 *
	 * @param Index Index of the material slot.
	 * @return The slot name, or None if the index is invalid.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	FName GetMaterialSlotName(int32 Index) const;
	
	/**
	 * Check if the given material slot name is valid.
	 *
	 * @param MaterialSlotName The name of the material slot to check.
	 * @return true if the material slot name is valid, false otherwise.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	bool IsMaterialSlotNameValid(FName MaterialSlotName) const;

	/**
	 * Gets the material slot at the specified index.
	 *
	 * @param SlotIndex The index of the material slot.
	 * @return The material slot at the specified index.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	FRealtimeMeshMaterialSlot GetMaterialSlot(int32 SlotIndex) const;

	/**
	 * Get the number of material slots in the RealtimeMesh.
	 *
	 * @return The number of material slots.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	int32 GetNumMaterials() const;

	/**
	 * Get the names of all material slots in the Realtime Mesh.
	 *
	 * @return An array of FName representing the names of all material slots.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	TArray<FName> GetMaterialSlotNames() const;

	/**
	 * Get the material slots of the Realtime Mesh.
	 *
	 * @return An array of FRealtimeMeshMaterialSlot representing the material slots of the Realtime Mesh.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	TArray<FRealtimeMeshMaterialSlot> GetMaterialSlots() const;

	/**
	 * Get the material at the specified slot index.
	 *
	 * @param SlotIndex The index of the material slot.
	 * @return The material at the specified slot index. Returns nullptr if the slot index is invalid.
	 */
	UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Mesh")
	UMaterialInterface* GetMaterial(int32 SlotIndex) const;

public:
	//	Begin UObject interface
	virtual bool IsSupportedForNetworking() const override { return true; }
	virtual void PostInitProperties() override;
	virtual void BeginDestroy() override;
	virtual void Serialize(FArchive& Ar) override;
	//	End UObject interface

protected:
	virtual void HandleBoundsUpdated();
	virtual void HandleRenderProxyRequiresUpdate();

protected: // Collision

	ERealtimeMeshCollisionUpdateResult ApplyCollisionUpdate(FRealtimeMeshCollisionInfo&& InCollisionData, int32 NewCollisionKey);
	
	friend class FRealtimeMeshDetailsCustomization;
	friend class RealtimeMesh::FRealtimeMesh;
};


