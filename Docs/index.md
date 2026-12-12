---
title: Welcome to the Realtime Mesh Component
description: A runtime mesh component for Unreal Engine. Build geometry while your game is running, load it from files, or change it every frame.
---

Most meshes in Unreal are built ahead of time and shipped inside your project. The Realtime Mesh Component (RMC) is for everything else: geometry you create while the game is running, models your players load from their own files, terrain you generate procedurally, or a surface that changes shape every frame.

You can use it for anything from a single hand-built triangle to a whole streamed world, and it is faster and lighter than `ProceduralMeshComponent` and `UDynamicMeshComponent`. `URealtimeMeshProcedural` has a ProceduralMeshComponent-style API for porting PMC code, and Pro converts DynamicMesh to and from RMC, so existing projects can move over without a rewrite.

## Do I need to know C++?

Not to get started. Much of RMC is available as Blueprint nodes: building mesh data, creating and updating geometry, collision, and StaticMesh conversion. The compute shader and custom generator paths are C++ only.

## What it can do

* **Collision** for both static level geometry and moving physics objects, with async cooking and navmesh support
* **Flexible vertex formats**, up to 8 UV channels at normal or high precision
* **LODs**, up to 8 levels with dithered transitions
* **Hardware ray tracing** for runtime geometry
* **StaticMesh conversion**: copy a Static Mesh into RMC, or bake RMC to a Static Mesh asset in the editor
* **DynamicMesh conversion** (Pro), to and from `UDynamicMesh`
* **Instanced meshes** (Pro), drawing one Realtime Mesh many times from a single component, each instance with its own LOD and collision
* **Heightfield collision** (Pro), fast terrain collision from a grid of heights that you can edit while the game runs
* **Runtime Nanite** (Pro), building Nanite meshes from generated geometry while the game runs, without cooking
* **Runtime distance fields and Lumen cards** (Pro), so dynamic geometry lights correctly under Lumen
* **Spatial streaming** (Pro), loading and unloading chunks of world around the player
* **Compute shader geometry** (Pro), for meshes that live entirely on the GPU
* **PCG nodes** (Pro), to spawn and sample Realtime Meshes in Procedural Content Generation graphs
* **Mesh replication** (Pro, experimental), so a mesh built on the server reaches every client in a multiplayer game. It needs the UnrealNet plugin

## Modules

* **RealtimeMeshComponent** is the core: mesh data, rendering, the component, and collision. Everyone needs it.
* **RealtimeMeshExt** (Pro) adds the Dynamic and Constructed mesh types, generators, mesh loaders, converters, the distance field and Lumen card helpers, the instanced component, and heightfield collision.
* **RealtimeMeshSDF** (Pro) is the distance field and Lumen card generator.
* **RealtimeMeshNanite** (Pro) builds Nanite meshes at runtime.
* **RealtimeMeshSpatial** (Pro) streams mesh chunks around the player.
* **RealtimeMeshCompute** (Pro) drives geometry from compute shaders.
* **RealtimeMeshPCG** (Pro) adds Realtime Mesh nodes to PCG graphs.
* **RealtimeMeshNetSync** (Pro, experimental) replicates meshes from the server to clients. See [Mesh Replication](./advanced/mesh-replication/).

See [Installation](./installation/) for what each edition includes.

## Where to go next

* [Installation](./installation/) gets the plugin into your project.
* [Quickstart](./quickstart/) builds your first mesh, a single triangle.
* [Key Concepts](./keyconcepts/) covers the handful of ideas everything else is built on.
* [Component Core](./component-core/) is the day to day API: materials, LODs, geometry, and collision.
* [Mesh Types](./mesh-types/) helps you pick the right mesh class.
* [Examples](./examples/) tours every example actor that ships with the plugin.
