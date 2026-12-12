---
title: PCG Nodes
description: Use Realtime Meshes in Unreal's Procedural Content Generation graphs. Spawn a Realtime Mesh at points, make points on a Realtime Mesh, and turn PCG dynamic meshes into Realtime Meshes.
---

**PCG** (Procedural Content Generation) is Unreal's node graph for filling a world with content: scattering rocks over a landscape, lining a road with posts, growing a forest from a few rules. A PCG graph mostly works with **points**. Each point has a transform (location, rotation and scale), a color, a density, and any number of named values called **attributes**. Nodes make points, filter and change them, and finally spawn something at each one.

RMC Pro adds three PCG nodes so your graphs can work with Realtime Meshes:

* **Realtime Mesh Spawner** draws a Realtime Mesh at every point, the way PCG's Static Mesh Spawner places static meshes.
* **Sample Realtime Mesh** makes points on the surface of a Realtime Mesh, so you can scatter things over geometry you generated.
* **Dynamic Mesh to Realtime Mesh** (UE 5.7 and later) turns the dynamic meshes a PCG graph builds into Realtime Mesh Components, with collision, Lumen and Nanite if you want them.

To find them, right-click in the PCG graph editor and search for "Realtime Mesh". They work in the editor and when PCG generates at runtime.

The nodes are in the `RealtimeMeshPCG` module, part of RMC Pro. Pro turns on Unreal's PCG plugin for your project, because this module needs it. On UE 5.5 and 5.6 PCG is a Beta plugin. To use the nodes from your own C++ code, add `"RealtimeMeshPCG"` and `"PCG"` to your `Build.cs`.

To see two of the nodes working together, drop the `ARealtimeMeshExample_PCG` example into a level. It scatters props over a Realtime Mesh with Sample Realtime Mesh and Realtime Mesh Spawner, using a graph it builds in C++, so its source also shows how to set up and run these nodes from code. See [Examples](../../examples/#pcg-pro).

## Realtime Mesh Spawner

The spawner takes point data and draws one Realtime Mesh at every point. It puts a [Realtime Mesh Instanced Component](../../component-core/instancing/) on the target actor and adds one instance per point, using the point's transform. The GPU draws all the instances from one copy of the mesh, so thousands of points cost little more than one.

The points come out of the node unchanged, so you can keep working with them after spawning.

| Setting | Default | What it does |
|---|---|---|
| **Mesh** | None | The Realtime Mesh to draw. Several spawners, and other components, can draw the same mesh. With no mesh set, the node warns and spawns nothing. |
| **Custom Data Attributes** | Empty | Point attributes copied into each instance's custom data, in order. Materials read them with the PerInstanceCustomData node, which needs **Used with Instanced Static Meshes** on the material. |
| **Target Actor** | The PCG component's actor | The actor that gets the component. It can only be set through an override pin. |

Each custom data attribute takes as many floats as it has parts: one for a number or a true/false value (true is 1), two for a 2D vector, three for a vector or a rotator (roll, pitch, yaw), and four for a 4D vector or a quaternion. So the attributes `Height` (a float) and `Tint` (a vector) give four floats per instance: Height at index 0, then Tint's X, Y and Z at 1, 2 and 3. These are the same rules the Static Mesh Spawner uses when you pack instance data by attribute. If an attribute is missing from the points, or is a type that can't become floats (a string, for example), the node reports an error on the graph and skips those points.

**The common mistake** with custom data is a material without **Used with Instanced Static Meshes**: PerInstanceCustomData and PerInstanceRandom then read nothing. In the editor the instanced component turns the flag on for you. In a packaged game, and in Play In Editor on UE 5.8, it can't, so it logs a warning naming the component and the material. Tick the flag on the material and save it.

### Giving the spawner a mesh

Most Realtime Meshes are made while the game runs, so they usually aren't assets you can pick in the node's details panel. Pass the mesh in through the node's **Mesh** override pin instead. Anything that gives an attribute holding the mesh's path works: for example **Get Actor Property** on the actor that builds the mesh, reading its Realtime Mesh Component's `RealtimeMesh` property.

**The common mistake** is pointing the spawner at a mesh that doesn't exist yet when the graph runs, for example one an actor builds in BeginPlay while PCG generates on load. The node then reports that it couldn't find the mesh. Make sure the mesh object exists before the graph generates (building it in the actor's construction script does that), or generate again once it does. The mesh's geometry can come later: the instances always draw what the mesh holds now.

### Regenerating and cleaning up

The PCG component keeps track of every instanced component the spawner makes. When you generate again, the spawner reuses its component, clears the old instances and adds the new ones. If a generation spawns nothing, the component is removed at the end of it. Cleaning up the PCG component removes all of them. This works the same way as the Static Mesh Spawner's components, so you don't need to delete anything yourself.

## Sample Realtime Mesh

This node makes points on the surface of a Realtime Mesh. It reads the triangles of the mesh's visible sections in one LOD (LOD 0, the most detailed, unless you choose another). Hidden sections are left out.

Every point:

* faces along the surface: its up axis (Z) points along the normal, so things you spawn on it stand out of the surface;
* takes the vertex color as its color, the same value a material's VertexColor node gives;
* gets the material slot of the section it came from, in an integer attribute named `MaterialSlot` (you can rename it, or set it to None to leave it out). Use it to spawn different things on different materials.

| Sampling Method | What you get |
|---|---|
| **One Point Per Vertex** | A point at every vertex that a visible triangle uses. |
| **One Point Per Triangle** | A point at the center of every visible triangle. |
| **Random On Surface** | Points scattered at random. Bigger triangles get more points, so the spacing is even on average however the mesh is divided. Set **Point Count**, or turn on **Use Point Density** and set **Points Per Squared Meter**. |

Random On Surface uses the node's **Seed**, combined with the PCG component's seed, like other PCG nodes. The same seed and the same mesh always give the same points; change the seed for a different scatter.

| Setting | Default | What it does |
|---|---|---|
| **Extract Mesh From Input** | Off | Read the meshes from the input pin instead of the **Mesh** setting. See [Where the mesh comes from](#where-the-mesh-comes-from). |
| **Mesh** | None | The mesh to sample, when Extract Mesh From Input is off. |
| **Input Source** | `@Last` (the input's last attribute) | The input attribute holding the paths to sample, when Extract Mesh From Input is on. |
| **Sampling Method** | One Point Per Triangle | Where the points go (see the table above). |
| **LOD Index** | 0 | Which LOD's triangles to sample. 0 is the most detailed. |
| **Use Point Density** | Off | Random On Surface only: set the number of points by surface area instead of by count. |
| **Point Count** | 100 | Random On Surface only: how many points each mesh gets. |
| **Points Per Squared Meter** | 1 | Random On Surface with Use Point Density only: points per square meter of surface (10,000 square units), measured after the component's scale. |
| **Material Slot Attribute** | `MaterialSlot` | The integer attribute that gets each point's material slot. None leaves it out. |

Every setting except Extract Mesh From Input can also be set through an override pin.

The node reads the copy of the geometry that Simple, Procedural and Dynamic meshes keep. Constructed meshes don't keep one, so the node reports an error for them.

### Where the mesh comes from

There are two ways to tell the node what to sample:

* **The Mesh setting.** The points are in the mesh's own space, because a mesh on its own has no place in the world. A vertex at (100, 0, 0) gives a point at (100, 0, 0).
* **Extract Mesh From Input.** Turn this on and the node gets an input pin. It reads object paths from the **Input Source** attribute of whatever you connect there. Each path can name an actor, a Realtime Mesh Component or a Realtime Mesh. For an actor, every Realtime Mesh Component on it is sampled, except instanced ones (an instanced component draws its mesh in many places, so there is no single surface to sample). Points from a component are in **world space**: the component's location, rotation and scale are applied, so the points sit on the mesh where you see it in the level. Each component or mesh gives its own point data.

## Dynamic Mesh to Realtime Mesh

On UE 5.7 and later, PCG can carry **dynamic meshes** through a graph: editable triangle meshes that nodes such as the Geometry Script nodes create, cut, merge and deform. This node turns each dynamic mesh that reaches it into a Realtime Mesh Component on the target actor, holding a [Realtime Mesh Dynamic](../../mesh-types/realtime-mesh-dynamic/) made from it. The dynamic mesh's materials become the mesh's material slots, in the same order, and the input's tags are added to the component.

The data comes out of the node unchanged.

| Setting | Default | What it does |
|---|---|---|
| **Create Collision** | Off | Use the triangles as collision (complex as simple), so traces and physics hit the mesh. |
| **Generate Lumen Data** | Off | Build a [distance field](../../rendering/distance-fields/) and [Lumen cards](../../rendering/lumen-cards/), so the mesh takes part in Lumen lighting and distance field shadows. |
| **Generate Nanite** | Off | Build [Nanite](../../rendering/nanite/) data for the mesh, from LOD 0 with Nanite's coarser levels included. |
| **Target Actor** | The PCG component's actor | The actor that gets the components. It can only be set through an override pin. |

Lumen data and Nanite are built in the background, so they appear a moment after the mesh does. Generate Nanite needs the `RealtimeMeshNanite` module loaded; if it isn't, the node shows a warning on the graph and the mesh draws without Nanite. Nanite also takes material slots 0 to 63 only: a mesh that uses slot 64 or more gets no Nanite data, and a warning in the log says why.

The component is placed the same way the engine's **Spawn Dynamic Mesh** node places its component: at the target actor's location, with no rotation or scale, so swapping one node for the other puts the mesh in the same spot. Like the spawner's components, these are tracked by the PCG component: generating again reuses a component when the same dynamic mesh arrives, removes the ones nothing used, and cleanup removes them all.

This node doesn't exist on UE 5.5 and 5.6, because PCG has no dynamic mesh data there.
