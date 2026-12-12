---
title: Instanced Meshes
description: Draw one Realtime Mesh many times with URealtimeMeshInstancedComponent, with per-instance LOD, culling, custom data, collision and navigation.
---

Sometimes you want the same mesh in lots of places: rocks scattered over terrain, trees, fence posts, debris, the pieces of a generated building. You could give each one its own Realtime Mesh Component, but every component costs CPU time to cull and draw, and that adds up fast.

The **Realtime Mesh Instanced Component** (`URealtimeMeshInstancedComponent`) draws one mesh many times from a single component. Each copy is an **instance**: a transform (location, rotation and scale) relative to the component. It works like the engine's Instanced Static Mesh and Hierarchical Instanced Static Mesh components, but draws a Realtime Mesh instead of a Static Mesh.

It is part of RMC Pro (the `RealtimeMeshExt` module) and works from Blueprint and C++.

The example `ARealtimeMeshExample_Instanced` (`Source/RealtimeMeshProExamples/Private/Instanced/RealtimeMeshExample_Instanced.cpp`) builds a block with three LODs and places it on an 8 by 8 grid. Every fourth instance turns while you play.

## What you get

* **One component for all instances.** The GPU draws every instance from the same mesh data.
* **Per-instance culling and LOD.** The GPU skips instances that are off screen, and each instance picks its own LOD from its own size on screen. A component can spread its instances over a whole level and still draw detail up close.
* **Cull distance.** Instances past a distance you choose aren't drawn.
* **Custom data.** A few floats per instance that materials can read, for example to tint each instance differently.
* **Collision.** Each instance gets its own physics body made from the mesh's collision, and traces tell you which instance they hit.
* **Navigation.** The navmesh sees every instance.
* **Nanite.** If the mesh has runtime Nanite data, the instances draw through Nanite.
* **Ray tracing.** The instances appear in hardware ray tracing (ray traced shadows and reflections, and Lumen with hardware ray tracing), the same as a regular Realtime Mesh Component. Instances drawn through Nanite do too, with the limits the [Nanite](../../rendering/nanite/) page describes.
* **Motion vectors.** Moving the component gives correct motion blur and temporal anti-aliasing. Moving single instances can too, with a little extra work in C++.

## Setting it up

The component draws whatever Realtime Mesh you give it, the same way a regular Realtime Mesh Component does: create one with `InitializeRealtimeMesh`, or point it at an existing mesh with `SetRealtimeMesh`. Several components, instanced or not, can share one mesh.

```cpp
URealtimeMeshInstancedComponent* Instanced = NewObject<URealtimeMeshInstancedComponent>(this);
Instanced->SetupAttachment(GetRootComponent());
Instanced->RegisterComponent();

URealtimeMeshSimple* Mesh = Instanced->InitializeRealtimeMesh<URealtimeMeshSimple>();
Mesh->SetupMaterialSlot(0, "Material");
Mesh->CreateBufferSet(FRealtimeMeshBufferSetKey::Create(0, FName("Block")), StreamSet);

// One instance per grid cell.
TArray<FTransform> Transforms;
for (int32 Y = 0; Y < 8; ++Y)
{
    for (int32 X = 0; X < 8; ++X)
    {
        Transforms.Add(FTransform(FVector(X * 50.0, Y * 50.0, 0.0)));
    }
}
Instanced->AddInstances(Transforms, /*bShouldReturnIndices*/ false);
```

In Blueprint, add a **Realtime Mesh Instanced** component to your actor, give it a mesh the same way you would a Realtime Mesh Component, and call **Add Instance** or **Add Instances**.

Nothing appears until the component has both a mesh and at least one instance.

## Adding, moving and removing instances

| Function | What it does |
|---|---|
| `AddInstance`, `AddInstances` | Adds instances at the end. `AddInstance` returns the new index; `AddInstances` returns the new indices if you ask for them. |
| `UpdateInstanceTransform` | Moves one instance. |
| `BatchUpdateInstancesTransforms` | Moves a run of instances, starting at an index, one transform each. |
| `BatchUpdateInstancesTransform` | Moves a run of instances to the same transform. |
| `RemoveInstance`, `RemoveInstances` | Removes instances. |
| `ClearInstances` | Removes every instance. |
| `GetInstanceCount`, `GetInstanceTransform`, `IsValidInstance` | Read the instances back. |
| `GetInstancesOverlappingSphere`, `GetInstancesOverlappingBox` | Find the instances whose bounds touch a sphere or box. |

Transforms are relative to the component unless you pass **World Space** as true. The two overlap queries are the exception: they take their sphere or box in world space unless you pass false.

**The common mistake:** an instance is identified by its index, and **removing an instance moves every later instance down by one**. If you remove instance 3, the instance that was 4 is now 3. Don't keep indices around across a removal. `RemoveInstances` takes care of this for a list of indices, so remove several at once with it rather than one at a time in a loop.

You can make as many changes as you like in a frame: they are sent to the renderer once, at the end of the frame, and only what changed is sent. Moving, recoloring or adding a few instances costs about the same with 10 instances or 10,000. Removing instances moves every later one, so it sends them all. Moving many instances is cheapest with one `BatchUpdateInstancesTransforms` call.

The renderer (GPU Scene) still uploads all of the component's instances to the GPU once in each frame they change, however few changed. For thousands of instances that change every frame, a few components each holding part of them upload less per change than one holding them all.

## LODs and culling

Give the mesh LODs the usual way (see [Levels of Detail](../lods/)). Each instance then picks its own LOD, based on how big that instance is on screen, just as a separate component would.

* **LOD Distance Scale** (`SetLODDistanceScale`) scales the distances at which instances change LOD. Values above 1 keep the detailed LODs further away.
* **Cull distances** (`SetCullDistances`): instances further from the camera than the end cull distance aren't drawn. 0 means no limit. From UE 5.8, the **PerInstanceFadeAmount** material node fades instances out between the start and end cull distances, so a material can dissolve them instead of popping.

For **Static** buffer sets the GPU picks each instance's LOD. **Dynamic** buffer sets (see [Buffer Sets & Sections](../sections/)) are drawn every frame, and there the CPU picks each instance's LOD for every view, so they cost a little CPU time per instance each frame. The same happens for every buffer set while the component is selected in the editor or shown in wireframe.

## Custom data and random values

Each instance can carry a few floats that its material reads with the **PerInstanceCustomData** node. Set how many each instance has, then fill them in:

```cpp
Instanced->SetNumCustomDataFloats(1);
Instanced->SetCustomDataValue(InstanceIndex, /*CustomDataIndex*/ 0, Brightness);
```

`SetCustomData` sets several of an instance's floats at once. Changing the number of floats keeps the values that still fit and sets new ones to 0. Changing custom data doesn't touch the instances' transforms or the component's bounds.

These nodes only work in materials with **Used with Instanced Static Meshes** checked. Check it in the material and save it. Without it, the nodes give their default value, and the component logs a warning naming itself, the material and the checkbox. In the editor outside Play In Editor, the component checks the box for you, as instanced static mesh components do, and the material recompiles; on UE 5.5 to 5.7 that also happens during Play In Editor and marks the material as changed. In a packaged game, and during Play In Editor on UE 5.8, nothing can check it, so save your materials with it.

The **PerInstanceRandom** material node gives each instance its own value between 0 and 1. **Instancing Random Seed**, in the component's Details panel, picks the sequence.

## Collision

When collision is enabled on the component, every instance gets its own physics body built from the mesh's collision (see [Collision](../collision/)). A trace or hit tells you which instance it hit in **Hit Item** (`FHitResult::Item`).

Bodies follow their instances when you add, move or remove them, and when the mesh's collision is rebuilt. An instance scaled to zero has no body. Instances can't simulate physics.

Each body costs memory and physics time, so for very large instance counts with nothing to collide with, set the component's collision to **No Collision**.

## Navigation

Each instance counts for navigation, using the mesh's collision. Every change to the instances updates the navmesh around the component, so for instances that keep moving, turn off **Can Ever Affect Navigation** (or **Update Navigation On Collision Update**). Otherwise the navmesh rebuilds every frame.

## Nanite

If the mesh has runtime Nanite data (see [Nanite](../../rendering/nanite/)), the component draws its instances through Nanite, which culls each instance and picks its detail on its own.

## Motion vectors

Moving the whole component gives correct motion vectors with no extra work.

For instances that move on their own, turn on previous transforms in C++ with `SetHasPerInstancePrevTransforms(true)`, then each frame call `SetPreviousTransform` with where each moving instance was last frame. An instance keeps showing motion from its previous transform until you set it again, so set previous transforms every frame something moves.

## Limits

* The component needs **GPU Scene**, which the desktop and console renderers use. On a renderer without it, the component draws nothing and logs a warning once.
* Sections that use a GPU-driven draw count (indirect draws from a compute shader, see [Compute Providers](../../advanced/compute-providers/)) aren't drawn by an instanced component.
* Clicking an instance in the editor selects the whole component.
* Unlike the engine's Hierarchical Instanced Static Mesh component, there is no CPU tree of instances. In UE 5 the GPU does that culling and LOD work per instance, which is what this component relies on.
