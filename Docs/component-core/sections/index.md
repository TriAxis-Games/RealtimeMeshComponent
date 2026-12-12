---
title: Buffer Sets & Sections
description: Creating and configuring buffer sets and sections. Keys, draw types, stream ranges, automatic sections per poly group, and visibility.
---

Inside each LOD, geometry lives in two levels. **Buffer sets** own the vertex and index data. **Sections** draw a slice of that data with a particular material and set of render settings.

This page covers how you address them, how you configure them, and the automatic section behaviour that most meshes rely on. For where they sit in the bigger picture, see [Structure](../structure/).

Everything here is shown against `URealtimeMeshSimple`, but the same keys and config types work on the other Managed meshes.

## Keys: how you refer to things

Buffer sets and sections are addressed by value-type keys, which are cheap to copy and safe to hold on to. Every key is scoped to a LOD.

`FRealtimeMeshBufferSetKey` identifies a buffer set:

```cpp
const FRealtimeMeshLODKey LODKey(0);

// By name. This is the form used throughout the examples.
FRealtimeMeshBufferSetKey GroupA = FRealtimeMeshBufferSetKey::Create(LODKey, FName("Floor"));

// By explicit slot index, much like a static mesh material slot.
FRealtimeMeshBufferSetKey GroupB = FRealtimeMeshBufferSetKey::Create(LODKey, 0, FName("Terrain"));

// A unique one, when you don't care what it's called.
FRealtimeMeshBufferSetKey GroupC = FRealtimeMeshBufferSetKey::CreateUnique(LODKey);
```

A key's identity is the LOD index and slot index together. The name is friendly metadata and does **not** affect equality. The name-based version works out a stable slot index from the name, so both spellings can address the same buffer set.

`CreateUnique` never returns the same key twice while the game runs. A key saved with a mesh in an earlier run can come up again, though rarely. On a mesh you loaded, let `CreateBufferSetUnique` (below) pick the key instead, since it skips keys the mesh already has.

`FRealtimeMeshSectionKey` identifies a section inside a buffer set:

```cpp
// The key for the automatically created section of poly group N. You'll use this one most.
FRealtimeMeshSectionKey PolyGroup0 = FRealtimeMeshSectionKey::CreateForPolyGroup(GroupKey, 0);

// Or address a section by name, or ask for a unique one.
FRealtimeMeshSectionKey Named  = FRealtimeMeshSectionKey::Create(GroupKey, FName("Visible"));
FRealtimeMeshSectionKey Unique = FRealtimeMeshSectionKey::CreateUnique(GroupKey);
```

`CreateForPolyGroup` is the important one, because automatically created sections use exactly these keys. That is how you reach in afterwards and reconfigure them.

## Creating a buffer set

On `URealtimeMeshSimple` you create a buffer set and hand it geometry as a `FRealtimeMeshStreamSet`:

```cpp
FRealtimeMeshStreamSet StreamSet;
// ...build the mesh into StreamSet with a builder (see Key Concepts)...

const FRealtimeMeshBufferSetKey GroupKey =
    FRealtimeMeshBufferSetKey::Create(FRealtimeMeshLODKey(0), FName("Box"));

RealtimeMesh->CreateBufferSet(GroupKey, StreamSet);
```

`CreateBufferSet` has versions that take the stream set by const reference or by rvalue (use `MoveTemp(StreamSet)` when you are finished with it), plus a config argument and a `bShouldAutoCreateSectionsForPolyGroups` flag that defaults to `true`. See `Public/RealtimeMeshSimple.h`.

`CreateBufferSetUnique(LODKey, MoveTemp(StreamSet))` creates a buffer set under a new unique key and returns the key, in C++ and Blueprint.

Watch out: calling `CreateBufferSet` again with a key that already exists starts that buffer set over. It takes the config you pass (the default one if you pass none) and loses its sections. The automatic sections are made again from the new data, but sections you created or reconfigured by hand are gone. To replace only the data, use `UpdateBufferSet`, or `CreateOrUpdateBufferSet`, which creates the buffer set the first time and updates it after that (see [Updating Mesh Data](../updating-mesh-data/#full-rebuild-updatebufferset)).


## Buffer set config

`FRealtimeMeshBufferSetConfig` (in `Public/Core/RealtimeMeshBufferSetConfig.h`) controls how the buffers are allocated and updated:

```cpp
struct FRealtimeMeshBufferSetConfig
{
    ERealtimeMeshSectionDrawType DrawType;  // Static (default) or Dynamic
    bool bComputeWritable;                  // default false
    bool bGenerateRayTracingGeometry;       // default true
    bool bCPUWritable;                      // default false
};
```

- **`Static`** is cheaper to render, but changing the geometry makes the renderer rebuild its cached draw data for every component using this mesh, and the change can take a frame longer to show. Right for geometry that rarely or never changes after you build it.
- **`Dynamic`** costs slightly more per frame, but changes show from the next frame without that rebuild, and the buffers can be updated in place. Choose this for anything you animate or edit often. It is also what makes the in-place fast paths available, covered in [Updating Mesh Data](../updating-mesh-data/).

If you are not sure, start with Static.

**`bComputeWritable`** allocates the GPU buffers so a compute shader can write into them, independent of `DrawType`. See [Compute Providers](../../advanced/compute-providers/).

**`bGenerateRayTracingGeometry`** only matters when hardware ray tracing is on. By default every buffer set keeps its own ray tracing copy of the geometry (a BLAS) in GPU memory, even if nothing shows it in ray tracing. Set it to `false` for meshes that never need to appear in ray traced reflections, shadows or lighting, and that memory is freed.

Ray tracing gets a Realtime Mesh in one of two ways. Either the renderer caches the mesh, the way it caches an engine static mesh, and the mesh costs almost nothing per frame. Or the mesh is handed to ray tracing again every frame. RMC reuses what it hands over until the mesh or its transform changes, but the renderer still processes it every frame, which costs the render thread a little for every buffer set and section with ray tracing geometry. Measured on a desktop with an RTX 3080, a thousand sections handed over every frame cost about one and a half milliseconds per frame on UE 5.8 and about twelve on UE 5.5, where the engine's own work for each section is much higher.

A mesh on a Realtime Mesh Component is cached when all of these are true:

* Every LOD that draws has exactly one buffer set with ray tracing geometry, and that buffer set is Static, not CPU-writable and not compute-writable.
* The LODs that draw start at LOD 0 and have no gaps. A hidden LOD 0, or a LOD without ray tracing geometry between two that have it, means the mesh is not cached.
* On UE 5.5 and 5.6 only: no hidden or shadow-only section sits between two visible sections of that buffer set, and no other Static buffer set in the LOD draws sections on screen.
* `r.RealtimeMesh.RayTracing.Static` is on (it is by default).

Every other mesh is handed over every frame. That includes meshes with Dynamic, CPU-writable or compute-writable buffer sets, meshes with several ray traced buffer sets in one LOD, and every instanced component. Even when a mesh is cached, UE 5.5 still does a little work every frame for each of its sections, as it does for engine static meshes, so one buffer set with thousands of sections stays expensive there.

A cached mesh stays cached when you replace its geometry. The renderer can only take the new geometry by recreating the component's render state, but that measured about the same per edit as updating a mesh that is handed over every frame, so meshes you edit often lose nothing by being cached. If recreating your components costs more in your project, set `r.RealtimeMesh.RayTracing.StaticSettleFrames` to a number of frames: a mesh whose geometry was replaced is then handed over every frame until its geometry has stayed the same that long. Changing a section's material or whether it casts shadows doesn't replace the geometry and doesn't recreate anything. Hiding or showing a section does replace it, since its triangles leave or join the ray tracing geometry. On a mesh with several LODs, replacing the geometry of one LOD keeps the mesh on the every frame path until each of its LODs has been rebuilt since, in one update or in several.

On a scene with thousands of Realtime Mesh sections that can't be cached, turning `bGenerateRayTracingGeometry` off where ray tracing doesn't need the mesh saves frame time as well as memory. The console variable `r.RayTracing.Geometry.RealtimeMeshes 0` leaves every Realtime Mesh out of ray tracing.

**`bCPUWritable`** lets a Static buffer set take in-place updates too. Its GPU buffers are then allocated so the CPU can overwrite them, as a Dynamic buffer set's always are, and an in-place edit writes into the existing buffers. Because the buffers stay the same, the renderer keeps its cached draw data: a mesh whose vertices you animate gets the cheaper Static drawing without rebuilding that data on every edit. One exception: on a mesh with Lumen cards, Static buffer sets still take changes as full updates, because Lumen only updates what it captured of them when the mesh is added to the scene again.

To make a buffer set updatable in place, pass a Dynamic config when you create it:

```cpp
RealtimeMesh->CreateBufferSet(
    GroupKey, StreamSet,
    FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Dynamic));
```

or a Static config with `bCPUWritable` set:

```cpp
RealtimeMesh->CreateBufferSet(
    GroupKey, StreamSet,
    FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Static, false, true, /*bCPUWritable*/ true));
```

See `ARealtimeMeshExample_Simple_FastUpdate` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_FastUpdate.cpp`).

To change the config of a buffer set that already exists, call `UpdateBufferSetConfig` (also available in Blueprint). `GetBufferSetConfig` reads it back. Changing the draw type makes the renderer rebuild its cached draw data, so don't toggle it every frame.

```cpp
RealtimeMesh->UpdateBufferSetConfig(GroupKey,
    FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Static, false, /*bGenerateRayTracingGeometry*/ false));
```

## Sections created for you

By default (`bShouldAutoCreateSectionsForPolyGroups == true`) you do not create sections by hand at all.

When you create or update a buffer set, RMC looks at the poly group stream in your `StreamSet` and makes one section per group, keyed with `FRealtimeMeshSectionKey::CreateForPolyGroup(GroupKey, PolyGroupIndex)`. If there is no poly group stream, you get a single section covering everything.

Each of those sections starts with its material slot set to its own poly group number: poly group 0 draws with slot 0, poly group 1 with slot 1, and so on. A buffer set with no poly group stream has one section, which draws with slot 0. Most meshes need nothing more. To give a section another slot, or other settings, reconfigure it:

```cpp
const FRealtimeMeshBufferSetKey GroupKey =
    FRealtimeMeshBufferSetKey::Create(0, FName("Box"));
RealtimeMesh->CreateBufferSet(GroupKey, MoveTemp(StreamSet));

// Reach the auto-created section for poly group 1 and draw it with material slot 0.
RealtimeMesh->UpdateSectionConfigKeepCollision(
    FRealtimeMeshSectionKey::CreateForPolyGroup(GroupKey, 1),
    FRealtimeMeshSectionConfig(0));   // material slot 0
```

`ARealtimeMeshExample_Simple_Collision` reaches its section with the same key, and turns on its collision with `UpdateSectionConfig` (see [below](#creating-and-updating-sections-by-hand)).

You can turn the behaviour off per buffer set:

```cpp
RealtimeMesh->SetShouldAutoCreateSectionsForPolyGroups(GroupKey, false);
bool bAuto = RealtimeMesh->ShouldAutoCreateSectionsForPolyGroups(GroupKey);
```

With it off, you create sections yourself using the API below.

## Section config

`FRealtimeMeshSectionConfig` (in `Public/Core/RealtimeMeshSectionConfig.h`) is the per-section render configuration:

```cpp
struct FRealtimeMeshSectionConfig
{
    int32 MaterialSlot;          // which material slot to draw with (default 0)
    bool  bIsVisible;            // default true
    bool  bCastsShadow;          // default true
    bool  bIsMainPassRenderable; // advanced, default true
    bool  bForceOpaque;          // advanced, default false
};
```

`MaterialSlot` picks which of the mesh's material slots this section renders with. See [Materials](../materials/). The constructor takes the slot index, so `FRealtimeMeshSectionConfig(2)` gives you a visible, shadow casting section on slot 2.

### Creating and updating sections by hand

On any Managed mesh (Simple, Procedural, or Dynamic) you can create a section explicitly against a stream range and config:

```cpp
RealtimeMesh->CreateSection(
    SectionKey,
    FRealtimeMeshSectionConfig(0),
    StreamRange,
    /*bShouldCreateCollision=*/ false);

RealtimeMesh->UpdateSectionConfig(SectionKey, FRealtimeMeshSectionConfig(1), /*bShouldCreateCollision=*/ false);
RealtimeMesh->UpdateSectionRange(SectionKey, NewStreamRange);
```

`bShouldCreateCollision` marks this section's triangles for inclusion in per-triangle collision. Only sections in LOD 0 make collision. See [Collision](../collision/).

Watch out: `UpdateSectionConfig` always sets the collision flag too, and it defaults to `false`. So calling it with just a key and a config (to change the material slot, say) turns off collision on a section that had it. When you only want to change the config, use `UpdateSectionConfigKeepCollision`, which leaves the collision flag alone:

```cpp
// Change the material slot; the section keeps colliding if it did before.
RealtimeMesh->UpdateSectionConfigKeepCollision(SectionKey, FRealtimeMeshSectionConfig(1));
```

Use `UpdateSectionConfig` when you want to set both at once.

### Stream ranges

A section draws part of its buffer set, described by `FRealtimeMeshStreamRange`: a `Vertices` range and an `Indices` range, both `FInt32Range`.

Sections created for you get the full range. You only set one explicitly when you want a section to draw a *subset*, such as a shadow-only section over part of the index buffer. `UpdateSectionRange` changes it later.

## Visibility and shadows

You can flip visibility and shadow casting without rebuilding the whole config. These return a `TFuture<ERealtimeMeshProxyUpdateStatus>`, and there are Blueprint versions that take a completion callback instead:

```cpp
RealtimeMesh->SetSectionVisibility(SectionKey, false);
RealtimeMesh->SetSectionCastShadow(SectionKey, true);

bool bVisible = RealtimeMesh->IsSectionVisible(SectionKey);
bool bShadow  = RealtimeMesh->IsSectionCastingShadow(SectionKey);
FRealtimeMeshSectionConfig Config = RealtimeMesh->GetSectionConfig(SectionKey);
```

[Updating Mesh Data](../updating-mesh-data/) explains what that `TFuture` is for.

Each section's settings apply to that section alone, also when it shares a buffer set with others: a section with `bCastsShadow` off casts no shadow while its neighbors do, and a section with `bIsMainPassRenderable` off (a shadow-only section) is not drawn on screen but still casts its shadow. One limit: hardware ray tracing has no way to show a part of a mesh in shadows only, so shadow-only sections are left out of ray tracing and cast no ray traced shadows. Hidden and shadow-only sections can sit anywhere in the index buffer; the sections around them keep their ray tracing geometry. Visible sections whose index ranges overlap are left out of ray tracing, with a warning in the log.

## Listing and removing

```cpp
TArray<FRealtimeMeshBufferSetKey> BufferSets = RealtimeMesh->GetBufferSets(FRealtimeMeshLODKey(0));
TArray<FRealtimeMeshSectionKey>   Sections   = RealtimeMesh->GetSectionsInBufferSet(GroupKey);

bool bHasBufferSet = RealtimeMesh->HasBufferSet(GroupKey);
bool bHasSection   = RealtimeMesh->HasSection(SectionKey);

RealtimeMesh->RemoveSection(SectionKey);     // returns a TFuture, callback version also available
RealtimeMesh->RemoveBufferSet(GroupKey);     // removes the buffer set and its streams
```

`HasBufferSet` and `HasSection` answer false for a key that isn't there, including one in a LOD the mesh doesn't have, without logging anything. To create a buffer set the first time and update it after that, you don't need to check yourself: `CreateOrUpdateBufferSet` on a Simple mesh does both, as `ARealtimeMeshExample_Simple_DynamicUpdate` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_DynamicUpdate.cpp`) shows. See [Updating Mesh Data](../updating-mesh-data/#full-rebuild-updatebufferset).
