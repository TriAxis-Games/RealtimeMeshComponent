---
title: Levels of Detail
description: Adding and configuring LODs on a Realtime Mesh. Screen sizes, visibility, per-LOD buffer sets, and removing LODs.
---

Every Realtime Mesh has at least one LOD, LOD 0. You can add more so the renderer swaps to cheaper geometry as the mesh gets smaller on screen.

LODs are completely independent of each other. Each holds its own buffer sets and sections, so a detailed LOD can be organised entirely differently from a distant one.

This page covers the LOD API on `URealtimeMesh`. For where LODs sit in the object model, see [Structure](../structure/).

The example throughout is `ARealtimeMeshExample_Simple_LODs` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_LODs.cpp`), which builds four LODs as differently rotated and coloured boxes so you can actually see the switches happen.

## LOD config

`FRealtimeMeshLODConfig` (in `Public/Core/RealtimeMeshLODConfig.h`) is small:

```cpp
struct FRealtimeMeshLODConfig
{
    bool  bIsVisible;   // default true
    float ScreenSize;   // default 0.0
};
```

- **`ScreenSize`** is the size on screen below which this LOD takes over from the more detailed one before it. Screen size is how much of the screen the mesh's bounds fill, as a fraction, the same measure static mesh LODs use. A LOD draws from the next LOD's screen size up to its own, so each LOD after the first wants a smaller number than the one before it.
- **`bIsVisible`** turns the whole LOD off.

The constructor takes the screen size, so `FRealtimeMeshLODConfig(0.5f)` is all you usually need.

The most detailed LOD that draws has no upper limit: it is used however big the mesh gets on screen. That makes LOD 0's own screen size unused. The common mistake is to give LOD 0 a screen size and expect the mesh to switch away from it there; set LOD 1's screen size instead.

Only LODs that draw something take part. A LOD that draws nothing (it is hidden, or has no buffer sets or sections to draw) is skipped: the LOD before it covers its range. If LOD 0 draws nothing, the first LOD that does is used up close. This is the same for Static and Dynamic buffer sets, for ray tracing, and for each instance of an [instanced component](../instancing/).

## Adding and configuring LODs

LOD 0 always exists, so you reconfigure it with `UpdateLODConfig` rather than add it. Then add the rest with progressively smaller screen sizes:

```cpp
URealtimeMeshSimple* RealtimeMesh =
    GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
RealtimeMesh->SetupMaterialSlot(0, "PrimaryMaterial");

// LOD 0 already exists. Its screen size isn't used, so there is nothing to set on it here.
for (int32 LODIndex = 0; LODIndex < 4; LODIndex++)
{
    // Add LODs 1 to 3 with shrinking screen sizes: 0.5, 0.25, 0.125.
    if (LODIndex > 0)
    {
        RealtimeMesh->AddLOD(FRealtimeMeshLODConfig(FMath::Pow(0.5f, LODIndex)));
    }

    // ...build this LOD's geometry (below)...
}
```

The calls you need, all Blueprint callable (see `Public/RealtimeMesh.h`):

- `FRealtimeMeshLODKey AddLOD(const FRealtimeMeshLODConfig& Config)` appends a LOD and returns its key.
- `void UpdateLODConfig(FRealtimeMeshLODKey LODKey, const FRealtimeMeshLODConfig& Config)` changes an existing one. This is how you configure LOD 0 (to hide it, say), since you cannot add it.
- `void RemoveTrailingLOD()` removes the last LOD. Call it repeatedly to shorten the chain. There is no remove-by-index, because LODs have to stay contiguous from 0.

On Simple, Procedural and Dynamic meshes, `GetLODs()` (C++ only) lists the LODs you currently have.

## Geometry per LOD

Buffer sets are keyed by LOD, so you fill each LOD by creating buffer sets against that LOD's key. In the example, each LOD gets its own box:

```cpp
FRealtimeMeshStreamSet StreamSet;
URealtimeMeshBasicShapeTools::AppendBoxMesh(
    StreamSet, FVector3f(100.0f, 100.0f, 100.0f), Transforms[LODIndex], 0, Colors[LODIndex]);

// Buffer sets are keyed per LOD.
RealtimeMesh->CreateBufferSet(FRealtimeMeshBufferSetKey::Create(LODIndex, FName("Box")), MoveTemp(StreamSet));
```

Each box's single section draws with material slot 0, the slot of poly group 0, so there is nothing else to set up. See [Basic Shapes](../../mesh-tools/basic-shapes/) for `AppendBoxMesh`.

Because each LOD's buffer sets are independent, nothing forces them to match. A detailed LOD might use several buffer sets and sections while a cheap one collapses to a single section. `GetBufferSets(LODKey)` lists what a given LOD has.

See [Buffer Sets & Sections](../sections/) for that API and [Materials](../materials/) for slot setup.
