---
title: Heightfield Collision
description: Grid-based terrain collision with URealtimeMeshHeightfieldCollision. Building it from heights, editing heights while the game runs, and physical materials per cell.
---

Terrain is usually a grid of heights. You could give it collision by building a triangle mesh from that grid, but every change means cooking the whole mesh again. A **heightfield** is a collision shape made for this case: it stores just the grid of heights, it is quick to build, and physics queries on it are fast.

The **Realtime Mesh Heightfield Collision** component (`URealtimeMeshHeightfieldCollision`) gives you one. It only does collision: it draws nothing in the game (outside Shipping and Test builds you can see it as a wireframe with the **Collision** show flag). Pair it with whatever renders your terrain, such as a Realtime Mesh Component built from the same heights.

It is part of RMC Pro (the `RealtimeMeshExt` module) and works from Blueprint and C++.

## The data

Everything the component needs is in `FRealtimeMeshHeightFieldCollisionData`:

```cpp
struct FRealtimeMeshHeightFieldCollisionData
{
    TArray<float> HeightData;                          // one height per sample, row by row
    TArray<uint8> MaterialIndices;                     // optional, one per sample
    TArray<TObjectPtr<UPhysicalMaterial>> PhysicalMaterials;
    FIntPoint Dimensions;                              // samples along X and Y
    float GridSpacing = 100.0f;                        // distance between samples
    uint8 DefaultMaterialIndex = 0;
    FVector2f HeightRange = FVector2f(-10000.0f, 10000.0f);
};
```

* **`Dimensions`** is the number of height *samples* along X and Y, not the number of cells. A grid of 5 by 5 samples has 4 by 4 cells. It needs at least 2 by 2 samples, and at most 8192 along each side.
* **`HeightData`** holds `Dimensions.X * Dimensions.Y` heights, row by row: the height of sample (X, Y) is at index `Y * Dimensions.X + X`.
* **`GridSpacing`** is the distance between neighbouring samples, and must be more than 0. Sample (X, Y) sits at `(X * GridSpacing, Y * GridSpacing, Height)` relative to the component, so the grid starts at the component's location and runs along its X and Y axes. Moving, rotating or scaling the component moves its collision with it.
* **`HeightRange`** is the range heights are checked against, and clamped to when you edit them.

The common mistake is mixing up samples and cells: a 100 by 100 sample grid with a spacing of 100 is 9900 units across, not 10000.

## Building it

Add the component to an actor, then hand it the data with **Set Height Field Data**:

```cpp
URealtimeMeshHeightfieldCollision* Collision = NewObject<URealtimeMeshHeightfieldCollision>(this);
Collision->SetupAttachment(RootComponent);
Collision->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
Collision->RegisterComponent();

FRealtimeMeshHeightFieldCollisionData Data;
Data.Dimensions = FIntPoint(65, 65);
Data.GridSpacing = 100.0f;
Data.HeightData.SetNum(65 * 65);
for (int32 Y = 0; Y < 65; ++Y)
{
    for (int32 X = 0; X < 65; ++X)
    {
        Data.HeightData[Y * 65 + X] = 200.0f * FMath::Sin(X * 0.2f) * FMath::Cos(Y * 0.2f);
    }
}

Collision->SetHeightFieldData(Data);
```

With validation on (the default), `SetHeightFieldData` returns `false` and logs why if the data doesn't add up: the wrong number of heights, a grid larger than 8192 samples on a side, a spacing of 0 or less, a height that is outside `HeightRange` or isn't a finite number, or a material index without a material. With validation off the data is taken as it is; if the number of heights doesn't match `Dimensions`, there is no collision and the edit functions refuse to change it, with an error.

## Editing heights

Height edits keep the component's physics body and give it a new heightfield built from your heights, so you can use them while the game runs, for craters, digging or deforming ground. Each edit builds the whole heightfield again, so its cost depends on the size of the grid rather than the size of the edit (around a millisecond for 256 by 256 samples on a desktop CPU):

* **Set Height** changes one sample.
* **Set Height Region** sets a rectangle of samples. Pass `SizeX * SizeY` heights, row by row, for the whole rectangle you asked for. If part of the rectangle is outside the grid, that part is skipped, and the samples inside still get their own heights.
* **Modify Height Region** adds an amount to every sample in a rectangle.
* **Get Height**, **Get Height Region** and **Get Interpolated Height** read heights back.

When you make several edits in a row, wrap them in **Begin Batch Update** and **End Batch Update**. Nothing changes in the physics scene until the batch ends, and then all the height edits go in at once. Calling Begin Batch Update again inside a batch is harmless: the first End Batch Update applies everything.

```cpp
Collision->BeginBatchUpdate();
Collision->ModifyHeightRegion(10, 10, 5, 5, -50.0f);
Collision->SetHeight(12, 12, -120.0f);
Collision->EndBatchUpdate();
```

## Physical materials

To make some parts of the ground feel or sound different (grass, rock, mud), give the data a list of `PhysicalMaterials` and a `MaterialIndices` array with one entry per height sample. The entry for sample (X, Y) is the material of the **cell** between samples (X, Y) and (X + 1, Y + 1). The last row and column of entries have no cell of their own and are ignored. Traces that ask for the physical material (`bReturnPhysicalMaterial`) report the material of the cell they hit.

Without `MaterialIndices`, every cell uses `DefaultMaterialIndex`. Change materials later with **Set Cell Material Index** and **Set Cell Material Indices Region** (the first one fills in `MaterialIndices`, with the other cells keeping `DefaultMaterialIndex`), and swap the material in a slot with **Set Heightfield Physical Material**.

A material change recreates the physics body as well, which costs a little more than a height edit. If you change many cells, do it inside one batch so it happens only once.

A grid of exactly 2 by 2 samples has a single cell, and the physics engine always uses material 0 for it.

## Good to know

* `SetHeightFieldData` recreates the physics body. Use the edit functions above for changes to an existing grid.
* `EndBatchUpdate(true)` recreates the physics body even when the batch only changed heights.
* The component's collision settings (profile, channels, responses) work like any other primitive component's, including the responses to channels 32 to 63 that UE 5.8 added.
* In C++, the component's protected `BodySetup` member is deprecated and unused: the physics body is built straight from the collision data. Subclasses shouldn't read or change it.
