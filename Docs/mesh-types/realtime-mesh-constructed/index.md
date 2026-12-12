---
title: RealtimeMesh Constructed
description: URealtimeMeshConstructed, a generator-driven type that produces geometry on demand from parameters, with no CPU-side mesh stored.
---

`URealtimeMeshConstructed` does not keep a copy of your mesh. Instead it holds a **generator** plus a set of per-mesh parameters, and regenerates the geometry whenever it needs to.

The generator is stateless. Its whole job is to answer one question: "given these parameters, produce this part of a mesh." Because it holds no per-mesh state, a single generator can drive hundreds of meshes at once, on worker threads, safely.

Use it when your geometry is a pure function of some parameters. The [spatial streaming](../../advanced/spatial-streaming/) system is built on it.

Header: `Source/RealtimeMeshExt/Public/Factory/RealtimeMeshConstructed.h`, in the Pro **`RealtimeMeshExt`** module, so add `"RealtimeMeshExt"` to your `.Build.cs` dependencies.

## Config and descriptor

Two pieces of data travel with a generator:

- **The config** is a `USTRUCT` deriving from `FRealtimeMeshProviderConfig`: the generator's fixed setup, such as grid resolution and UV scale. It is also the editor surface.
- **The descriptor** is an `FInstancedStruct` identifying one particular mesh: which cell, what LOD, what seed. It is passed with every generation request, which is what lets one generator serve many meshes. Each generator says which descriptor struct it reads. If you hand it a different one, or none, the mesh logs an error and generates nothing.

RMC ships a reference generator, a sine-height plane, with `FRealtimeMeshPlaneProviderConfig` and `FRealtimeMeshPlaneCellDescriptor` in `Source/RealtimeMeshExt/Public/Factory/RealtimeMeshGeneratorPlane.h`. [Custom Providers](../../advanced/custom-providers/) walks through it.

## Driving it from C++

Initialize the mesh, resolve a generator from your config, bind it with a descriptor, and regenerate:

```cpp
#include "Factory/RealtimeMeshConstructed.h"
#include "Factory/RealtimeMeshGeneratorPlane.h"
#include "Factory/RealtimeMeshProviderRegistry.h"
using namespace RealtimeMesh;

URealtimeMeshConstructed* Mesh = Component->InitializeRealtimeMesh<URealtimeMeshConstructed>();

// Pick a config and a descriptor. In a real actor these are usually FInstancedStruct
// properties edited in the details panel. Here we set them up in code.
FInstancedStruct ProviderConfig;
ProviderConfig.InitializeAs<FRealtimeMeshPlaneProviderConfig>();
FInstancedStruct Descriptor;
Descriptor.InitializeAs<FRealtimeMeshPlaneCellDescriptor>();

// Find the C++ generator registered for that config struct.
const FRealtimeMeshGeneratorPtr Generator = FRealtimeMeshProviderRegistry::Get().CreateGenerator(ProviderConfig);
if (Generator.IsValid())
{
    // Bind the generator and descriptor, then generate everything.
    Mesh->SetGenerator(Generator.ToSharedRef(), Descriptor);
    Mesh->Regenerate(FRealtimeMeshDirtyFlags::AllDirty());
}
```

`SetGenerator` stores the generator and descriptor on the mesh. `Regenerate(DirtyFlags, CancellationToken)` then regenerates only the parts whose dirty bit is set, so partial updates such as "just the bounds" stay cheap. It returns a `TFuture<ERealtimeMeshProxyUpdateStatus>`, and does nothing if no generator is bound.

When the descriptor changes, call `SetGenerator` again with the same generator and the new descriptor, then `Regenerate`. To rebuild only part of the mesh, pass narrower dirty flags instead of `AllDirty()`:

```cpp
FRealtimeMeshDirtyFlags DirtyFlags;
DirtyFlags.MarkBufferSetDirty(Key);   // or MarkBoundsDirty(), MarkLODDirty(LODKey), MarkCollisionDirty()
Mesh->Regenerate(DirtyFlags);
```

It is fine to call `Regenerate` again before the last one finishes. The newest call always wins: an older result that finishes later is thrown away (its future gives `Superseded`), and the newer call also redoes anything the older one was still working on, so nothing is lost. A call you cancel through its cancellation token is never applied. `Reset()` throws away anything still running and also unbinds the generator, so call `SetGenerator` again before the next `Regenerate`. [Custom Providers](../../advanced/custom-providers/#overlapping-updates) has the details.

`ARealtimeMeshConstructedActor` (`Source/RealtimeMeshProExamples/Public/RealtimeMeshConstructedActor.h`) does exactly this.

## Picking a generator in the editor

The example actor exposes the config and descriptor as `FInstancedStruct` properties, so a designer can pick and tune the generator without touching code:

```cpp
// Type dropdown filtered to registered provider configs, defaulting to the plane provider.
UPROPERTY(EditAnywhere, Category = "RealtimeMesh",
    meta = (BaseStruct = "/Script/RealtimeMeshExt.RealtimeMeshProviderConfig", ExcludeBaseStruct))
FInstancedStruct ProviderConfig;

// The per-mesh descriptor handed to the generator. Its dropdown lists descriptor structs.
UPROPERTY(EditAnywhere, Category = "RealtimeMesh",
    meta = (BaseStruct = "/Script/RealtimeMeshExt.RealtimeMeshGeneratorDescriptor", ExcludeBaseStruct))
FInstancedStruct Descriptor;
```

The `BaseStruct` filters limit the dropdowns to provider configs and to descriptors. A descriptor struct must derive from `FRealtimeMeshGeneratorDescriptor` to appear in that list. On construction the actor resolves the chosen config to its generator through `FRealtimeMeshProviderRegistry` and binds it, as in the C++ snippet above. The registry also knows which descriptor each generator reads (`GetDescriptorType`), so if you switch to a config whose generator wants a different descriptor, the actor swaps the descriptor to the right type.

## What a generator can produce

Everything a Constructed mesh shows comes from its generator. A generator must supply:

* **The structure**: which LODs and buffer sets exist, and each buffer set's config.
* **The geometry** of each buffer set: its streams and sections. RMC asks only for the buffer sets that are dirty.

It can also supply, if you want them:

* **Material slots** for each buffer set, given as slot names and material paths. The mesh looks the materials up on the game thread, so keep them loaded: a material that isn't loaded leaves its slot on the default material and logs a warning.
* **Bounds.** Worth doing, because the mesh keeps no CPU copy to work them out from.
* **Collision.** The generator returns collision data and it is cooked on the generator's thread.
* **Nanite data**, built in the generator and applied to the mesh.

For collision and Nanite, the generator says whether to set new data, clear it, or leave what the mesh has.

The distance field and Lumen card helpers (`URealtimeMeshSDFLibrary`) and `URealtimeMeshNaniteLibrary` take a Simple, Procedural or Dynamic mesh, so they don't work on a Constructed mesh. For Nanite, return the data from the generator, or build it with `BuildNaniteResources` and apply it with `SetNaniteResources`, which accept any Realtime Mesh (see [Runtime Nanite](../../rendering/nanite/)).

## Writing your own

See [Custom Providers](../../advanced/custom-providers/).
