---
title: Materials
description: Material slots on a Realtime Mesh, how a section picks one, and how component level overrides fit in.
---

Materials on a Realtime Mesh work in two layers.

The `URealtimeMesh` object owns a list of **material slots**, each a name plus a material. Every section references one slot by its index. On top of that, because `URealtimeMeshComponent` is a `UMeshComponent`, the standard per-component material override system still applies.

## Material slots on the mesh

A material slot is an `FRealtimeMeshMaterialSlot`: a `SlotName` and a `Material`. Sections do not hold a material directly. They store the *index* of the slot they draw with, in `FRealtimeMeshSectionConfig::MaterialSlot`.

Setting up slots:

```cpp
URealtimeMeshSimple* RealtimeMesh =
    GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();

// Slot index 0, named "PrimaryMaterial", with an optional material asset.
RealtimeMesh->SetupMaterialSlot(0, "PrimaryMaterial", SomeMaterialInterface);
```

`SetupMaterialSlot(int32 MaterialSlot, FName SlotName, UMaterialInterface* InMaterial = nullptr)` creates or replaces the slot at that index. The material is optional, so you can register a named slot and assign the material in the details panel later. A slot name of `None` makes an unnamed slot, which `GetMaterialIndex` won't find.

To size the list directly:

```cpp
RealtimeMesh->SetNumMaterialSlots(3);
```

Growing adds empty, unnamed slots. Shrinking drops the trailing ones. A section pointing at a slot that no longer exists renders with the engine default material.

### Querying slots

The full slot API is available, and all of it is Blueprint callable (see `Public/RealtimeMesh.h`):

```cpp
int32                             Count  = RealtimeMesh->GetNumMaterials();
int32                             Index  = RealtimeMesh->GetMaterialIndex(FName("PrimaryMaterial")); // INDEX_NONE if missing
FName                             Name   = RealtimeMesh->GetMaterialSlotName(0);
bool                              bValid = RealtimeMesh->IsMaterialSlotNameValid(FName("PrimaryMaterial"));
FRealtimeMeshMaterialSlot         Slot   = RealtimeMesh->GetMaterialSlot(0);
UMaterialInterface*               Mat    = RealtimeMesh->GetMaterial(0); // nullptr if the index is invalid
TArray<FName>                     Names  = RealtimeMesh->GetMaterialSlotNames();
TArray<FRealtimeMeshMaterialSlot> Slots  = RealtimeMesh->GetMaterialSlots();
```

`GetMaterialIndex` is what lets you work with names instead of raw numbers. Resolve the name to an index once, then use that index in your section configs.

## How a section picks its material

A section renders with `FRealtimeMeshSectionConfig::MaterialSlot`, an index into the mesh's slot list.

As covered in [Buffer Sets & Sections](../sections/), sections created automatically for poly groups start with their material slot set to their poly group number, so poly group 1 draws with slot 1. You change that with `UpdateSectionConfigKeepCollision`, which leaves the section's collision setting alone:

```cpp
// Draw the section for poly group 1 with material slot 0.
RealtimeMesh->UpdateSectionConfigKeepCollision(
    FRealtimeMeshSectionKey::CreateForPolyGroup(GroupKey, 1),
    FRealtimeMeshSectionConfig(0));
```

So the full path from a triangle to a material is: the section's `MaterialSlot` index, then the mesh's slot at that index, then that slot's `Material`. If the slot is empty or the index is out of range, you get the engine default material.

## Component level overrides

`URealtimeMeshComponent` is a `UMeshComponent`, so Unreal's normal per-component override system works here too. `SetMaterial(index, material)`, inherited from `UPrimitiveComponent`, stores an override on the component, exactly as it does on a static mesh component.

Resolution is layered. The component prefers its own override and falls back to the mesh's slot:

```cpp
// URealtimeMeshComponent::GetMaterial(ElementIndex):
//   1. If the component has an override at ElementIndex, use it.
//   2. Otherwise fall back to the mesh's slot: RealtimeMesh->GetMaterial(ElementIndex).
//   3. Otherwise nullptr.
```

With Pro, a component that draws its mesh through Nanite returns the material's **Nanite override material** instead, when the material has one, as static mesh components do (unless `r.Nanite.MaterialOverrides` is 0). `GetNaniteAuditMaterial(ElementIndex)` gives you the material from steps 1 and 2, before any Nanite override. See [Nanite](../../rendering/nanite/).

`GetNumMaterials()` on the component returns whichever is larger, its own override count or the mesh's slot count, so overrides can extend past the slots the mesh declares. The component also forwards the name lookups (`GetMaterialIndex`, `GetMaterialSlotName`, `GetMaterialSlotNames`, `IsMaterialSlotNameValid`), which is what makes name-based access work through the component and in the details panel.

**In practice:** define your slots and their default materials on the mesh, and save `Component->SetMaterial(...)` for per-instance changes. The classic case is two components sharing one mesh but wanting different materials. An override on one component does not affect the shared mesh or anything else using it.
