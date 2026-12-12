---
title: RealtimeMesh Dynamic
description: URealtimeMeshDynamic, a UDynamicMesh-backed type that makes RMC a drop-in for UDynamicMeshComponent and works with Geometry Scripting.
---

`URealtimeMeshDynamic` keeps a `UDynamicMesh` (an `FDynamicMesh3`) as its source of truth. Whenever that mesh changes, it converts it into RMC streams for rendering and collision, making one section per material ID, as `UDynamicMeshComponent` does.

That makes RMC a mostly drop-in replacement for `UDynamicMeshComponent`. If you already author geometry with Geometry Script nodes or the GeometryProcessing library, this is the type you want.

Header: `Source/RealtimeMeshExt/Public/RealtimeMeshDynamic.h`, in the Pro **`RealtimeMeshExt`** module.

## Build dependencies

Add these to your module's `.Build.cs` under `PrivateDependencyModuleNames`:

```csharp
"RealtimeMeshExt",     // the Dynamic type itself
"GeometryCore",        // UE::Geometry::FDynamicMesh3
"GeometryFramework",   // UDynamicMesh
```

See `Source/RealtimeMeshProExamples/RealtimeMeshProExamples.Build.cs` for a working reference.

## Getting a mesh in

```cpp
#include "RealtimeMeshDynamic.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
using namespace UE::Geometry;

URealtimeMeshDynamic* RealtimeMesh = Component->InitializeRealtimeMesh<URealtimeMeshDynamic>();

// One material slot per material ID in the mesh.
RealtimeMesh->SetNumMaterials(2);

// Move an FDynamicMesh3 in. SetMesh converts it and rebuilds the render data.
FDynamicMesh3 Mesh = BuildMyMesh();
RealtimeMesh->SetMesh(MoveTemp(Mesh));
```

In Blueprint, use the **Initialize Realtime Mesh Dynamic** node.

### Sections and materials

A *section* is a part of the mesh drawn with one material. The converter makes one section for each **material ID**, read from the mesh's MaterialID attribute, and material ID 0 draws with material slot 0, ID 1 with slot 1, and so on. Geometry Script nodes fill in material IDs for you. When you build an `FDynamicMesh3` yourself, turn the attribute on and set an ID per triangle:

```cpp
Mesh.EnableAttributes();
Mesh.Attributes()->EnableMaterialID();
const int32 TriangleID = Mesh.AppendTriangle(A, B, C);
Mesh.Attributes()->GetMaterialID()->SetValue(TriangleID, 1);   // draws with material slot 1
```

A few things to know:

* A mesh without material IDs is a single section that draws with slot 0. (`UDynamicMesh` adds the attribute, all zeros, if a mesh you hand it lacks one.)
* A material ID with no matching slot (for example ID 3 when you only set up two materials) draws with the engine's default material until you add the slot.
* Negative material IDs count as 0.

> **Common mistake:** don't confuse material IDs with *polygroups* (triangle groups). Geometry Script gives every face of a box or every quad of a grid its own polygroup, so splitting by polygroup can make hundreds of sections. If you really want one section per polygroup, call `SetSectionSource(ERealtimeMeshDynamicMeshSectionSource::PolyGroup)`; each polygroup then draws with the material slot of the same number.

`ARealtimeMeshExample_Dynamic_Basic` (`Source/RealtimeMeshProExamples/Private/Dynamic/RealtimeMeshExample_Dynamic_Basic.cpp`) hands a grid with two material IDs to `SetMesh`.

### Three ways in

- `SetMesh(FDynamicMesh3&& MoveMesh)` moves an `FDynamicMesh3` into the internal mesh and rebuilds. C++ only.
- `SetDynamicMesh(UDynamicMesh* NewMesh)` replaces the owned `UDynamicMesh` and takes ownership of it. Blueprint callable.
- `GetDynamicMesh()` returns the owned `UDynamicMesh`, creating it if needed, which you can then drive with Geometry Script nodes.

## Editing the mesh

`EditMesh` hands you the internal `FDynamicMesh3` to change, then updates the render data according to the mode you pass:

```cpp
RealtimeMesh->EditMesh([](FDynamicMesh3& Mesh)
{
    for (const int32 Vid : Mesh.VertexIndicesItr())
    {
        FVector3d P = Mesh.GetVertex(Vid);
        P.Z = /* ... */;
        Mesh.SetVertex(Vid, P);
    }
}, ERealtimeMeshDynamicRenderUpdateMode::FastUpdate);
```

`ERealtimeMeshDynamicRenderUpdateMode` mirrors `EDynamicMeshComponentRenderUpdateMode`:

- `NoUpdate` leaves the render data alone.
- `FullUpdate` rebuilds everything. Use it after changing topology, materials, or attribute topology.
- `FastUpdate` only updates vertex attributes, and falls back to a full rebuild if the topology changed anyway.

A fast update is much cheaper than a full rebuild because it reuses what the last full rebuild worked out: which vertices the mesh splits into and how the triangles use them. Before reusing it, it checks every triangle, so anything that changes how the mesh is put together is caught, even when the vertex and triangle counts stay the same: a flipped edge, a new UV seam, a changed material ID or polygroup, or a whole new mesh of the same size. In those cases it does a full rebuild instead. `LastUpdateWasFast()` tells you which one happened, which helps when an update is slower than you expect.

Doing an initial full build and then animating with `FastUpdate` is what `ARealtimeMeshExample_Dynamic_Edit` (`Source/RealtimeMeshProExamples/Private/Dynamic/RealtimeMeshExample_Dynamic_Edit.cpp`) does every frame.

### Reading and transforming

- `ProcessMesh([](const FDynamicMesh3&){ ... })` reads the internal mesh under its lock.
- `GetMeshPtr()` returns a raw `FDynamicMesh3*`, const and non-const. Prefer `GetDynamicMesh()` or `EditMesh()`.
- `ApplyTransform(const FTransform&, bool bInvert)` transforms positions and normals in place.

## Telling it what changed

If you change the mesh some other way, for example through Geometry Script operating on `GetDynamicMesh()`, tell the component what happened so it re-streams as little as possible:

- `NotifyMeshModified()` does a full rebuild. Use it after topology, material, or attribute topology changes. The Blueprint node is called **Notify Mesh Updated**, and `NotifyMeshUpdated()` is a C++ alias for the same thing.
- `NotifyMeshVertexAttributesModified(bPositions, bNormals, bUVs, bColors)` is the faster path when only vertex attributes changed and the topology did not. The Blueprint node is **Notify Vertex Attributes Updated**.
- `FastNotifyPositionsUpdated(bNormals, bColors, bUVs)`, `FastNotifyVertexAttributesUpdated(...)`, `FastNotifyColorsUpdated()`, and `FastNotifyUVsUpdated()` are targeted C++ entry points.

## Materials, tangents, and shading

- `ConfigureMaterialSet(const TArray<UMaterialInterface*>&, bDeleteExtraSlots)` sets the whole material set. `SetNumMaterials(N)` and `ValidateMaterialSlots(...)` manage the slot count.
- `SetTangentsType(ERealtimeMeshDynamicTangentsMode)` picks between `NoTangents`, `AutoCalculated` (worked out from the UVs, around the mesh's own normals, so hard edges stay hard), or `ExternallyProvided` (use the tangents already on the mesh's attribute set). `ExternallyProvided` is the default.
- Conversion-time conveniences: `SetColorOverrideMode` (`None`, `VertexColors`, `Polygroups`, or `Constant`), `SetConstantOverrideColor`, `SetVertexColorSpaceTransformMode`, and best-effort `SetEnableFlatShading`. `Polygroups` gives each polygroup its own color (by polygroup, not by section), which is handy for checking how Geometry Script split your mesh.
- `SetTwoSided(bool)` is **advisory only** here. RMC has no per-section two-sided flag, so assign a two-sided material if you want two-sided rendering.

## Collision

Dynamic supports whole-mesh complex collision plus simple shapes:

- `EnableComplexAsSimpleCollision()` and `SetComplexAsSimpleCollisionEnabled(bEnabled, bImmediateUpdate)`.
- `SetSimpleCollisionShapes(const FKAggregateGeom&, bUpdateCollision)`, `ClearSimpleCollisionShapes(...)`, and `GetSimpleCollisionShapes()`.
- `SetDeferredCollisionUpdatesEnabled(...)` and `UpdateCollision(bOnlyIfPending)` batch up cook work. While updates are deferred, edits leave the collision as it was; call `UpdateCollision()` when you're done editing to rebuild it once.
- `bEnableComplexCollision`, `CollisionType`, `bDeferCollisionUpdates`, and `bUseAsyncCooking` are all editable in the details panel. If you set them directly (from Blueprint, for example), call `UpdateCollision(false)` to apply them, or use the setter functions above.

## Lumen and Nanite

A runtime mesh has no distance field, Lumen cards or Nanite data until you make them. These are Pro features, and each is one call (or one Blueprint node) on the mesh:

```cpp
#include "RealtimeMeshSDFLibrary.h"     // RealtimeMeshExt
#include "RealtimeMeshNaniteLibrary.h"  // RealtimeMeshNanite (add it to your .Build.cs)

const FRealtimeMeshBufferSetKey Key = RealtimeMesh->GetBufferSets(FRealtimeMeshLODKey(0))[0];
URealtimeMeshSDFLibrary::GenerateAndApplyLumenAsync(RealtimeMesh, Key);

URealtimeMeshNaniteLibrary::GenerateAndApplyNaniteAsync(RealtimeMesh);
```

Both read the converted mesh as it is when you call them. After `SetMesh`, `EditMesh` or a Geometry Script edit, call them again. See [Lumen Cards](../../rendering/lumen-cards/) and [Runtime Nanite](../../rendering/nanite/).

## Using it with Geometry Scripting

Get the mesh with `GetDynamicMesh()` and run Geometry Script nodes against it. Their edits mark the mesh dirty and the component reconverts.

## What isn't supported

`URealtimeMeshDynamic` covers the common `UDynamicMeshComponent` surface, but not the proxy-internal features: secondary triangle buffers, render decomposition, render mesh post-processors, live triangle color and vertex remap functions, wireframe overlay, override and secondary render materials, and the raytracing and draw path toggles.
