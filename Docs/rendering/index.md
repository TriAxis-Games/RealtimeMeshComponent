---
title: Advanced Rendering
description: Runtime Nanite, distance fields, and Lumen cards for a RealtimeMesh. What each one does and what it needs to work.
---

Unreal normally builds several extra GPU representations of a mesh when you import it: Nanite cluster data, a distance field, Lumen cards. They are built ahead of time and saved with the asset, so geometry you create while the game runs doesn't have them.

RMC can generate all three **at runtime**, from geometry you create or change on the fly. That lets dynamic and procedural meshes take part in features that normally require cooked content.

Each is optional, part of RMC Pro, and lives in its own module.

## Runtime Nanite

Build a Nanite-ready mesh from runtime or procedural vertex data, with no cooking step. You get the full LOD DAG and cluster hierarchy, and the result renders through Unreal's normal Nanite pipeline, the same way a cooked Nanite static mesh does. Simple, Procedural and Dynamic meshes can get Nanite with one call (Generate And Apply Nanite), from C++ or Blueprint. In a packaged game the whole Nanite mesh stays in memory, with no streaming; see the limits on the Nanite page.

- **Module:** `RealtimeMeshNanite`
- **Requires:** UE 5.5 to 5.9.
- **Start here:** [Runtime Nanite](./nanite/)

## Mesh distance fields

Generate a signed distance field for a mesh, on the GPU or the CPU, and apply it.

Once applied, everything that consumes a mesh distance field starts working: Lumen global illumination, distance field shadows, and distance field ambient occlusion.

- **Modules:** `RealtimeMeshSDF` (the generator) plus `RealtimeMeshExt` (the `URealtimeMeshSDFLibrary` bridge)
- **Requires:** the project setting **Generate Mesh Distance Fields** switched on. Generation runs on the GPU when there is one and on the CPU otherwise, so it also works headless and on a dedicated server.
- **Start here:** [Distance Fields](./distance-fields/)

## Lumen cards

Generate a Lumen card representation, which is the set of oriented planes Lumen uses to build its surface cache, and apply it so Lumen can light the mesh properly.

Without one, a dynamic mesh gets no surface cache coverage and looks wrong under Lumen GI.

- **Modules:** `RealtimeMeshSDF` plus `RealtimeMeshExt`
- **Requires:** Lumen GI switched on, and mesh distance fields switched on, because Lumen needs both. Cards and the distance field are usually generated together.
- **Start here:** [Lumen Cards](./lumen-cards/)

## Which of these do I need?

**Your dynamic mesh looks wrong under Lumen GI.** You need *both* a distance field and a card representation. `URealtimeMeshSDFLibrary` has a single call that generates and applies both. See [Lumen Cards](./lumen-cards/).

**You want distance field shadows or DFAO, but not Lumen.** A distance field on its own is enough. See [Distance Fields](./distance-fields/).

**You are rendering huge amounts of high-poly runtime geometry.** Use [Runtime Nanite](./nanite/). It doesn't depend on the distance field and Lumen paths, and it has its own LODs.
