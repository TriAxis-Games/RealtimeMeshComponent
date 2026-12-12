---
title: Examples
description: A tour of every example actor that ships with the plugin, from a single triangle up to runtime Nanite.
---

Every example is a self-contained C++ actor that ships with the plugin, so there is nothing to import. Drop one into a level and its mesh shows straight away. Most derive from `ARealtimeMeshExampleActor`.

The first examples build their mesh in `OnGenerateMesh` with `bDeferGeneration` turned on. That is the pattern I recommend for an actor that builds its mesh from its own settings: the mesh is built once per frame at most, however often the editor reruns the actor's construction. The examples that use their mesh in `BeginPlay` or `Tick` build it in `OnConstruction` instead, so it already exists by then. [Structure](../component-core/structure/#arealtimemeshactor) explains the difference.

The examples report what they do in the Output Log, under the `LogRealtimeMeshExamples` category (`LogRealtimeMeshNaniteExamples` for the Nanite ones).

The examples are split across three modules:

* **`RealtimeMeshExamples`** (Core and Pro): the Simple and Procedural examples that use only the core module.
* **`RealtimeMeshProExamples`** (Pro): the examples for Pro features, marked *(Pro)* below.
* **`RealtimeMeshNaniteExamples`** (Pro): the Nanite examples. They work in the editor and in a packaged game.

There are also 10 Blueprint examples in the plugin's `Content/Examples` folder (`BP_RMC_HelloTriangle`, `BP_RMC_Collision`, `BP_RMC_LODs` and others). Each one builds the same kind of mesh as the C++ Simple example with the matching name.

Some plugin assets, such as the materials the examples use, only show in the Content Browser once plugin content is visible. Turn it on with `Settings -> Enable Plugin Content` in the Content Browser.

![Enable Plugin Content](./enable-plugin-content.png)

## Simple (URealtimeMeshSimple)

The general purpose, CPU-authored type. Roughly in order from beginner to advanced.

* **`ARealtimeMeshExample_Simple_HelloTriangle`** is the canonical first example: one two-sided triangle built with `TRealtimeMeshBuilderLocal` and a single buffer set, in `OnGenerateMesh`. **Start here.** The [Quickstart](../quickstart/) walks through this exact example.
* **`ARealtimeMeshExample_Simple_ComponentSetup`** wires up a `URealtimeMeshComponent` by hand on a plain `AActor`, for when you are not subclassing `ARealtimeMeshActor`.
* **`ARealtimeMeshExample_Simple_StreamBuilders`** builds the same triangle with the lower-level per-stream `TRealtimeMeshStreamBuilder` instead of the all-in-one builder.
* **`ARealtimeMeshExample_Simple_MultipleUVs`** is the same triangle again, this time with two UV channels per vertex.
* **`ARealtimeMeshExample_Simple_VertexColors`** shows four ways to author per-vertex color: a rainbow grid, an RGB corner-coloured box, a radial gradient disc, and a height gradient cylinder.
* **`ARealtimeMeshExample_Simple_BasicShapes`** generates boxes with `URealtimeMeshBasicShapeTools` rather than placing vertices by hand. The same tools make flat grids and spheres; see [Basic Shapes](../mesh-tools/basic-shapes/).
* **`ARealtimeMeshExample_Simple_MultipleSections`** packs five flat tiles into one buffer set using poly groups, each with its own material slot. This is the idiomatic way to render one mesh with several materials.
* **`ARealtimeMeshExample_Simple_LODs`** builds four LODs, each a differently rotated and coloured box, showing `AddLOD` and per-LOD screen size setup.
* **`ARealtimeMeshExample_Simple_Collision`** shows both collision approaches: an explicit simple box shape, and complex-as-simple collision that follows the rendered triangles.
* **`ARealtimeMeshExample_Simple_HighPoly`** is a subdividable high-poly sphere (`AppendSphereMesh`) using 32-bit indices, for stress testing large buffers.
* **`ARealtimeMeshExample_Simple_DynamicUpdate`** ripples a grid every frame by rebuilding its `StreamSet` and sending it to a Dynamic buffer set with `CreateOrUpdateBufferSet`, which creates the buffer set the first time and replaces its streams after that. The simplest "mesh that changes over time" pattern.
* **`ARealtimeMeshExample_Simple_FastUpdate`** does the same thing far more cheaply, using the in-place paths `EditMeshInPlace` and `EditMeshInPlaceRanged` on a Dynamic buffer set, including a partial update that only touches the middle band.
* **`ARealtimeMeshExample_Simple_AsyncBuild`** builds an expensive `StreamSet` on a worker thread and commits it on the game thread with `DoOnAsyncThread` and `ContinueOnGameThread`. This is the recommended pattern for heavy procedural geometry.
* **`ARealtimeMeshExample_Simple_ObjLoad`** *(Pro)* loads a mesh from an OBJ file at runtime.
* **`ARealtimeMeshExample_Simple_StaticMeshConvert`** *(Pro)* converts a `UStaticMesh` into a `URealtimeMeshSimple` at runtime, defaulting to the engine's basic cube. The converter itself is in Core; only the example ships with Pro. In a packaged game the Static Mesh needs **Allow CPU Access** turned on.
* **`ARealtimeMeshExample_Simple_DistanceField`** *(Pro)* builds a box, asks the `RealtimeMeshSDF` module for a signed distance field on the GPU, and visualises a slice of it with debug draw. Play in PIE to see it.
* **`ARealtimeMeshExample_Simple_LumenSupport`** *(Pro)* applies a generated distance field and Lumen card representation so the mesh lights correctly under Lumen GI. It needs Lumen and the **Generate Mesh Distance Fields** project setting turned on.
* **`ARealtimeMeshExample_Simple_DistanceFieldProfile`** and **`ARealtimeMeshExample_Simple_CardProfile`** *(Pro)* profile the CPU and GPU distance field and Lumen card generators on a high-poly sphere, and log the timings.
* **`ARealtimeMeshExample_Simple_ComputeIndirect`** draws part of a mesh, taking the triangle count from a GPU indirect args buffer or, for comparison, from a shorter CPU stream range.
* **`ARealtimeMeshExample_Simple_ComputeWave`** *(Pro)* deforms a grid every frame with a compute shader.

The two compute examples and the distance field example need a real GPU, so they do not work under `-NullRHI`.

## Procedural (URealtimeMeshProcedural)

The `ProceduralMeshComponent` parity type, for near drop-in PMC migration.

* **`ARealtimeMeshExample_Procedural_Basic`** creates a box the PMC way, with parallel `TArray`s of positions, triangles, normals, UVs, and colors through `CreateMeshSection`.
* **`ARealtimeMeshExample_Procedural_Update`** creates a grid once and then animates only its vertex positions every frame with `UpdateMeshSection`, which is PMC's partial update path.

## Dynamic (URealtimeMeshDynamic, Pro)

The `UDynamicMeshComponent` replacement, backed by an owned `FDynamicMesh3`.

* **`ARealtimeMeshExample_Dynamic_Basic`** builds an `FDynamicMesh3` with two material IDs and hands it over with `SetMesh`. The converter makes one section per material ID, each drawn with its own material slot.
* **`ARealtimeMeshExample_Dynamic_Edit`** edits the owned `UDynamicMesh` in place each frame using the fast vertex update path, `EditMesh` with `FastUpdate`.

## Instanced (Pro)

* **`ARealtimeMeshExample_Instanced`** draws one mesh with three LODs on a grid of instances with a `URealtimeMeshInstancedComponent`. Each instance picks its own LOD and has its own collision body, and every fourth instance turns while you play. Each LOD has its own vertex color, so a material that shows vertex colors shows which LOD each instance draws. See [Instanced Meshes](../component-core/instancing/).

## Replication (Pro)

* **`ARealtimeMeshExample_Replicated`** builds a mesh on the server and lets every client receive it, using the experimental mesh replication. The mesh has two LODs, two material slots and collision, and the server changes its shape twice a second (set **Edit Interval** to change that, or to 0 to stop it). The constructor sets `bReplicates` and turns on **Replicate Mesh Data**, so the server's actor and every client's copy agree. `OnConstruction` and `Tick` only build and edit the mesh when the actor `HasAuthority()`, so clients don't build a mesh of their own. That check is the part to copy into your own actors. To see it work, turn on the UnrealNet plugin, raise the network rate caps, and play in the editor with two players. Without UnrealNet, the server or a standalone game still shows its own mesh, and clients show nothing. See [Mesh Replication](../advanced/mesh-replication/).

## PCG (Pro)

* **`ARealtimeMeshExample_PCG`** scatters small trees over a bumpy patch of ground with a PCG graph it builds in C++. **Sample Realtime Mesh** reads the ground from the actor's own Realtime Mesh Component and makes points on it in world space, each one tilted to follow the slope. **Realtime Mesh Spawner** then draws a tree mesh at every point through one Realtime Mesh Instanced Component. Change **Point Count**, **Seed** or **Bump Height** in the Details panel and the graph runs again. The same seed always gives the same layout. In the editor the graph runs whenever the actor is placed, edited or moved. In a game, and in Play In Editor, it runs from `BeginPlay`. See [PCG Nodes](../advanced/pcg/).

## Generators and spatial streaming (Pro)

* **`ARealtimeMeshConstructedActor`** shows the data-driven generator path: a `URealtimeMeshConstructed` whose geometry is produced on demand by a generator resolved from a config struct, with no CPU copy of the mesh kept.
* **`ARealtimeMeshSpatialStreamingActor`** is an end-to-end demo of the spatial streaming state machine, driving the generator path and loading and unloading chunks as the player moves.

## Nanite (Pro)

* **`ARealtimeMeshExample_Nanite_BasicRawData`** is the basic pipeline from raw vertex and triangle arrays: describe the geometry with `FRealtimeMeshNaniteBuildRequest::FromRawMesh`, build it with `BuildNaniteResources`, and apply it with `SetNaniteResources`. It builds a low-poly sphere, a high-poly torus, and a dense tessellated plane, each on its own component.
* **`ARealtimeMeshExample_Nanite_ManualClusters`** builds Nanite clusters by hand and turns them into Nanite data with the lower-level `BuildRealtimeNaniteMesh` call, which builds the cluster hierarchy itself: a box with one cluster per face, a single cluster with several material ranges, and a 2x2 grid of small cube clusters.
* **`ARealtimeMeshExample_Nanite_HierarchicalLODs`** builds a dense UV sphere with a full LOD DAG in one `BuildNaniteResources` call. You can toggle it against a single LOD for an A/B comparison.
* **`ARealtimeMeshExample_Nanite_LODInspector`** builds the full LOD pyramid for a sphere and lays each level out side by side, so you can see what the simplifier did at each step.
* **`ARealtimeMeshExample_Nanite_FrequentUpdates`** stress tests frame-by-frame Nanite updates at three rates (every frame, every 5 frames, and every 30 frames), building on worker threads with `BuildAndApplyNaniteResourcesAsync`.
* **`ARealtimeMeshExample_Nanite_PrebuiltData`** copies prebuilt Nanite resources from a `UStaticMesh` asset straight onto a Realtime Mesh component, bypassing RMC's own build pipeline. Useful for working out whether a rendering problem is in the component or in the builder.

New to the plugin? Open `ARealtimeMeshExample_Simple_HelloTriangle` alongside the [Quickstart](../quickstart/), then branch out by [mesh type](../mesh-types/).
