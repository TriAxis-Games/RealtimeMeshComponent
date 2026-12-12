---
title: Runtime Nanite
description: Build Nanite meshes at runtime from procedural geometry, with a full LOD DAG and cluster hierarchy and no cooking step.
---

Nanite is normally an offline process. You import a mesh, the editor builds its cluster hierarchy and LOD DAG, and that data ships baked into the asset.

RMC's `RealtimeMeshNanite` module does the same build **at runtime**, from geometry you hand it: raw vertex arrays, procedurally generated shapes, or a mesh you just modified. What comes out is a `FRealtimeMeshNaniteResources` that you apply to a Realtime Mesh, and from there Unreal renders it through the standard Nanite pipeline.

The builder API is in the `RealtimeMesh::Nanite` namespace, in the Pro `RealtimeMeshNanite` module.

## Engine support

Runtime Nanite works on stock **UE 5.5 to 5.9**. On an engine outside that range the API still compiles, but the build calls return null and log a warning once, and components render without Nanite. A build also returns null when it fails, so **always check the result before applying it**. The snippets below do.

## The easy way: build from a mesh you already have

If your mesh already has its geometry, you do not need to describe it again. `URealtimeMeshNaniteLibrary` (in `RealtimeMeshNaniteLibrary.h`) reads the geometry the mesh holds, builds Nanite data from it on worker threads, and applies the result:

```cpp
#include "RealtimeMeshNaniteLibrary.h"

// Mesh is any managed mesh: URealtimeMeshSimple, URealtimeMeshProcedural or URealtimeMeshDynamic.
URealtimeMeshNaniteLibrary::GenerateAndApplyNaniteAsync(Mesh);
```

In Blueprint the same thing is the **Generate And Apply Nanite** node.

What it does:

- It uses every visible section of one LOD (LOD 0 unless you pick another), across all its buffer sets. Hidden sections are left out.
- Each section keeps its material slot, so your materials carry over as they are.
- It reads positions, normals, up to four UV channels and vertex colors. A buffer set without normals gets upward-facing ones.
- It copies the geometry when you call it, so you can keep editing the mesh straight away. Reading and merging the copy happen on worker threads, so the game thread only pays for the copy.

Nanite has two limits that a regular mesh doesn't. A Nanite mesh can use material slots 0 to 63 only, and every section has to start on a whole triangle (its first index a multiple of 3). If a visible section breaks either rule, the call logs a warning naming the mesh and builds nothing.

**The common mistake** is to call it once and then change the mesh. Nanite data is a snapshot. After you change the geometry, call it again. The newest call wins, and an older build that is still running is cancelled for you. This holds for a call that fails too: it cancels the older builds, applies nothing, and leaves the Nanite data the mesh already has in place.

`FRealtimeMeshNaniteGenerateOptions` has two settings. `LODIndex` picks which LOD to read (0 by default). `bBuildLODs` (on by default) builds the coarser levels Nanite switches to with distance; turn it off for a faster build on a small mesh.

The call returns a future (or reports through the completion callback in Blueprint). `NoProxy` means one of two things. Usually nothing was built: the mesh has no visible triangles, a section breaks one of the limits above, its streams are in a layout the build can't read, the build failed, or the engine has no runtime Nanite support. It is also reported when the mesh has no render proxy yet (it isn't on screen); the Nanite data is still stored on the mesh then, and is used once the mesh draws. `Superseded` means a newer call got there first, and `NoUpdate` means the build was cancelled.

To go back to normal rendering, call `URealtimeMeshNaniteLibrary::ClearNaniteAsync(Mesh)`, or the **Clear Nanite** node. It also cancels builds still running for the mesh.

The rest of this page covers building from your own arrays, which gives you more control.

## Build and apply in one call

Most code needs one call: describe the mesh in a `FRealtimeMeshNaniteBuildRequest`, pass it to `BuildNaniteResources`, and hand the result to `SetNaniteResources`. Both are in `RealtimeMeshNaniteBuild.h`:

```cpp
#include "RealtimeMeshNaniteBuild.h"

using namespace RealtimeMesh;
using namespace RealtimeMesh::Nanite;

// One UV channel. Colors can be empty, and so can the per-triangle material indices.
const TConstArrayView<FVector2f> UVChannels[] = { UVs };
FRealtimeMeshNaniteBuildRequest Request = FRealtimeMeshNaniteBuildRequest::FromRawMesh(
    Vertices,     // TConstArrayView<FVector3f>
    Normals,      // TConstArrayView<FVector3f>, one per vertex
    UVChannels,   // up to four channels
    Colors,       // TConstArrayView<FColor>, empty or one per vertex
    Triangles,    // TConstArrayView<int32>, three indices per triangle
    Materials);   // optional TConstArrayView<int32>, empty or one material index (0 to 63) per triangle

FRealtimeMeshNaniteResourcesPtr Resources = BuildNaniteResources(Request);
if (Resources.IsValid())   // null on bad input, a failed build or an unsupported engine
{
    RealtimeMesh::Nanite::SetNaniteResources(RealtimeMesh, MoveTemp(Resources));   // RealtimeMesh is any URealtimeMesh*: Simple, Procedural, Dynamic
}
```

`SetNaniteResources` is called from the game thread and returns a future that completes there. Passing null resources clears the mesh's Nanite data.

The mesh's bounds come from the Nanite build (combined with any regular buffer sets it also has), so the component is culled correctly even when it only has Nanite data.

### What the request controls

- `bBuildLODs` builds the LOD pyramid, using `LODSettings`. See [Hierarchical LODs](#hierarchical-lods).
- `Clustering` picks how triangles are grouped into clusters (a cluster is the small group of up to 128 triangles Nanite culls and draws as one). `Auto`, the default, uses meshoptimizer's spatially coherent meshlets when you build LODs and plain triangle order otherwise, which is faster. Set `Meshlets` or `Sequential` to choose yourself. For meshlets, `MeshletConeWeight` (default `0`) keeps clusters spatially tight at 0 and groups triangles more by the way they face as it rises.
- `BuildSettings` tunes the encoder:
  - `PositionPrecision` (default `4`) and `NormalBits` (default `8`) set how finely positions and normals are stored.
  - `TargetMinimumResidencyInKB` (default `256`) is the memory floor for pages that stay resident. Anything beyond that streams on demand. A mesh built without LODs stays fully resident whatever this is set to, because it has no coarser version to draw while a page loads.
  - `Residency` (`ENaniteResidency`, default `Streamed`) chooses between `Streamed`, which keeps coarse LODs resident and streams the finer ones, and `FullyResident`, which lays out every page as a root page. In a packaged game on a stock engine the build always uses `FullyResident`; see [Limits](#limits).

The request is checked once before any work starts, and a request outside these limits fails with one error in the log (the result is null):

- Material indices must be 0 to 63. Nanite can't draw more than 64 materials on one mesh.
- `MeshletConeWeight` must be between 0 and 1.
- With `bBuildLODs`, the LOD settings must make sense: `TargetPartitionSize` at least 1, `PositionWeldEpsilon` above 0, `LODReductionFactor` above 0 and at most 1, and `TargetErrorFractionPerLOD` and the attribute weights 0 or more.

When the build makes meshlets (always, with LODs), each triangle's material is found from its three vertices. So two triangles on the same three vertices, such as a front face and a back face, both get the material of the later one. Give them their own vertices when their materials differ.

### Building from a stream set

If your mesh is already in a `FRealtimeMeshStreamSet` (what the RMC builders fill), build straight from it:

```cpp
FRealtimeMeshNaniteBuildRequest Request = FRealtimeMeshNaniteBuildRequest::FromStreamSet(StreamSet);
```

The build reads the standard streams: `Position`, `Triangles`, `Tangents` (for the normal), every `TexCoords` channel, `Color` and `PolyGroups` (each triangle's material index). Any format those streams can validly hold works, including 16-bit indices, one index per row, packed or high precision tangents and half precision UVs. Missing `Tangents` give upward-facing normals; missing UVs, colors or poly groups are left out. A stream the build can't read (more than four UV channels, a wrong row count, a format the stream doesn't allow) fails the build with an error in the log, and the result is null.

## Building off the game thread

A build of a large mesh takes a while: about 1.5 seconds for a million triangles with LODs. Run it on worker threads with `BuildNaniteResourcesAsync`, which returns a future:

```cpp
FRealtimeMeshCancellationToken Token;
BuildNaniteResourcesAsync(Request, Token).Next([](FRealtimeMeshNaniteResourcesPtr Resources)
{
    // Runs on a worker thread. Apply on the game thread.
});
```

- **Your arrays are copied before the call returns.** You can change or free them straight away, also for a stream set.
- **Cancel with the token.** `Token.Cancel()` stops the build at its next check: the build checks between clusters, pages and LOD partitions, and between its steps. On a million-triangle mesh a cancel took between 7 and 150 milliseconds to stop the build, except during meshlet clustering, the one step it can't interrupt (about 0.8 seconds for a million triangles); a cancel then takes effect when clustering ends. A cancelled build gives you null.
- **Nothing is applied for you.** The future completes on a worker thread, and `SetNaniteResources` has to be called on the game thread.

You can call both build functions from any thread.

### Build and apply

`BuildAndApplyNaniteResourcesAsync` does the whole thing: it builds on worker threads and applies the result to the mesh on the game thread. Call it from the game thread.

```cpp
BuildAndApplyNaniteResourcesAsync(RealtimeMesh, Request);
```

When you call it again before an earlier build has finished, the newest result wins:

- A result is applied unless a newer build for the same mesh has already been applied, so an older build that finishes late never replaces newer data.
- Once a result is applied, older builds still running for that mesh are cancelled, since they can no longer be used.
- An older build that finishes first is still applied. A mesh that changes faster than it builds keeps showing recent results instead of nothing until the changes stop.
- `SetNaniteResources` counts as the newest result too: builds already running for the mesh are cancelled.

The future completes on the game thread with the update's status. It completes with `Superseded` when a newer result won, with `NoUpdate` when the build was cancelled, and with `NoProxy` when the build failed or the mesh was destroyed before the result arrived; nothing is applied then. `CancelNaniteBuilds(RealtimeMesh)` cancels every build still running for a mesh, for example when its actor ends play.

## Hierarchical LODs

A mesh built without LODs renders at a single level of detail. To let Nanite switch to coarser detail as the mesh gets smaller on screen, set `bBuildLODs` on the request. The build then clusters with meshoptimizer's meshlets (which the LOD generator expects to work from) and generates a full LOD DAG before encoding:

```cpp
FRealtimeMeshNaniteBuildRequest Request = FRealtimeMeshNaniteBuildRequest::FromRawMesh(Vertices, Normals, UVChannels, Colors, Triangles);
Request.bBuildLODs = true;
Request.LODSettings.MaxLODs             = 10;     // hard ceiling on LOD count
Request.LODSettings.TargetPartitionSize = 8;      // clusters per partition
Request.LODSettings.LODReductionFactor  = 0.5f;   // each LOD targets half the triangles

FRealtimeMeshNaniteResourcesPtr Resources = BuildNaniteResources(Request);
```

`FRealtimeMeshNaniteLODBuildSettings` also exposes the simplifier controls: `MinClustersToContinue`, `ProgressFloor` (stop when a pass is no longer meaningfully reducing cluster count), `PositionWeldEpsilon` (welding across cluster seams), `TargetErrorFractionPerLOD` (default `0.01`: pass N may simplify up to N times this fraction of the mesh's radius), and the attribute error weights `NormalWeight` (default `0.5`), `UVWeight` (`0.1`), and `ColorWeight` (`0.0`).

`ARealtimeMeshExample_Nanite_HierarchicalLODs` (`Source/RealtimeMeshNaniteExamples/`) builds a dense UV sphere this way.

## Step by step

The one-call build runs four steps you can also call yourself, for example to look at the clusters or to edit them before encoding (see [Culling bounds](#culling-bounds-for-world-position-offset)). These come from `RealtimeMeshNaniteBuilder.h` and `RealtimeMeshNaniteLODBuilder.h`:

1. Create a working mesh: `FRealtimeMeshNaniteMesh::CreateFromRawMesh` clusters in triangle order, `CreateFromRawMeshOptimized` makes meshlets.
2. Optionally generate LODs with `BuildHierarchicalLODs`.
3. Encode with `BuildRealtimeNaniteMesh`, which returns the resources.
4. Apply them with `SetNaniteResources`.

```cpp
FRealtimeMeshNaniteMesh NaniteMesh = FRealtimeMeshNaniteMesh::CreateFromRawMeshOptimized(
    Vertices, Normals, UVChannels, Colors, Triangles);
BuildHierarchicalLODs(NaniteMesh, LODSettings);

FRealtimeMeshNaniteResourcesPtr Resources = BuildRealtimeNaniteMesh(NaniteMesh, BuildSettings);
if (Resources.IsValid())
{
    RealtimeMesh::Nanite::SetNaniteResources(RealtimeMesh, MoveTemp(Resources));
}
```

`BuildMinimalHierarchy` and `BuildLODAwareHierarchy` are optional: the encoder builds its own hierarchy, and calling them doesn't change the result. They fill `HierarchyNodes` for code that wants to inspect it.

These steps check their input too, and log a warning when they refuse it:

- `CreateFromRawMesh` and `CreateFromRawMeshOptimized` take the per-triangle material indices as an optional last argument. They return an empty mesh when an index is outside 0 to 63, a triangle names a vertex that doesn't exist, or a position isn't a finite number.
- `BuildHierarchicalLODs` returns false and leaves the mesh as it was for LOD settings a build request would reject (see above), or for clusters that use material 64 or more.
- `BuildRealtimeNaniteMesh` returns null for a mesh that doesn't pass `HasValidMeshData`, for example one where a cluster names a child cluster that isn't in the mesh.

To cancel these steps from another thread, point `CancelFlag` in `FRealtimeMeshNaniteBuildSettings` and `FRealtimeMeshNaniteLODBuildSettings` at a `std::atomic<bool>` and set it. If you already have an `FRealtimeMeshCancellationToken`, `Token.GetFlag()` gives you the flag it sets. A cancelled `BuildHierarchicalLODs` returns false and leaves the mesh as it was; a cancelled encode returns null.

## Meshes that change often

Nanite resources are immutable once built, so a changing mesh means rebuilding and reapplying them each time. Build these off the game thread with `BuildAndApplyNaniteResourcesAsync`, so the game thread only pays for copying the arrays.

`ARealtimeMeshExample_Nanite_FrequentUpdates` does this at three rates (every frame, every 5 frames and every 30 frames) and logs how long each update takes on the game thread.

## Building clusters by hand

For complete control you can author clusters directly on a `FRealtimeMeshNaniteMesh`, adding `FRealtimeMeshNaniteCluster` entries and filling in their vertices, normals, colors, UVs, indices, and per-material ranges yourself, instead of going through `CreateFromRawMesh`. A cluster holds at most 128 triangles and 256 vertices. Its material ranges have to cover its triangles in order from the first, longest range first; `SortMaterialRangesByLength()` reorders them (and the indices) that way. Call `UpdateBounds()` on each cluster you build, because the encoder refuses a cluster without bounds. `HasValidMeshData()` logs the first thing that is wrong with a cluster or a mesh.

This is an advanced path. `ARealtimeMeshExample_Nanite_ManualClusters` has a worked example building multi-cluster and multi-material-range meshes.

## Culling bounds for World Position Offset

Nanite culls each cluster against a box built from its vertices. A material that moves vertices with World Position Offset (WPO) can push the surface outside that box, and Nanite then culls clusters that should be on screen. The usual symptom is geometry popping or vanishing as the camera moves.

If you know how far the material can move the surface, give each cluster a larger culling box with `SetCullingBounds`:

```cpp
for (FRealtimeMeshNaniteCluster& Cluster : NaniteMesh.Clusters)
{
    FBounds3f Box = Cluster.GetBounds();
    Box.Max.Z += MaxDisplacement;   // how far the WPO material can raise the surface
    Cluster.SetCullingBounds(Box);
}
```

Call it after the clusters exist and before `BuildRealtimeNaniteMesh`, so this needs the [step by step](#step-by-step) build. A few things to know:

- The box only affects culling. Vertex precision still comes from the vertex bounds, so a large box costs nothing in quality.
- The box is combined with the vertex bounds, so it can only make the culling area bigger, never smaller.
- `BuildHierarchicalLODs` carries the boxes up to the coarser LODs it generates, so you can author them on the LOD0 clusters and generate LODs afterwards.
- `ClearCullingBounds` removes the box, and `HasAuthoredCullingBounds` tells you whether a cluster has one.

## Limits

A few things work differently from a Nanite static mesh. Read these before you rely on Nanite for a shipping feature.

- **Ray tracing uses the regular LODs.** Hardware ray tracing (ray traced shadows and reflections, and Lumen's hardware ray tracing mode) sees a Realtime Mesh drawn through Nanite as its regular buffer sets, drawn with the slot materials, the same way a Nanite static mesh uses its fallback mesh. So keep regular geometry on the mesh next to the Nanite data if it should appear in ray tracing, with `bGenerateRayTracingGeometry` left on in its buffer set config (it is on by default); a mesh that only has Nanite data isn't in ray tracing at all. A mesh drawn through Nanite is submitted to ray tracing every frame; it isn't cached the way a Static buffer set drawn without Nanite can be. Three console variables leave these meshes out: `r.RayTracing.Geometry.RealtimeMeshes 0` (every Realtime Mesh), `r.RayTracing.Geometry.NaniteProxies 0` (every Nanite mesh's fallback) and `r.RayTracing.Geometry.StaticMeshes 0` (the engine counts every mesh drawn through Nanite as a static mesh here). With the engine's Nanite ray tracing turned on (`r.RayTracing.Nanite.Mode` other than 0) they are left out too, because that mode traces the Nanite data itself, and runtime Nanite data has nothing it can use. Lumen's software ray tracing works in every case, as long as the mesh has a [distance field](../distance-fields/) and [Lumen cards](../lumen-cards/).
- **Where Nanite is off, the regular LODs draw.** Nanite data is only used where Nanite renders: on platforms that support it, with `r.Nanite` on. Everywhere else the component draws the mesh's regular buffer sets instead. If you want the mesh to show up on those platforms too, keep regular geometry on it next to the Nanite data. A mesh that only has Nanite data draws nothing there.
- **Materials.** Nanite draws opaque and masked materials only. If any material on the component is something else (translucent, for example, or the Single Layer Water shading model), the whole component draws its regular LODs instead, and development builds log a warning naming the component under `LogRealtimeMesh`. A material's Nanite override material, set in its Nanite settings, is used when the mesh draws through Nanite, the same as for static meshes (unless `r.Nanite.MaterialOverrides` is 0). Ray tracing still uses the slot material itself, as for a static mesh's fallback mesh.
- **Packaged games on a stock engine keep everything in memory.** Outside the editor, the stock engine can only stream Nanite pages from cooked files, so `BuildNaniteResources` and `BuildRealtimeNaniteMesh` build every mesh `FullyResident` in a packaged game, whatever `Residency` you ask for. Every page then stays in memory, so a mesh with LODs uses more memory than it does in the editor. A failed build returns null, so check it before you apply it, as shown above.

## Examples

The Nanite example actors live in the `RealtimeMeshNaniteExamples` module. See [Examples](../../examples/#nanite-pro) for the full list.
