---
title: Mesh Tools
description: Add basic shapes, load meshes at runtime, convert between RMC and StaticMesh, DynamicMesh, or ProceduralMesh, and clean up mesh data with meshoptimizer.
---

These tools get geometry into and out of a Realtime Mesh, and tidy it up before you render it: ready-made shapes, files on disk, `UStaticMesh` assets, and Geometry Scripting `UDynamicMesh`es.

## What you need in your Build.cs

The OBJ loader, the DynamicMesh converter, and the data optimizer live in the Pro **`RealtimeMeshExt`** module. To use any of them from C++:

```csharp
PublicDependencyModuleNames.AddRange(new[]
{
    "RealtimeMeshComponent",
    "RealtimeMeshExt",   // OBJ loader, DynamicMesh converter, optimizer
});
```

The basic shapes and the StaticMesh converter are in the core `RealtimeMeshComponent` module and need no extra dependency.

## Everything speaks StreamSet

Every tool here works on a `FRealtimeMeshStreamSet` (Blueprint: `URealtimeMeshStreamSet`), and the pattern is always the same:

1. **Fill a stream set**, from basic shapes, a file, a converter, or your own [builder](../keyconcepts/).
2. *(Optional)* **Optimize it** in place. See [Mesh Optimization](./mesh-optimization/).
3. **Hand it to a mesh** with `URealtimeMeshSimple::CreateBufferSet(GroupKey, MoveTemp(StreamSet))`.

All three steps can run on a worker thread, as long as the mesh object stays alive while you use it. See [Building off the game thread](../component-core/updating-mesh-data/#building-off-the-game-thread).

## What's here

- **[Basic Shapes](./basic-shapes/)** covers adding boxes, flat grids and spheres to a stream set with `URealtimeMeshBasicShapeTools`, from C++ or Blueprint (core module).
- **[Loading Meshes](./loading-meshes/)** covers loading OBJ files at runtime with `URealtimeMeshObjLoader`, synchronously or in the background, plus the general recipe for wiring up any other file format.
- **[Converting Static Meshes](./converting-static-meshes/)** covers copying geometry between a `UStaticMesh` asset and a Realtime Mesh, in either direction, with `URealtimeMeshStaticMeshConverter` (core module).
- **[Converting Dynamic Meshes](./converting-dynamic-meshes/)** covers one-shot conversion to and from Geometry Scripting's `UDynamicMesh` with `URealtimeMeshDynamicMeshConverter`.
- **[Mesh Optimization](./mesh-optimization/)** covers reindexing, cache optimisation, overdraw reduction, and vertex fetch improvements with the meshoptimizer-backed `URealtimeMeshDataOptimizer`.

## Related

- [RealtimeMeshDynamic](../mesh-types/realtime-mesh-dynamic/) keeps a Realtime Mesh in sync with a live `UDynamicMesh`, rather than converting once.
- [RealtimeMeshProcedural](../mesh-types/realtime-mesh-procedural/) is the drop-in replacement for `UProceduralMeshComponent`.
