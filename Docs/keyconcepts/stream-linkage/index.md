---
title: Stream Linkage
description: Tie several streams together so that resizing one resizes them all.
---

Your positions, normals, UVs, and colors all need to stay the same length. Add a vertex and you need a new row in every one of them.

A stream linkage (`FRealtimeMeshStreamLinkage`) does that bookkeeping. Bind a group of [streams](../streams/) to one, and any operation that changes the size of one of them changes all of them. You add a vertex once, then fill in only the attributes you care about. The rest get a default value.

A linkage holds raw pointers to the streams it binds, so keep each bound stream where it is while it is linked. A stream leaves its linkage when it is destroyed, and a linkage that is destroyed first releases its streams. The linkage itself cannot be copied or moved.

The [local mesh builder](../mesh-local-builder/) sets one up for you. You only create one by hand when managing your own streams.

## Creating a stream linkage

```cpp
using namespace RealtimeMesh;

// Our position stream.
FRealtimeMeshStream PositionStream = FRealtimeMeshStream::Create<FVector3f>(FRealtimeMeshStreams::Position);

// Our tangents stream, at normal precision.
FRealtimeMeshStream TangentsStream =
    FRealtimeMeshStream::Create<FRealtimeMeshTangentsNormalPrecision>(FRealtimeMeshStreams::Tangents);

// The linkage that will tie them together.
FRealtimeMeshStreamLinkage VerticesLinkage;

// Bind positions, with a default row value of zero.
// We can build the default directly because we know the type.
VerticesLinkage.BindStream(PositionStream, FRealtimeMeshStreamDefaultRowValue::Create(FVector3f::ZeroVector));

// Bind tangents. Here we pass the value we want plus the stream's storage layout, so the
// conversion to packed form happens once and the result is copied into each new row.
VerticesLinkage.BindStream(TangentsStream, FRealtimeMeshStreamDefaultRowValue::Create(
    FRealtimeMeshTangentsNormalPrecision(FVector3f::ZAxisVector, FVector3f::XAxisVector),
    TangentsStream.GetLayout()));

// Builders make the streams easier to work with.
TRealtimeMeshStreamBuilder<FVector3f> PositionBuilder(PositionStream);
TRealtimeMeshStreamBuilder<FRealtimeMeshTangentsHighPrecision, FRealtimeMeshTangentsNormalPrecision> TangentsBuilder(TangentsStream);

// Adding to positions also grows tangents to match, filled with the default.
// It doesn't matter which linked stream you call Add on, they all resize together.
int32 Index = PositionBuilder.Add(FVector3f(1, 0, 0));

// Now set the tangent for that row by index.
// Do NOT call Add on the tangents builder to set this value. That would add another
// row to every linked stream instead of filling the one you just created.
TangentsBuilder[Index] = FRealtimeMeshTangentsHighPrecision(FVector3f(0, 1, 0), FVector3f(0, 0, 1));
```

## Adding many rows at once

If you know how many rows you need, the batch API is much faster than adding them one at a time:

```cpp
// Add 100 rows to every linked stream, filled with each stream's default value.
// Returns the index of the first new row.
int32 Start = VerticesLinkage.AddRowsDefaulted(100);

// Or add 100 uninitialised rows, if you're about to write every one of them anyway.
int32 StartRaw = VerticesLinkage.AddRowsUninitialized(100);

// Force every linked stream to an exact row count, growing or shrinking as needed.
VerticesLinkage.SetNumRows(64);

// Remove a run of rows from every linked stream at once.
VerticesLinkage.RemoveRows(/* StartIdx */ 10, /* Count */ 5);

// Reserve capacity across every linked stream.
VerticesLinkage.ReserveRows(256);
```

## Binding a stream that already has data

A stream you bind takes on the row count of the streams already in the linkage. If it is shorter, the new rows get its default value. If it is longer, the extra rows are dropped, and a warning is logged so the lost data doesn't go unnoticed. Bind the stream that defines the row count (usually positions) first.

## Assigning to a linked stream

Assigning one stream to another (`LinkedStream = OtherStream`, or with `MoveTemp`) copies the data in but keeps `LinkedStream` in its linkage. The copied data is then fitted to the linkage's row count, the same way `BindStream` does it: padded with the default value, or cut down with a warning.

The stream you move from is left empty and unlinked, with no key or layout, as if it had just been default constructed.
