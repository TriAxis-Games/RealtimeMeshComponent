---
title: Converting Dynamic & Procedural Meshes
description: One-shot conversion between a RealtimeMesh and Geometry Scripting's UDynamicMesh, and moving ProceduralMeshComponent content over.
---

`URealtimeMeshDynamicMeshConverter` copies geometry between Geometry Scripting's `UDynamicMesh` (`UE::Geometry::FDynamicMesh3`) and RMC. It lives in the Pro `RealtimeMeshExt` module (see the [section overview](../) for the `Build.cs` dependency).

This is a **one-shot** snapshot. For a Realtime Mesh that stays in sync with a `UDynamicMesh` as you edit it, use [RealtimeMeshDynamic](../../mesh-types/realtime-mesh-dynamic/).

## DynamicMesh to RealtimeMesh

At the stream set level, `CopyStreamSetFromDynamicMesh` reads a `FDynamicMesh3` into a stream set:

```cpp
#include "RealtimeMeshDynamicMeshConverter.h"
#include "RealtimeMeshSimple.h"

using namespace RealtimeMesh;

FRealtimeMeshStreamSet StreamSet;

FStreamSetDynamicMeshConversionOptions Options;
Options.bWantNormals     = true;
Options.bWantTangents    = true;
Options.bWantUVs         = true;
Options.bWantVertexColors = true;
Options.bWantMaterialIDs = true;   // split into sections, written as poly groups
Options.SectionSource    = ERealtimeMeshDynamicMeshSectionSource::MaterialID;   // or PolyGroup

URealtimeMeshDynamicMeshConverter::CopyStreamSetFromDynamicMesh(SourceDynamicMesh3, StreamSet, Options);

URealtimeMeshSimple* Mesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
const FRealtimeMeshBufferSetKey GroupKey = FRealtimeMeshBufferSetKey::Create(0, FName("FromDynamicMesh"));
Mesh->CreateBufferSet(GroupKey, MoveTemp(StreamSet));
```

Sections come from the mesh's **material IDs** by default, so a mesh with two materials becomes two sections, whatever its polygroups. Set `SectionSource` to `PolyGroup` to split by polygroup instead. The section IDs go into the stream set's `PolyGroups` stream, as 16-bit values when they all fit and 32-bit otherwise; appending IDs that don't fit to an existing 16-bit stream widens it. A mesh without a MaterialID attribute is one section and gets no `PolyGroups` stream (a `UDynamicMesh` always has the attribute; it adds one on every edit).

The Blueprint node **Copy Realtime Mesh From Dynamic Mesh** does the whole thing in one call. It takes a `UDynamicMesh`, a target `URealtimeMeshSimple`, and a `FRealtimeMeshDynamicMeshConversionOptions`, and gives you the mesh back with Success and Failure pins. The options choose the buffer set it writes (**Buffer Set**; left unset, it writes a buffer set named "Default" in LOD 0), which attributes to copy (**Want Normals** and the others), and the **Section Source**.

### Filtering and remapping (C++ only)

`FStreamSetDynamicMeshConversionOptions` has two C++-only `TFunction` hooks that transform the mesh as it is read:

```cpp
FStreamSetDynamicMeshConversionOptions Options;

// Drop triangles you don't want in the output.
Options.TriangleFilterFunction =
    [](const UE::Geometry::FDynamicMesh3& Mesh, int32 TriangleID)
    {
        return ShouldKeep(Mesh, TriangleID);   // return false to skip this triangle
    };

// Change each triangle's section ID, for example collapsing many groups into a few sections.
Options.PolyGroupRemapFunction =
    [](const UE::Geometry::FDynamicMesh3& Mesh, int32 SectionID)
    {
        return RemapSection(SectionID);   // gets the ID read from SectionSource, returns the one to use
    };
```

There is also `bAutoSortPolyGroupsIfNecessary`, on by default, which orders triangles by section so each section ends up contiguous, with its own vertices. RMC needs that to split them into sections cleanly.

## RealtimeMesh to DynamicMesh

`CopyStreamSetToDynamicMesh` writes a stream set into a `FDynamicMesh3`:

```cpp
UE::Geometry::FDynamicMesh3 OutMesh;

FStreamSetDynamicMeshConversionOptions Options;
const bool bAppend = false;   // true appends to OutMesh instead of replacing it

URealtimeMeshDynamicMeshConverter::CopyStreamSetToDynamicMesh(StreamSet, OutMesh, Options, bAppend);
```

The Blueprint node **Copy Realtime Mesh To Dynamic Mesh** takes a `URealtimeMeshSimple` and a target `UDynamicMesh`.

The stream set's `PolyGroups` stream becomes the dynamic mesh's polygroups and, when `SectionSource` is `MaterialID` (the default), its material IDs too, so converting back gives the same sections.

That final `bShouldAppendToExisting` parameter on the C++ functions lets you accumulate several conversions into one dynamic mesh. `CopyStreamSetFromDynamicMesh` can also tell you where each poly group ended up, through its optional `OutGroupRanges` map (`TMap<int32, FRealtimeMeshStreamRange>`).

## Blueprint nodes at a glance

| Node | Direction |
|------|-----------|
| `Copy Stream Set From Dynamic Mesh` | DynamicMesh to stream set |
| `Copy Stream Set To Dynamic Mesh` | stream set to DynamicMesh |
| `Copy Realtime Mesh From Dynamic Mesh` | DynamicMesh to RealtimeMesh |
| `Copy Realtime Mesh To Dynamic Mesh` | RealtimeMesh to DynamicMesh |

All four have Success and Failure execution pins.

## ProceduralMeshComponent

There is no PMC converter. To move PMC content over, swap the component for [RealtimeMeshProcedural](../../mesh-types/realtime-mesh-procedural/), which keeps PMC's API. If you need a PMC's geometry as a stream set, read its section arrays and feed them into a `TRealtimeMeshBuilderLocal` (see [Loading other formats](../loading-meshes/#loading-other-formats)).

## Related

- [Mesh Optimization](../mesh-optimization/) for cleaning up a converted stream set before rendering.
