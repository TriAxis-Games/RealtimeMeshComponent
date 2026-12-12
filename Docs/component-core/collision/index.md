---
title: Collision
description: Setting up collision on a Realtime Mesh. Simple shapes, per-triangle collision, custom collision geometry, async cooking, and the helper libraries.
---

A Realtime Mesh supports two kinds of collision:

**Simple collision** uses basic shapes: spheres, boxes, capsules, convex hulls. Cheap to build and to query. Physics objects should use it wherever possible.

**Complex collision** uses the mesh's actual triangles. Exact, but much more expensive. Right for terrain and static level geometry, wrong for a barrel you want to roll downhill.

For terrain stored as a grid of heights, the Pro [Heightfield Collision](../heightfield-collision/) component is often a better fit: it is faster to query, and its heights can change while the game runs without cooking anything again.

The mesh owns the collision data and cooks it into a `UBodySetup`. Everything here comes from `ARealtimeMeshExample_Simple_Collision` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_Collision.cpp`) and the types in `Public/Core/RealtimeMeshCollision.h`. The collision API lives on `URealtimeMeshManaged`, so it is available on Simple, Procedural, and Dynamic meshes.

## Collision settings

`FRealtimeMeshCollisionConfiguration` is the top level switch. Here is the whole thing, with defaults:

```cpp
struct FRealtimeMeshCollisionConfiguration
{
    bool bUseComplexAsSimpleCollision; // default true
    bool bUseAsyncCook;                // default true
    bool bShouldFastCookMeshes;        // no effect
    bool bFlipNormals;                 // no effect
    bool bDeformableMesh;              // no effect
    bool bMergeAllMeshes;              // no effect
};
```

- **`bUseComplexAsSimpleCollision`** means your rendered triangles also answer *simple* collision queries. Turn it **off** when you are supplying your own simple shapes and do not want per-triangle collision as well.
- **`bUseAsyncCook`** cooks collision on a worker thread instead of blocking the game thread. On by default.

The other four settings do nothing. They are only there so meshes and Blueprints that set them still load. Collision triangles are always double sided, so there is nothing to flip, and each buffer set's collision always stays its own triangle mesh.

Apply settings with `SetCollisionConfig`:

```cpp
FRealtimeMeshCollisionConfiguration CollisionConfig;
CollisionConfig.bUseComplexAsSimpleCollision = false; // simple shapes only
CollisionConfig.bUseAsyncCook = true;
RealtimeMesh->SetCollisionConfig(CollisionConfig);

FRealtimeMeshCollisionConfiguration Current = RealtimeMesh->GetCollisionConfig();
```

`SetCollisionConfig` returns a `TFuture<ERealtimeMeshCollisionUpdateResult>`, and has a Blueprint version taking a completion callback. See [Async cooking](#async-cooking-and-what-the-result-means) below.

## Simple shapes

`FRealtimeMeshSimpleGeometry` is a bundle of shape lists, one per kind:

```cpp
struct FRealtimeMeshSimpleGeometry
{
    FSimpleShapeSet<FRealtimeMeshCollisionSphere>         Spheres;
    FSimpleShapeSet<FRealtimeMeshCollisionBox>            Boxes;
    FSimpleShapeSet<FRealtimeMeshCollisionCapsule>        Capsules;
    FSimpleShapeSet<FRealtimeMeshCollisionTaperedCapsule> TaperedCapsules;
    FSimpleShapeSet<FRealtimeMeshCollisionConvex>         ConvexHulls;
};
```

Every shape has a `Name`, `Center`, `Rotation`, and `bContributesToMass` from its base `FRealtimeMeshCollisionShape`. On top of that:

- **Sphere** has `Radius`.
- **Box** has `Extents`. Careful here: these are **full dimensions**, not half-extents, because they map straight onto `FKBoxElem.X/Y/Z`. A box matching a mesh built with a half-extent of 250 needs `Extents` of 500.
- **Capsule** has `Radius` and `Length`.
- **Tapered capsule** has `RadiusA`, `RadiusB`, and `Length`.
- **Convex hull** takes a set of vertices via `SetVertices(...)`. Give them relative to the hull's own `Center` and `Rotation`, which place it like any other shape. Changing either cooks the hull again. A hull with no vertices is skipped, with a warning.

Build the geometry, add your shapes, and apply it with `SetSimpleGeometry`, which returns a `TFuture<ERealtimeMeshCollisionUpdateResult>` (Blueprint gets a callback version):

```cpp
// A 500x500x10 collision box, matching a rendered floor built with 250x250x5 half-extents.
FRealtimeMeshSimpleGeometry SimpleGeometry;
FRealtimeMeshCollisionBox CollisionBox;
CollisionBox.Extents = FVector(500.0f, 500.0f, 10.0f);
CollisionBox.Center = FVector::ZeroVector;
CollisionBox.Rotation = FRotator::ZeroRotator;
CollisionBox.bContributesToMass = true;
SimpleGeometry.Boxes.Add(CollisionBox);
RealtimeMesh->SetSimpleGeometry(SimpleGeometry);

FRealtimeMeshSimpleGeometry Current = RealtimeMesh->GetSimpleGeometry();
```

If a handful of primitives approximates your mesh well enough, use them and set `bUseComplexAsSimpleCollision = false`. This is the `BuildSimpleCollision` path in the example.

Each `FSimpleShapeSet` supports `Add`, `Insert`, `Update`, `Remove` (by index or by name), `GetByIndex`, `GetByName`, and `GetIndexFromName`, so you can manage shapes by name if that suits you better.

Names are the safer handle if you save the mesh. After a `Remove`, the remaining shapes keep their indices while the game runs, but saving packs them together, so after a load a shape can come back at a lower index. Names are saved and always find the right shape. The same applies to the meshes in custom collision geometry (below).

## Complex collision from your rendered triangles

Instead of authoring separate collision geometry, you can promote the mesh's own triangles to collision. Two things need to be true:

1. `bUseComplexAsSimpleCollision = true` in the config (the default), so complex geometry also answers simple queries.
2. Each section has to opt in with `bShouldCreateCollision`. A section only contributes its triangles when it is flagged.

Only sections in **LOD 0** make collision. Flagging a section in another LOD does nothing.

You flag a section either when you create it or when you update its config:

```cpp
// When creating a section explicitly:
RealtimeMesh->CreateSection(SectionKey, FRealtimeMeshSectionConfig(0),
    StreamRange, /*bShouldCreateCollision=*/ true);

// Or when updating an existing section (including one created automatically):
RealtimeMesh->UpdateSectionConfig(SectionKey, FRealtimeMeshSectionConfig(0),
    /*bShouldCreateCollision=*/ true);
```

`UpdateSectionConfig` sets the collision flag every time, and it defaults to `false`, so leaving it out turns collision off. To change only the config and keep the section's current collision setting, call `UpdateSectionConfigKeepCollision(SectionKey, Config)` instead.

The example's `BuildComplexCollision` sets `bUseComplexAsSimpleCollision = true` and builds a stepped platform whose rendered triangles are also its collision surface, with no separate collision geometry authored at all.

Each buffer set's collision is its own triangle mesh in the physics body, and RMC keeps it until that buffer set changes. Editing one buffer set (its streams, or a section's collision flag, range or material slot) rebuilds only that buffer set's collision. So on a large mesh you edit often, such as terrain made of chunks, put each chunk in its own buffer set and an edit only pays for the chunk it touched.

A body tells hits apart by shape in 8 bits (`FHitResult::ElementIndex`), so it can only tell the first 256 shapes apart. Every simple shape, custom collision mesh and colliding buffer set counts as one. Past that, RMC logs a warning once, and face indices and UVs from hits on the later shapes are wrong. Merge buffer sets that collide to stay under it.

## Custom collision geometry

Sometimes you want per-triangle collision that is *different* from what you render, typically a lower-poly proxy. Supply it as `FRealtimeMeshComplexGeometry`, which is a collection of `FRealtimeMeshCollisionMesh` objects:

```cpp
FRealtimeMeshCollisionMesh CollisionMesh;
CollisionMesh.Name = FName("Proxy");
CollisionMesh.SetVertices(MoveTemp(Vertices));      // TArray<FVector3f>
CollisionMesh.SetTriangles(MoveTemp(Triangles));    // TArray<TIndex3<int32>>
// optional: SetMaterials(...), SetTexCoords(...)

FRealtimeMeshComplexGeometry ComplexGeometry;
ComplexGeometry.Add(MoveTemp(CollisionMesh));
RealtimeMesh->SetCustomComplexMeshGeometry(MoveTemp(ComplexGeometry));
```

The full API on the mesh, all returning `TFuture<ERealtimeMeshCollisionUpdateResult>`:

- `SetCustomComplexMeshGeometry(...)`, by rvalue or const reference.
- `EditCustomComplexMeshGeometry(TFunctionRef<void(FRealtimeMeshComplexGeometry&)>)` changes what is already there.
- `ClearCustomComplexMeshGeometry()` removes it.
- `ProcessCustomComplexMeshGeometry(TFunctionRef<void(const FRealtimeMeshComplexGeometry&)>)` reads it under lock. Do not keep the reference past the callback.
- `HasCustomComplexMeshGeometry()` tells you whether any is set.

Custom collision geometry cooks on its own; it doesn't need any section flagged with `bShouldCreateCollision`. Mesh names are saved with the mesh, so `GetIndexFromName` still works after a level loads. `Reset` on the mesh clears custom collision geometry along with everything else.

```cpp
RealtimeMesh->EditCustomComplexMeshGeometry([](FRealtimeMeshComplexGeometry& Geometry)
{
    Geometry.GetByIndex(0).SetVertices(NewVertices);
});
```

`FRealtimeMeshCollisionMesh` caches its cooked result and only re-cooks when you actually change its vertices, triangles, materials, or UVs, so repeated edits only pay for what changed.

## Async cooking and what the result means

Collision isn't rebuilt the moment you change something. RMC collects the changes you make during a frame and rebuilds once, at the end of the frame. With `bUseAsyncCook` on (the default), the rebuild cooks on a worker thread and is applied when it finishes.

A mesh runs one rebuild at a time. Changes you make while one is running wait, and the next rebuild picks them all up together, with the newest data. So a large mesh you edit every frame doesn't start a rebuild every frame: it rebuilds as fast as cooking allows and skips the frames in between.

Every collision call reports how it ended up, via `ERealtimeMeshCollisionUpdateResult`. Its future resolves once, with the result of the rebuild that included your change:

- `Updated`, the collision was cooked and applied.
- `Ignored`, nothing was applied: there was nothing to change (for example `ClearCustomComplexMeshGeometry` on a mesh that has none), or the mesh was destroyed before the rebuild finished.
- `Error`, it failed.
- `Unknown`, the default unset value.

Wait on the future, or use the Blueprint callback, if you need to react:

```cpp
RealtimeMesh->SetSimpleGeometry(SimpleGeometry)
    .Next([](ERealtimeMeshCollisionUpdateResult Result) { /* ... */ });
```

### Component level settings

Two flags on `URealtimeMeshComponent` (see `Public/RealtimeMeshComponent.h`) control what happens when collision updates:

- **`KeepMomentumOnCollisionUpdate`** (default `false`) keeps the body's velocity through a collision rebuild instead of resetting it.
- **`bUpdateNavigationOnCollisionUpdate`** (default `true`) refreshes the navigation system on every collision update. **Turn this off for collision that changes frequently**, or you will rebuild navmesh tiles continuously.

## Helper libraries

Two Blueprint function libraries help out here (`Public/RealtimeMeshCollisionLibrary.h`):

- **`URealtimeMeshCollisionTools`** has utilities: `FindCollisionUVRealtimeMesh` gets the UV at a hit location, `CookConvexHull` and `CookComplexMesh` cook a shape up front so it does not get cooked lazily later, and (C++ only) `AppendStreamsToCollisionMesh` fills an `FRealtimeMeshCollisionMesh` from a `StreamSet`, optionally just a range of triangles or a section's `FRealtimeMeshStreamRange`. A triangle that points past the end of the vertex data is skipped with a warning, and a range that starts before the first triangle or runs past the last one is cut down to the triangles that exist (it is never shifted), also with a warning.
- **`URealtimeMeshSimpleGeometryFunctionLibrary`** gives you Blueprint friendly `Add`, `Insert`, `Get` (by name), `Update`, and `Remove` (by index and by name) for each shape kind, operating on an `FRealtimeMeshSimpleGeometry`.

You can also get the UV at a hit directly on the mesh with `URealtimeMesh::CalcTexCoordAtLocation(...)`. It expects a body that isn't welded to another one; `FindCollisionUVRealtimeMesh` handles welded bodies too. Both need **Support UV From Hit Results** turned on in the project's physics settings.
