---
title: Local Mesh Builder
description: A helper for building meshes in the common vertex format. Vertices, tangents, UVs, colors, and triangles all in one place.
---

`TRealtimeMeshBuilderLocal` is the builder you will use most.

Instead of juggling a [stream builder](../stream-builder/) per stream and a [linkage](../stream-linkage/) to keep them the same length, the local builder does it for you. It owns the position, tangent, tex coord, color, triangle, and poly group builders, keeps the vertex streams locked together, and gives you a single `AddVertex` and `AddTriangle` interface.

It targets Unreal's local vertex factory, the format ordinary rendered meshes use. You pick the storage formats through template parameters, and it converts between those and the types you write in your own code.

```cpp
template <
    typename IndexType = uint32,                   // uint16 or uint32
    typename TangentElementType = FPackedNormal,   // FPackedNormal or FPackedRGBA16N
    typename TexCoordElementType = FVector2DHalf,  // FVector2f or FVector2DHalf
    int32 NumTexCoords = 1,                        // how many UV channels, 1 to 8
    typename PolyGroupIndexType = uint16>          // poly group index storage
struct TRealtimeMeshBuilderLocal;
```

Smaller types mean less memory and faster rendering. `uint16` indices only address 65,536 vertices though, so use `uint32` for anything larger. A `uint16` builder doesn't widen for you: an index above 65,535 is clamped to 65,535, with a warning, and the triangle comes out wrong.

Every parameter has a default, so `TRealtimeMeshBuilderLocal<> Builder(StreamSet);` gives you 32-bit indices, packed normals, half precision UVs and one UV channel. The examples write all four out, to show what each one picks.

## Creating one

```cpp
using namespace RealtimeMesh;

// The builder writes into a stream set. Position and Triangles are created straight away,
// the optional streams as you enable them.
FRealtimeMeshStreamSet StreamSet;
TRealtimeMeshBuilderLocal<uint16, FPackedNormal, FVector2DHalf, 1> Builder(StreamSet);

Builder.EnableTangents();
Builder.EnableTexCoords();
Builder.EnableColors();
Builder.EnablePolyGroups();

// AddVertex returns a handle you chain attribute setters onto. It converts to the vertex index.
const int32 V0 = Builder.AddVertex(FVector3f(-50.0f, 0.0f, 0.0f))
    .SetNormalAndTangent(FVector3f(0.0f, -1.0f, 0.0f), FVector3f(1.0f, 0.0f, 0.0f))
    .SetColor(FColor::Red)
    .SetTexCoord(FVector2f(0.0f, 0.0f));
// ...V1 and V2 the same way...

// Three vertex indices, optionally tagged with a poly group.
Builder.AddTriangle(V0, V1, V2, 0);
```

The [Quickstart](../../quickstart/) builds a complete triangle this way, matching `ARealtimeMeshExample_Simple_HelloTriangle`.

For boxes, grids and spheres you don't need to place vertices at all: see [Basic Shapes](../../mesh-tools/basic-shapes/). Only create the builder after adding them, since a stream set can't be bound to the builder and a shape function at the same time.

## What else it can do

Beyond `AddVertex` and `AddTriangle`, you get what you would expect:

* **Ask what's enabled** with `HasTangents`, `HasTexCoords`, `HasVertexColors`, `HasPolyGroups`, and `NumTexCoordChannels`.
* **Reserve or resize** with `ReserveNumVertices`, `ReserveAdditionalVertices`, `SetNumVertices`, and the matching triangle versions. Worth doing if you know your vertex count up front.
* **Edit an existing vertex** with `EditVertex(Index)`, or set one attribute at a time with `SetPosition`, `SetNormalAndTangent`, `SetColor`, `SetTexCoord`, and friends.
* **Pick up existing data.** Point it at a stream set that already has streams and it uses them. A stream in another format that is valid for it (for example `FVector3d` positions, `FLinearColor` colors or `FVector2d` UVs) is converted to the builder's own format. A triangle stream with one index per row, as in some older saves, is laid out as three indices per row.

If your mesh format is not known until runtime, use `FRealtimeMeshDynamicBuilder` instead. See [Stream Builder](../stream-builder/).

For deforming meshes, see [motion vectors](../../component-core/updating-mesh-data/#motion-vectors-for-deforming-meshes).
