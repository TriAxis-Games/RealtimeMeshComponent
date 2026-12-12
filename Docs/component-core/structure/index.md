---
title: Structure
description: The Realtime Mesh object model, from the actor in your level down to the render thread proxies that own the GPU buffers.
---

This page walks the Realtime Mesh object model top to bottom. The rest of this section builds on it.

## ARealtimeMeshActor

`ARealtimeMeshActor` is the Realtime Mesh equivalent of `AStaticMeshActor`. It owns a single `URealtimeMeshComponent` as its root and controls when the mesh rebuilds in the editor. You can skip it and add `URealtimeMeshComponent`s to your own actor instead (see `ARealtimeMeshExample_Simple_ComponentSetup`).

Members (see `Public/RealtimeMeshActor.h`):

- `GetRealtimeMeshComponent()` gets you the component it owns.
- `bDeferGeneration` moves mesh generation out of the construction script and into the `OnGenerateMesh` event. Construction then only asks for a rebuild, and `OnGenerateMesh` runs once on the next frame, however many times construction ran. That matters because the editor reruns construction a lot: when the actor is placed, after every property change and undo, when a drag ends and, in a Blueprint with *Run Construction Script on Drag* on (the default), on every mouse move during a drag. It works in the editor, in Play In Editor and in packaged games, also while the game is paused. The catch: the mesh doesn't exist until that next frame, so an actor spawned during play builds it after its `BeginPlay`. If `BeginPlay` or `Tick` needs the mesh, build it in `OnConstruction`. A rebuild asked for from inside `OnGenerateMesh` runs on the next frame, so an `OnGenerateMesh` that always asks for another one rebuilds the mesh every frame.
- `bFrozen` holds deferred rebuilds back: `OnGenerateMesh` isn't called while it is on, and runs once when you turn it off if a rebuild was asked for meanwhile. From C++, turn it off with `SetFrozen(false)` (setting it in Blueprint or the Details panel does the same); assigning `bFrozen = false` directly leaves the waiting rebuild until the next construction. You can still change the mesh by calling functions directly.
- `bResetOnRebuild` (on by default) clears the component's mesh before each `OnGenerateMesh`, so build a new one there with `InitializeRealtimeMesh`.
- `MakeStream`, `MakeStreamSet`, and `MakeMeshBuilder` are Blueprint helpers for building geometry without C++.

## URealtimeMeshComponent

`URealtimeMeshComponent` is a `UMeshComponent`, like `UStaticMeshComponent`, so transforms, materials, collision responses, and visibility work as usual. It holds no geometry itself, only a pointer to a `URealtimeMesh` that it forwards rendering, bounds, and collision to:

```cpp
// Create and attach a mesh in one call. The templated version casts the result for you.
URealtimeMeshSimple* RealtimeMesh =
    GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
```

Key members (see `Public/RealtimeMeshComponent.h`):

- `InitializeRealtimeMesh(TSubclassOf<URealtimeMesh>)` and `InitializeRealtimeMesh<MeshType>()` create a new mesh of that class, owned by the component.
- `SetRealtimeMesh(URealtimeMesh*)` assigns an existing mesh. This is how you **share** one mesh between components.
- `GetRealtimeMesh()` gets it back. `TryGetRealtimeMeshAs<T>()` gets it as a particular mesh type, or `nullptr` if there is no mesh or it is another type; `GetRealtimeMeshAs<T>()` asserts on another type instead.
- `KeepMomentumOnCollisionUpdate` and `bUpdateNavigationOnCollisionUpdate` control collision update behaviour, covered in [Collision](../collision/).

Actor replication is opt-in: set `bReplicates` on the actor if you need it. Replicating the actor doesn't send its mesh data to clients. In Pro, the experimental [Mesh Replication](../../advanced/mesh-replication/) does that.

## URealtimeMesh

`URealtimeMesh` holds your mesh. It owns the material slots, the collision body, and the LOD API, and can be **shared** by several components so many instances render the same geometry without duplicating it.

`URealtimeMesh` is abstract, so you always work with one of the concrete classes:

```
URealtimeMesh                        (abstract base)
└── URealtimeMeshManaged             (abstract, "we handle the data lifecycle for you")
    ├── URealtimeMeshSimple          (core module)
    ├── URealtimeMeshProcedural      (core module)
    └── URealtimeMeshDynamic         (RealtimeMeshExt module, Pro)

URealtimeMesh
└── URealtimeMeshConstructed         (RealtimeMeshExt, Pro, generator based, NOT Managed)
```

The **Managed** classes share collision, Nanite, distance field and Lumen card storage, section visibility and shadow controls, and section and buffer set removal. Each leaf adds its own way of getting geometry in. `URealtimeMeshConstructed` instead builds geometry on demand from a generator. See [Mesh Types](../../mesh-types/) for choosing between them.

### The FRealtimeMesh data layer

Behind every `URealtimeMesh` is a plain C++ object, `RealtimeMesh::FRealtimeMesh`, which holds the mesh hierarchy and talks to the render thread. The `UObject` is a Blueprint-friendly wrapper over it. Reach it with `GetMesh()`, or a typed accessor:

```cpp
using namespace RealtimeMesh;
TSharedRef<FRealtimeMeshSimple> Data = RealtimeMesh->GetMeshData(); // Simple's typed accessor
```

You rarely need it directly. Applying [Nanite resources](../../rendering/nanite/) is the main exception.

### FRealtimeMeshMaterialSlot

Just like a material slot on a Static Mesh, `FRealtimeMeshMaterialSlot` names one of the materials the mesh uses. Each has a `SlotName` and a `Material`. Sections store the *index* of the slot they draw with, not the material itself. See [Materials](../materials/).

## The mesh hierarchy: LOD, buffer set, section

Geometry is organised as a three level tree.

### FRealtimeMeshLOD

The top level. A LOD holds however many buffer sets and sections should render when that level of detail is active.

Its configuration (`FRealtimeMeshLODConfig`) carries the `ScreenSize` below which it takes over from the LOD before it, and a `bIsVisible` flag. LODs are completely independent of each other, so a detailed LOD might use many separate sections while a cheap distant LOD collapses down to one. See [Levels of Detail](../lods/).

### FRealtimeMeshBufferSet

The middle level. A buffer set owns a group of vertex and index buffers (the streams), and any number of sections can draw out of it. Sharing one buffer set between sections both saves memory and cuts down on render state changes, which is faster.

### FRealtimeMeshSection

The bottom level. A section takes a *range* of its buffer set's vertices and indices, pairs it with a material slot and some render settings, and draws it.

Because several sections can draw out of the same buffer set, you can render the same data in different ways. One section might draw a simplified subset of the index buffer for shadows while another draws the full thing for the visible mesh.

- The section's **stream range** (`FRealtimeMeshStreamRange`) is the start and end of the vertices and indices it draws.
- The section's **config** (`FRealtimeMeshSectionConfig`) sets its material slot, visibility, shadow casting, and a couple of advanced flags.

One thing that catches people out: the **draw type** (Static or Dynamic) belongs to the *buffer set* (`FRealtimeMeshBufferSetConfig`), not the individual section, because it controls how the buffers are allocated. [Buffer Sets & Sections](../sections/) covers all of this properly.

## Static and Dynamic buffer sets

A Realtime Mesh keeps its own version of its state on the render thread, and the game thread hands it each change rather than letting it read data you are still editing. A **Static** buffer set gets new buffers when its geometry changes, and the renderer rebuilds its cached draw data. A **Dynamic** one updates its buffers in place, and so does a Static one with `bCPUWritable` set. That distinction drives everything in [Updating Mesh Data](../updating-mesh-data/).
