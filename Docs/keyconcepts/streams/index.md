---
title: Streams
description: The core data type in RMC. What streams hold, how to create one, and the helpers you get.
---

A stream is one column of mesh data. All the positions live in one stream, all the normals in another, all the triangle indices in a third.

Technically, `FRealtimeMeshStream` holds a single data type such as `FVector3f` or `FColor`, and each row can hold between 1 and 8 of them. That row-of-several arrangement is what lets a single texcoord stream carry all 8 UV channels at once.

You usually wrap a stream in a [stream builder](../stream-builder/) and keep it in a [stream set](../stream-set/).

Streams live in the `RealtimeMesh` namespace, declared in `Core/RealtimeMeshDataStream.h`.

## Stream keys

Every stream is identified by an `FRealtimeMeshStreamKey`: a name, plus whether it is `Vertex` or `Index` data (`ERealtimeMeshStreamType`).

You rarely need to spell these out. The ones RMC knows about are collected on `FRealtimeMeshStreams`:

* `FRealtimeMeshStreams::Position` (Vertex) is the vertex positions
* `FRealtimeMeshStreams::PositionPrev` (Vertex) holds the positions from before the last update that moved the vertices. Add it, the same size as Position, and RMC keeps it filled for you, which gives a deforming mesh motion vectors. UE 5.6 and later only; UE 5.5 ignores it.
* `FRealtimeMeshStreams::Tangents` (Vertex) holds both the normal (Tangent-Z) and the tangent (Tangent-X)
* `FRealtimeMeshStreams::TexCoords` (Vertex) holds 1 to 8 UV channels
* `FRealtimeMeshStreams::Color` (Vertex) is vertex color
* `FRealtimeMeshStreams::Triangles` (Index) is the triangle index list
* `FRealtimeMeshStreams::PolyGroups` (Index) holds one group number per triangle
* `FRealtimeMeshStreams::PolyGroupSegments` (Index) is another way to give poly groups: one `FRealtimeMeshPolygonGroupRange` row (first triangle, triangle count, group number) per run of triangles, instead of a number for every triangle

You may also come across `DepthOnlyTriangles` and `DepthOnlyPolyGroups`. They are deprecated: a stream with one of those keys is stored and saved with the mesh, but nothing draws it, so there is no reason to fill one.

## Formats the GPU draws from

A stream can be stored in several formats, but the GPU only draws from some of them:

* Position: `FVector3f`
* Tangents: `FPackedNormal` or `FPackedRGBA16N`
* TexCoords: `FVector2f` or `FVector2DHalf`
* Color: `FColor`
* Triangles: 16-bit or 32-bit indices

The builders log a warning, once per stream and format, when a stream is in a format the GPU doesn't draw from. The common mistake is tangents stored as `FVector4f` or colors as `FLinearColor`, which draw with wrong normals or colors. `FRealtimeMeshStreamSchema::Find(Key)` lists the valid formats of each standard stream in C++.

## Creating a stream

```cpp
using namespace RealtimeMesh;

// A stream with the key `Vertex:Position`, holding FVector3f.
FRealtimeMeshStream PositionStream = FRealtimeMeshStream::Create<FVector3f>(FRealtimeMeshStreams::Position);
```

## Adding data in bulk

```cpp
// Say you already have an array of positions from somewhere.
TArray<FVector3f> IncomingData;

// Append copies the whole thing in one go.
PositionStream.Append(IncomingData);
```

`Append` accepts a `TArray`, a `TArrayView`, an initializer list, or another `FRealtimeMeshStream`.

## Other helpers

```cpp
// Fill 20 rows starting at index 10 with a value.
PositionStream.FillRange(10, 20, FVector3f(0, 0, 1));

// Zero 20 rows starting at index 10.
PositionStream.ZeroRange(10, 20);

// Reserve space for 128 rows up front, to avoid repeated reallocation.
PositionStream.Reserve(128);
```

The stream also has `Num`, `SetNumUninitialized`, `SetNumZeroed`, `AddUninitialized`, `AddZeroed`, `RemoveAt`, `Empty`, `Shrink`, and `ConvertTo` (change the stored format). For everyday mesh building, use a [stream builder](../stream-builder/).
