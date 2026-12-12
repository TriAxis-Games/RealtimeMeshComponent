---
title: Basic Shapes
description: Add boxes, flat grids and spheres to a stream set with URealtimeMeshBasicShapeTools, from C++ or Blueprint, instead of placing every vertex yourself.
---

`URealtimeMeshBasicShapeTools` adds ready-made shapes to a stream set: a **box**, a flat **grid** and a **sphere**. Each one comes with normals, tangents, UVs and a vertex color, so it lights and textures correctly as soon as you hand the stream set to a mesh. It is in the core `RealtimeMeshComponent` module, so it needs no extra `Build.cs` dependency.

Every function **appends**: it adds its shape to whatever the stream set already holds. Call several in a row to build one mesh out of several shapes.

## In C++

```cpp
#include "Mesh/RealtimeMeshBasicShapeTools.h"

using namespace RealtimeMesh;

FRealtimeMeshStreamSet StreamSet;

// A box given by its half size: this one is 100 x 60 x 40 units.
URealtimeMeshBasicShapeTools::AppendBoxMesh(StreamSet, FVector3f(50.0f, 30.0f, 20.0f));

// A flat 200 x 200 grid, 10 x 10 cells, moved up 100 units.
URealtimeMeshBasicShapeTools::AppendGridMesh(StreamSet, FVector2f(100.0f, 100.0f), FIntPoint(10, 10),
    FTransform3f(FVector3f(0.0f, 0.0f, 100.0f)));

// A sphere of radius 50 with 32 slices around and 16 bands from top to bottom.
URealtimeMeshBasicShapeTools::AppendSphereMesh(StreamSet, 50.0f, 32, 16);

RealtimeMesh->CreateBufferSet(FRealtimeMeshBufferSetKey::Create(0, FName("Shapes")), MoveTemp(StreamSet));
```

After the size, every function takes the same three optional arguments, in this order:

* **Transform** moves, turns and scales the shape. The shape is built around the origin first. Normals stay correct when you scale unevenly, and a negative scale (a mirror) still gives a shape that faces outward.
* **NewPolyGroup** is the poly group its triangles go in. Each poly group becomes its own section, and that section uses the material slot with the same number, so this is how you give shapes different materials in one buffer set. See [Poly Groups](../../keyconcepts/meshes/#poly-groups).
* **Color** is the vertex color of every vertex in the shape. It only shows with a material that reads vertex colors.

## In Blueprint

Look for **Append Box Mesh**, **Append Grid Mesh** and **Append Sphere Mesh** under *RealtimeMesh > MeshData*. Each takes a *Realtime Mesh Stream Set*, adds the shape to it, and gives the same stream set back, so you can chain several in a row before you create the buffer set. The inputs are the same as in C++: the size, then *Transform*, *New Poly Group* and *Color*. A new node starts with a 100 unit box, a 200 by 200 grid of 10 by 10 cells, or a sphere of radius 50 with 32 segments and 16 rings.

## The shapes

**Box.** `BoxRadius` is the *half* size on each axis, so `(50, 50, 50)` makes a 100 unit cube. It has 24 vertices, 4 per face, so every face has its own flat normal and a full 0 to 1 UV square.

**Grid.** A flat sheet lying in the XY plane and facing up (+Z), from `-GridRadius` to `+GridRadius`, cut into `NumCells` cells (at least 1 each way). UVs run from 0 to 1 across the whole grid, U along X and V along Y. The vertices come in rows: row 0 is at -Y, and each row runs from -X to +X. So with `NumCells.X` cells across, the vertex at column X and row Y is number `X + Y * (NumCells.X + 1)`.

That predictable order makes the grid a good starting point for terrain, water and other surfaces: add a flat grid, then move each vertex up or down. This is how `ARealtimeMeshExample_Simple_AsyncBuild` raises its hills. Only bind the stream builder after the grid is added (see [the common mistake](#the-common-mistake) below):

```cpp
constexpr int32 GridSize = 64;

// A flat 640 x 640 grid of 64 x 64 cells, centered on the actor.
FRealtimeMeshStreamSet StreamSet;
URealtimeMeshBasicShapeTools::AppendGridMesh(StreamSet, FVector2f(320.0f, 320.0f), FIntPoint(GridSize, GridSize));

// Raise it into hills. The grid's vertices come in rows, so vertex Index is at column
// Index % (GridSize + 1) of row Index / (GridSize + 1).
TRealtimeMeshStreamBuilder<FVector3f> Positions(StreamSet.FindChecked(FRealtimeMeshStreams::Position));
for (int32 Index = 0; Index < Positions.Num(); Index++)
{
    const int32 X = Index % (GridSize + 1);
    const int32 Y = Index / (GridSize + 1);
    FVector3f Position = Positions.GetValue(Index);
    Position.Z = FMath::Sin(X * 0.3f) * FMath::Cos(Y * 0.3f) * 30.0f;
    Positions.Set(Index, Position);
}
```

The normals stay pointing straight up when you do this. For a lit surface with steep hills, work out new normals from the neighbouring vertices, or let RMC do it: `RealtimeMeshAlgo::GenerateTangents(StreamSet)` (in `Mesh/RealtimeMeshTangentUtils.h`) replaces the normals and tangents with ones worked out from the positions, triangles and UVs. Call it after you move the vertices and before you create the buffer set.

**Sphere.** `NumSegments` is the number of slices around the vertical axis (at least 3) and `NumRings` the number of bands from the top pole to the bottom one (at least 2). U wraps once around the sphere and V runs from 0 at the top to 1 at the bottom, so a world map style texture wraps onto it the right way round. The vertices along the seam and at the poles are repeated, which lets each copy have its own UV. The sphere has `(NumSegments + 1) * (NumRings + 1)` vertices, in rings from the top; two of them (the first of the top ring and the last of the bottom ring) aren't used by any triangle.

## Good to know

* **Index size.** Triangle indices are stored as 16-bit numbers (which reach vertex 65,535) or 32-bit ones. When a shape goes into a stream set that has no triangles yet, it picks 16-bit if they reach all its vertices and 32-bit if not. A stream set that already has triangles keeps their type: if 16-bit indices can't reach the new vertices, the shape logs an error and adds nothing. So if you will add more than 65,536 vertices to one stream set in total, give it 32-bit indices before the first shape: `StreamSet.AddStream(FRealtimeMeshStreams::Triangles, GetRealtimeMeshBufferLayout<TIndex3<uint32>>());` (`ARealtimeMeshExample_Simple_HighPoly` does this). The same goes for indices you write yourself: a value above 65,535 stored in a 16-bit stream is clamped to 65,535, with a warning, so those triangles come out wrong.
* **Size limit.** One call adds at most 16,777,216 vertices and 33,554,432 triangles (a 4096 by 4096 vertex grid is the largest square grid). A bigger shape logs an error and adds nothing.
* **Stream formats.** If the stream set already has tangents, UVs or colors in a particular format (for example high precision tangents, or two UV channels), the shapes write into those streams as they are.
* **Facing.** Every shape faces outward and has tangents that match its UVs, the same way for all three, so normal maps look the same on a box, a grid or a sphere.

## The common mistake

Don't call a shape function while a mesh builder (`TRealtimeMeshBuilderLocal` or `FRealtimeMeshDynamicBuilder`) is bound to the same stream set. The shape uses a builder of its own, and a stream can only be bound to one builder at a time. If you try, the shape logs an error saying so (with an ensure and call stack the first time) and adds nothing.

Do it in either order instead: add the shapes first and create the builder after, or put the builder in its own `{ }` scope so it is gone before you add a shape.

## See it working

* `ARealtimeMeshExample_Simple_BasicShapes` builds three boxes, each in its own buffer set.
* `ARealtimeMeshExample_Simple_LODs` uses a differently turned box for each LOD.
* `ARealtimeMeshExample_Simple_AsyncBuild` raises a grid into hills on a worker thread, and `ARealtimeMeshExample_Simple_DynamicUpdate` ripples one every frame.
* `ARealtimeMeshExample_Simple_HighPoly` builds a sphere of up to about 260,000 triangles.

`URealtimeMeshBasicShapeTools::AppendMesh` (C++ only) is the general version of these: it appends one whole stream set to another, through a transform.
