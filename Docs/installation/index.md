---
title: Installation
description: How to install the RealtimeMeshComponent from Fab or GitHub, and the difference between the Core and Pro editions.
---

RMC v5.4 supports **Unreal Engine 5.5 through 5.9**.

## Core and Pro

RMC comes in two editions:

* **Core** is free and MIT licensed. It is the `RealtimeMeshComponent` module (mesh data, the component, `URealtimeMeshSimple` and `URealtimeMeshProcedural`, materials, LODs, collision, and StaticMesh conversion), plus the basic examples and editor tooling. It is on Fab as "Realtime Mesh Component", with source on [GitHub](https://github.com/TriAxis-Games/RealtimeMeshComponent).
* **Pro** is the paid edition, published on Fab as "Realtime Mesh Component Pro". It has everything in Core and adds `RealtimeMeshExt` (Dynamic and Constructed mesh types, generators, OBJ loading, DynamicMesh conversion, mesh optimization, the instanced component, heightfield collision, and the distance field and Lumen card helpers), `RealtimeMeshSDF` (distance fields and Lumen cards), `RealtimeMeshNanite`, `RealtimeMeshSpatial`, `RealtimeMeshCompute`, `RealtimeMeshPCG` (nodes for PCG graphs), `RealtimeMeshNetSync` (experimental [mesh replication](../advanced/mesh-replication/), which needs the separate UnrealNet plugin), and the examples for all of them. It also includes `RealtimeMeshMeshOptimizer`, a shared copy of the meshoptimizer library that `RealtimeMeshExt` and `RealtimeMeshNanite` use. You never need to add that one to your own `Build.cs`.

Pages for Pro-only features say which module they need.

### Pro turns on the PCG plugin

Pro turns on Unreal's PCG (Procedural Content Generation) plugin in every project it is added to, on every supported engine version. `RealtimeMeshPCG` is built against PCG, so PCG stays on for as long as Pro is on, even if your project does not use PCG graphs. On UE 5.5 and 5.6, Epic marks PCG as a beta plugin. The **Dynamic Mesh to Realtime Mesh** PCG node needs UE 5.7 or later, because the PCG data type it reads first appears there.

Core does not reference PCG at all. See [PCG Nodes](../advanced/pcg/) for what the nodes do.

## Install from Fab

1. Find the plugin on Fab ([Core](https://www.fab.com/listings/bb2e4fbb-617c-41d3-aac6-e181eddf8b3b) or [Pro](https://www.fab.com/listings/c04e6977-a3bd-4e24-b0a2-0b696bee90da)) and add it to your library.
2. In the Epic Games Launcher, install it to the engine version you are using.
3. Open your project. If the plugin is not already on, go to `Edit -> Plugins`, search for "Realtime Mesh Component", tick it, and restart the editor.

That is all you need to use RMC from Blueprints.

## Install from GitHub

1. **Make sure the project is C++.** If it has no C++ yet, use `Tools -> New C++ Class` in the editor and create any class. That converts the project and sets up the solution.
2. **Get the source.** Clone the [repository](https://github.com/TriAxis-Games/RealtimeMeshComponent) or download a [tagged release](https://github.com/TriAxis-Games/RealtimeMeshComponent/releases). Pro source access comes with your purchase.
3. **Put it in your project** at `{YourProject}/Plugins/RealtimeMeshComponent/`.
4. **Build.** Open the `.uproject`, or build from your IDE. The editor offers to compile the plugin modules for you.

## Using RMC from C++

Add the modules you use to your module's `Build.cs`:

```csharp
PublicDependencyModuleNames.Add("RealtimeMeshComponent");
// Pro modules, as needed: "RealtimeMeshExt", "RealtimeMeshSDF", "RealtimeMeshNanite",
// "RealtimeMeshSpatial", "RealtimeMeshCompute", "RealtimeMeshPCG" (also add "PCG"),
// "RealtimeMeshNetSync" (only to call its C++ functions)
```

Recompile, and the RMC headers (`RealtimeMeshActor.h`, `RealtimeMeshSimple.h`, and the rest) are available.

If you debug in Visual Studio, `Extras/RealtimeMeshComponent.natvis` in the plugin folder makes RMC types easier to read in the debugger. Add it to your solution, or copy it into your Visual Studio `Visualizers` folder.

Next, build your first mesh in the [Quickstart](../quickstart/), or browse the [Examples](../examples/).
