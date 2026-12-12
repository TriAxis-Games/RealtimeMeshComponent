---
title: Mesh Optimization
description: Reindex, cache-optimise, reduce overdraw, and improve vertex fetch on a stream set with the meshoptimizer-backed URealtimeMeshDataOptimizer.
---

Geometry you generate or load is rarely laid out the way a GPU would prefer. `URealtimeMeshDataOptimizer` runs passes from the [meshoptimizer](https://github.com/zeux/meshoptimizer) library over a `FRealtimeMeshStreamSet` to fix that.

Run them once on freshly generated or loaded geometry, **before** handing the stream set to `CreateBufferSet`. The payoff is faster rendering every frame the mesh is on screen.

`URealtimeMeshDataOptimizer` lives in the Pro `RealtimeMeshExt` module (see the [section overview](../) for the `Build.cs` dependency). All four passes change the stream set in place, and each has a C++ version taking `RealtimeMesh::FRealtimeMeshStreamSet&` and a Blueprint version taking `URealtimeMeshStreamSet*`.

## The four passes, in order

The passes build on each other, so run them in the order meshoptimizer recommends:

1. **`OptimizeMeshIndexing`** builds or rebuilds the triangle index buffer, removing duplicate vertices. Two vertices only count as duplicates when they match in every vertex stream (position, normals, UVs, color and any others), so no per-vertex data is lost. If there is no Triangles stream, one is created by treating every three vertices as a triangle. The other passes need an index buffer, so this comes first.
2. **`OptimizeVertexCache`** reorders the triangles so the GPU reuses vertices it has already transformed. Usually the biggest win. `ERealtimeMeshOptimizationQuality::RenderingEfficiency` (the Blueprint default) gives the best result; `GenerationSpeed` is quicker to compute, for optimising during gameplay.
3. **`OptimizeOverdraw`** reorders triangles to reduce shading the same pixel twice. `Threshold` caps how much vertex cache efficiency it may give up: the default `1.01` means at most 1%.
4. **`OptimizeVertexFetch`** reorders the vertex buffer to match the final index order, for more predictable memory access, and drops vertices no triangle uses. Run it last.

Passes 2 and 3 only move triangles around inside each run of one poly group, so they never break up your sections. Pass 4 moves vertices, so any vertex ranges you worked out before it (for sections you create by hand) no longer fit. Work them out afterwards.

```cpp
#include "RealtimeMeshDataOptimizer.h"
#include "RealtimeMeshSimple.h"

using namespace RealtimeMesh;

void AMyActor::BuildOptimizedMesh(FRealtimeMeshStreamSet&& StreamSet)
{
    URealtimeMeshDataOptimizer::OptimizeMeshIndexing(StreamSet);
    URealtimeMeshDataOptimizer::OptimizeVertexCache(StreamSet,
        ERealtimeMeshOptimizationQuality::RenderingEfficiency);
    URealtimeMeshDataOptimizer::OptimizeOverdraw(StreamSet, /*Threshold=*/1.01f);
    URealtimeMeshDataOptimizer::OptimizeVertexFetch(StreamSet);

    URealtimeMeshSimple* Mesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
    const FRealtimeMeshBufferSetKey GroupKey = FRealtimeMeshBufferSetKey::Create(0, FName("Optimized"));
    Mesh->CreateBufferSet(GroupKey, MoveTemp(StreamSet));
}
```

The optimizer only touches CPU data, so you can run all four passes on a worker thread. `CreateBufferSet` can run there too, or back on the game thread, whichever suits your code.

## When it's worth it

- **Generated geometry** with duplicate vertices. `OptimizeMeshIndexing` alone can shrink the vertex buffer substantially.
- **Loaded geometry**, for example from the [OBJ loader](../loading-meshes/).
- **Large meshes you render a lot.**

For meshes you rebuild every frame, weigh the one-off cost against the per-frame saving.

## Related

- [Loading Meshes](../loading-meshes/) to optimise right after loading.
- [Converting Static Meshes](../converting-static-meshes/) and [Dynamic Meshes](../converting-dynamic-meshes/) to optimise a converted stream set before creating its buffer set.
