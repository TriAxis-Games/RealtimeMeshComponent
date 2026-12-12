---
title: RealtimeMesh Simple
description: "URealtimeMeshSimple, the StreamSet-driven mesh type: create and update buffer sets, read data back, and use it from Blueprint."
---

`URealtimeMeshSimple` is the main RMC mesh type, and the one to use unless another [mesh type](../) clearly fits better.

You build a [StreamSet](../../keyconcepts/streams/) with the [mesh builder](../../keyconcepts/mesh-local-builder/), hand it over, and RMC turns it into GPU buffers, sections, and optionally collision. It exposes RMC's whole feature set: any vertex format you like, automatic sections from poly groups, [LODs](../../component-core/lods/), and the cheapest update paths available.

Header: `Source/RealtimeMeshComponent/Public/RealtimeMeshSimple.h`.

## Getting started

Attach a Simple mesh to the component and keep the pointer:

```cpp
#include "RealtimeMeshSimple.h"
using namespace RealtimeMesh;

URealtimeMeshSimple* RealtimeMesh = Component->InitializeRealtimeMesh<URealtimeMeshSimple>();

// Material slots are addressed by index from your sections.
RealtimeMesh->SetupMaterialSlot(0, "PrimaryMaterial");
```

For the shortest complete example, see `ARealtimeMeshExample_Simple_HelloTriangle` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_HelloTriangle.cpp`).

## Creating a buffer set

A **buffer set** owns a group of shared buffers: positions, tangents, texcoords, triangles, and so on. The **sections** inside it each reference a range of those buffers and carry the material and draw settings.

You address a buffer set with an `FRealtimeMeshBufferSetKey`:

```cpp
// Build the geometry into a StreamSet.
FRealtimeMeshStreamSet StreamSet;
TRealtimeMeshBuilderLocal<uint16, FPackedNormal, FVector2DHalf, 1> Builder(StreamSet);
Builder.EnableTangents();
Builder.EnableTexCoords();
Builder.EnableColors();
// ... add vertices and triangles ...

// Key it into LOD 0 with a name of your choosing.
const FRealtimeMeshBufferSetKey GroupKey = FRealtimeMeshBufferSetKey::Create(0, FName("MyMesh"));

// Hand the StreamSet over.
RealtimeMesh->CreateBufferSet(GroupKey, StreamSet);
```

`CreateBufferSet` returns a `TFuture<ERealtimeMeshProxyUpdateStatus>` that completes once the render thread has caught up. Ignore it for fire-and-forget updates, or chain onto it if you need to know when the mesh is actually on screen.

If the same code runs again later (every frame, or each time your data changes), use `CreateOrUpdateBufferSet` instead. It creates the buffer set the first time and replaces its data after that, keeping the config and sections it already has. See [Updating Mesh Data](../../component-core/updating-mesh-data/).

### Two ways to pass the StreamSet

Both `CreateBufferSet` and `UpdateBufferSet` come in two flavours:

```cpp
// const& : RMC copies your StreamSet. You keep it and can reuse it.
CreateBufferSet(const FRealtimeMeshBufferSetKey&, const FRealtimeMeshStreamSet& MeshData, ...);

// rvalue : RMC takes ownership, no copy. Use MoveTemp when you're done with it.
CreateBufferSet(const FRealtimeMeshBufferSetKey&, FRealtimeMeshStreamSet&& MeshData, ...);
```

If you built the StreamSet purely for this call, use the move version. It skips a full copy of your vertex data, which is significant on large meshes:

```cpp
RealtimeMesh->CreateBufferSet(GroupKey, MoveTemp(StreamSet));
```

There is also a no-data version, `CreateBufferSet(GroupKey, InConfig, bShouldAutoCreateSectionsForPolyGroups)`, which makes an empty buffer set for you to fill in later.

## Sections from poly groups, made for you

If your StreamSet has **poly groups** (you tagged each triangle with a group number through the builder), creating the buffer set makes one section per group automatically. You do not declare sections at all.

Each section draws with the material slot that has the same number as its poly group, so set up one slot per group and you are done:

```cpp
Builder.EnablePolyGroups();
Builder.AddTriangle(V0, V1, V2, /*PolyGroup*/ 0);   // becomes the section for group 0, drawn with slot 0
Builder.AddTriangle(V2, V1, V0, /*PolyGroup*/ 1);   // becomes the section for group 1, drawn with slot 1

RealtimeMesh->SetupMaterialSlot(0, "PrimaryMaterial");
RealtimeMesh->SetupMaterialSlot(1, "SecondaryMaterial");
RealtimeMesh->CreateBufferSet(GroupKey, MoveTemp(StreamSet));
```

The section keys are derived from the buffer set key and the group number (`FRealtimeMeshSectionKey::CreateForPolyGroup(GroupKey, 1)`), so you can find a section afterwards to give it another material slot. See [Materials](../../component-core/materials/).

To turn this off per buffer set, see [Buffer Sets & Sections](../../component-core/sections/#sections-created-for-you).

`ARealtimeMeshExample_Simple_MultipleSections` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_MultipleSections.cpp`) packs several poly group sections into one buffer set, each on its own material slot.

## Updating, reading back, and async builds

Replace the geometry with `UpdateBufferSet` (same two flavours as `CreateBufferSet`), edit values in place with `EditMeshInPlace` and `EditMeshInPlaceRanged` (cheapest on a CPU-writable buffer set: a Dynamic one, or a Static one with `bCPUWritable` set), read data with `ProcessMesh`, and build heavy geometry off the game thread with `DoOnAsyncThread`. The update calls themselves are safe from any thread. All of these are covered in [Updating Mesh Data](../../component-core/updating-mesh-data/).

`HasBufferSet` and `HasSection` tell you whether a key exists, without logging anything when it doesn't. `GetBufferSetConfig` and `UpdateBufferSetConfig` read or change a buffer set's config after it is created.

## Collision, Lumen and Nanite

**Collision.** Add simple shapes with `SetSimpleGeometry`, or flag sections with `bShouldCreateCollision` so their rendered triangles become collision. Sections made for you from poly groups don't create collision until you flag them with `UpdateSectionConfig`. See [Collision](../../component-core/collision/).

**Lumen and Nanite (Pro).** A runtime mesh has no distance field, Lumen cards or Nanite data until you make them. Each is one call on the mesh you already built:

```cpp
#include "RealtimeMeshSDFLibrary.h"     // RealtimeMeshExt
#include "RealtimeMeshNaniteLibrary.h"  // RealtimeMeshNanite

// Distance field and Lumen cards. The key picks the LOD; every visible section in it is covered.
URealtimeMeshSDFLibrary::GenerateAndApplyLumenAsync(RealtimeMesh, GroupKey);

// Nanite, built from the visible sections of LOD 0.
URealtimeMeshNaniteLibrary::GenerateAndApplyNaniteAsync(RealtimeMesh);
```

Both read the geometry as it is when you call them, so call them again after you change the mesh. Both have Blueprint nodes, **Generate And Apply Lumen** and **Generate And Apply Nanite**. See [Lumen Cards](../../rendering/lumen-cards/) and [Runtime Nanite](../../rendering/nanite/).

## Using it from Blueprint

Start with the **Initialize Realtime Mesh Simple** node, passing your `URealtimeMeshComponent`. From there you work with a `URealtimeMeshStreamSet` object, which is the Blueprint-friendly wrapper around the same mesh data. The `ARealtimeMeshActor` helper nodes **Make Stream**, **Make Stream Set**, and **Make Mesh Builder** are how you build geometry in a graph. For boxes, flat grids and spheres, the **Append Box Mesh**, **Append Grid Mesh** and **Append Sphere Mesh** nodes add a whole shape to a stream set in one step (see [Basic Shapes](../../mesh-tools/basic-shapes/)).

The **Create Buffer Set** and **Update Buffer Set** nodes take that stream set object plus an **On Complete** pin, which fires when the update has actually landed. Blueprint has no futures, so this callback is how you find out an update finished.

If the same graph runs more than once (on a timer, or each time your data changes), use **Create Or Update Buffer Set** instead. It creates the buffer set the first time and replaces its data after that, so you don't need to track whether it exists yet.

```cpp
// The C++ signatures behind the Blueprint nodes:
void CreateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey,
                     URealtimeMeshStreamSet* MeshData,
                     const FRealtimeMeshManagedCompletionCallback& OnComplete);

// Generates a fresh unique key for you and returns it:
FRealtimeMeshBufferSetKey CreateBufferSetUnique(const FRealtimeMeshLODKey& LODKey,
                     URealtimeMeshStreamSet* MeshData,
                     const FRealtimeMeshManagedCompletionCallback& OnComplete);

void UpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey,
                     URealtimeMeshStreamSet* MeshData,
                     const FRealtimeMeshManagedCompletionCallback& OnComplete);

// Config is only used when the buffer set is created.
void CreateOrUpdateBufferSet(const FRealtimeMeshBufferSetKey& BufferSetKey,
                     URealtimeMeshStreamSet* MeshData,
                     const FRealtimeMeshBufferSetConfig& Config,
                     const FRealtimeMeshManagedCompletionCallback& OnComplete);
```

`Set Should Auto Create Sections For Poly Groups` and `Should Auto Create Sections For Poly Groups` are exposed too.
