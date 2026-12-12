---
title: Distance Fields
description: Generate a signed distance field for a RealtimeMesh at runtime, on the GPU or CPU, so Lumen, distance field shadows, and DFAO work on dynamic geometry.
---

A mesh distance field is a volume that stores, for every point in a grid, how far away the mesh surface is. Unreal uses it for Lumen global illumination, distance field soft shadows, and distance field ambient occlusion.

Static meshes get theirs at cook time. A Realtime Mesh has to build one at runtime, from whatever geometry it is currently holding.

RMC generates distance fields with the standalone `RealtimeMeshSDF` module and applies them through `RealtimeMeshExt`. There are three ways in, from most convenient to most controllable.

## What you need first

- **Generate Mesh Distance Fields** has to be enabled in Project Settings, under Engine, Rendering. Without it the engine allocates no distance field atlas and anything you apply is quietly ignored.
- Nothing else. Generation runs on the GPU when there is one, and on the CPU when there isn't (under `-NullRHI`, or on a dedicated server).

## The easy way: URealtimeMeshSDFLibrary

`URealtimeMeshSDFLibrary` (in `RealtimeMeshExt`, header `RealtimeMeshSDFLibrary.h`) is the one-call option. It reads the mesh's geometry, generates the field, packs it into the engine's format, and applies it through the standard `SetDistanceField` path, so Lumen, distance field shadows, and DFAO all pick it up.

Generation is explicit and on demand. Nothing happens until you ask, and nothing updates by itself when you change the mesh later.

It works on any managed mesh: Simple, Procedural, or Dynamic. You pass the mesh and an `FRealtimeMeshBufferSetKey`. Every entry point exists as a C++ `Async` function returning a `TFuture`, and as a Blueprint callable function that reports completion through a callback. Call them from the game thread; they complete on the game thread.

```cpp
#include "RealtimeMeshSDFLibrary.h"

// Mesh is a URealtimeMeshSimple* (or any URealtimeMeshManaged*), Key names one of its buffer sets.
URealtimeMeshSDFLibrary::GenerateAndApplyDistanceFieldAsync(Mesh, Key, /*ResolutionScale*/ 1.0f)
    .Next([](ERealtimeMeshProxyUpdateStatus Status)
    {
        UE_LOG(LogTemp, Log, TEXT("Distance field done (status %d)."), static_cast<int32>(Status));
    });
```

`ResolutionScale` is the engine's `DistanceFieldResolutionScale`, where 1 is default detail and higher means finer. It has to be above 0: a scale of 0 or less logs a warning and generates nothing. The field is sized the same way the engine sizes its own, and gets the exterior band added automatically, so it matches a baked static mesh distance field at the same scale.

### Which geometry is used

A mesh has one distance field, so it has to cover all of the mesh that is drawn. The key you pass picks a LOD (usually LOD 0), and the field is built from **the visible sections of every buffer set in that LOD**, not just the buffer set the key names. The key still has to name a buffer set that exists; if it doesn't, the call fails.

In detail:

- Only triangles inside a section's range count. A buffer set with no sections (one kept only for collision, for example) adds nothing.
- A hidden section (`bIsVisible` off) adds nothing. Show it and ask again to include it.
- A section that casts no shadow, or that only draws in the depth and shadow passes, still counts. That matches the engine, which builds a static mesh's distance field from every section whatever its shadow setting. To keep a mesh out of distance field shadows and ambient occlusion, turn off **Affect Distance Field Lighting** on the component instead.
- Vertices that no counted triangle uses are left out, so they don't stretch the field.
- If nothing is visible, the call fails.

Positions can be stored in any format the mesh can convert to float3 (float or double), and triangles as 16 or 32-bit indices, three per row or one. Anything else fails the call with a warning.

### GPU or CPU

The library uses the GPU whenever a rendering GPU is available, and the CPU otherwise, so the same code works in the editor, in a packaged game, in headless automation, and on a dedicated server. The CPU is slower on big meshes but needs nothing from the renderer.

To choose yourself, set the console variable `r.RealtimeMesh.SDF.Device`:

- `0` (the default): GPU when there is one, CPU otherwise.
- `1`: always the CPU, for example to keep the GPU free.
- `2`: always the GPU. Calls fail (with an error in the log) when there is no GPU.

The two give the same field, give or take rounding.

### Skipping the upload

The `...FromResident` variants build the field from the vertex and index buffers the mesh already has on the GPU for drawing, instead of uploading the geometry again:

```cpp
URealtimeMeshSDFLibrary::GenerateAndApplyDistanceFieldFromResidentAsync(Mesh, Key, 1.0f);
```

They use exactly the same geometry as `GenerateAndApplyDistanceFieldAsync`, so the two give the same field. The GPU buffers can only be read whole, so they are used when the work runs on the GPU and what is drawn is one buffer set's whole buffers: one buffer set with geometry in the LOD, every triangle in a visible section, every vertex used. Otherwise these functions do exactly what `GenerateAndApplyDistanceFieldAsync` does.

When they do read the GPU buffers, the mesh has to be drawn already, because those buffers belong to its render proxy. If it has no render proxy yet, the call logs a warning, completes with `NoProxy` and stores nothing. For a mesh that isn't on screen yet, use `GenerateAndApplyDistanceFieldAsync`, which keeps the result until the mesh draws.

Both variants also have Blueprint callable and non-`Async` forms (`GenerateAndApplyDistanceField` and `GenerateAndApplyDistanceFieldFromResident`) that report completion through a `FRealtimeMeshManagedCompletionCallback`.

### When you ask again before the last one finished

Only the newest request for a mesh is applied. If you ask for a distance field while an older distance field request for the same mesh is still running, the older one is thrown away when it finishes: it applies nothing and completes with `Superseded`. That way a slow, older result never overwrites a newer one.

A result is applied even if you changed the mesh while it was being generated. So after you edit the mesh, ask again; the new request replaces the old one.

### What the status means

- `Updated`: the distance field was applied.
- `Superseded`: a newer request replaced this one, and nothing was applied.
- `NoProxy`: nothing was applied (the input was invalid, generation failed, or the mesh was destroyed first; the log says which), or the mesh has no render proxy yet. In that last case the field is still stored on the mesh and used once the mesh is drawn.

## Applying data you already have

If you already have a distance field volume, from your own pipeline or from the low-level generator below, apply it directly. This works on any managed mesh (Simple, Procedural, Dynamic):

```cpp
FRealtimeMeshDistanceField DistanceField(VolumeData);   // from an FDistanceFieldVolumeData
Mesh->SetDistanceField(MoveTemp(DistanceField));
// ...or Mesh->ClearDistanceField(); to remove it.
```

`FRealtimeMeshDistanceField` (header `Mesh/RealtimeMeshDistanceField.h`) is RMC's serializable wrapper around the engine's sparse distance field volume. It constructs from an `FDistanceFieldVolumeData` and can hand rendering data back.

`SetDistanceField` returns a `TFuture<ERealtimeMeshProxyUpdateStatus>`, has a callback version, and has a matching `ClearDistanceField`.

## The low-level generator: RealtimeMesh::SDF

The `RealtimeMeshSDF` module generates the raw volume, with no dependency on Realtime Mesh. Its API is in the `RealtimeMesh::SDF` namespace (headers `RealtimeMeshSDFGenerator.h`, `RealtimeMeshSDFGenerate.h`, and others).

You feed it a `FSdfMeshInputCPU` (positions plus a flat `uint32` index list) and a `FSdfBuildParams`, and get back a `FSdfVolume`:

```cpp
#include "RealtimeMeshSDFGenerator.h"

using namespace RealtimeMesh;

SDF::FSdfBuildParams Params;
Params.ResolutionMode = SDF::ESdfResolutionMode::Auto;  // engine-matching sizing plus exterior band
Params.ResolutionScale = 1.0f;                          // in Auto mode, the DistanceFieldResolutionScale
Params.bComputeSign = true;                             // false gives an unsigned distance field
Params.Precision = SDF::ESdfPrecision::Float32;

SDF::FSdfMeshInputCPU Input;
Input.Positions = Positions;   // TArrayView<const FVector3f>
Input.Indices   = Indices;     // TArrayView<const uint32>, 3 per triangle

// GPU path. Returns immediately, the future completes after readback.
SDF::GenerateDistanceField(Input, Params).Next([](SDF::FSdfVolume Volume)
{
    if (Volume.IsValidVolume()) { /* pack and apply, or inspect */ }
});
```

The generation entry points, all in `RealtimeMesh::SDF`:

- `GenerateDistanceField(FSdfMeshInputCPU, FSdfBuildParams)` is the GPU path, returning a `TFuture<FSdfVolume>`. The portable choice for any mesh source.
- `GenerateDistanceFieldCPU(...)` runs entirely on the CPU with no rendering context, synchronously. Call it from a worker thread for background or asset load use. `GenerateDistanceFieldCPUAsync(...)` wraps it on the thread pool.
- `GenerateDistanceField(FSdfMeshInputGPU, ...)` builds from buffers already on the GPU, with no re-upload.
- `Generate(FSdfMeshInputCPU, FSdfGenerateRequest)` (header `RealtimeMeshSDFGenerate.h`) is the unified request. Ask for a distance field, or cards, or both, choosing CPU or GPU. When you ask for both, the SDF volume is built once and shared.

On failure every variant still completes, but with an invalid volume. Check `FSdfVolume::IsValidVolume()`.

### FSdfBuildParams settings that matter

- `ResolutionMode`. `Auto` (the default) works out the resolution from mesh size the same way Unreal does, and adds the exterior band. `Explicit` uses exactly the `Resolution` and `Bounds` you give it.
- `ResolutionScale`, `VoxelDensity`, and `MaxResolution` are the Auto mode sizing knobs. `ResolutionScale` is the engine's `DistanceFieldResolutionScale`.
- `Resolution` is the exact voxel grid size, used only in `Explicit` mode.
- `Bounds` and `BoundsPadding` let you supply explicit world space bounds, or leave `Bounds` invalid to fit them automatically and pad.
- `bComputeSign`. Set false for an unsigned field.
- `Precision`. `Float32` (default) or `Float16` storage.

Once you have a volume, pack it into engine data with `SDF::PackToDistanceFieldVolumeData(Volume, MeshBounds, OutData)` (header `RealtimeMeshSDFPacker.h`), wrap it in a `FRealtimeMeshDistanceField`, and apply it as above. `URealtimeMeshSDFLibrary` does all of that for you.

### GPU or CPU?

- **GPU** (`GenerateDistanceField`) is much faster and the right choice for anything interactive, but it needs a real rendering context and cannot run under `-NullRHI`.
- **CPU** (`GenerateDistanceFieldCPU`) needs no rendering context, which makes it the choice for background threads and asset loading. It is slower than the GPU path on large volumes.
- `Generate` with a request lets you pick per call. `URealtimeMeshSDFLibrary` uses it and picks for you.

## Examples

- **`ARealtimeMeshExample_Simple_DistanceField`** (`Source/RealtimeMeshProExamples/Private/Simple/`) builds a box, generates a GPU distance field with the low-level `SDF::GenerateDistanceField`, draws a colour-coded slice (red inside, green outside), and can apply the field, the cards, or the full Lumen setup through `URealtimeMeshSDFLibrary`.
- **`ARealtimeMeshExample_Simple_DistanceFieldProfile`** times CPU versus GPU generation on a high-poly sphere at the grid resolution you set (`GridResolution`, 64 by default).
