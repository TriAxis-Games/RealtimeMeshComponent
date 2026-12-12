---
title: Component & Core
description: The runtime objects behind a Realtime Mesh. Actor, component, mesh, LODs, buffer sets, sections, materials, updates, and collision.
---

This section covers the objects you work with day to day (the actor, the component, the `URealtimeMesh`, and its LOD, buffer set, and section hierarchy) and what you do with them: materials, LODs, pushing and updating geometry, and collision. It assumes you have read [Key Concepts](../keyconcepts/).

For the concrete mesh classes (`URealtimeMeshSimple`, `URealtimeMeshProcedural`, and the rest), see [Mesh Types](../mesh-types/).

## Pages

- **[Structure](./structure/)** is the object model end to end: `ARealtimeMeshActor`, `URealtimeMeshComponent`, the mesh class hierarchy, and the LOD, buffer set, and section hierarchy.
- **[Buffer Sets & Sections](./sections/)** covers keys, configuration, draw types, stream ranges, and the automatic one-section-per-poly-group behaviour most meshes rely on.
- **[Materials](./materials/)** covers material slots on the mesh, how a section picks one, and how component level overrides fit in.
- **[Levels of Detail](./lods/)** covers adding and configuring LODs.
- **[Updating Mesh Data](./updating-mesh-data/)** covers everything from a full rebuild to the in-place GPU fast paths, reading data back, and building geometry off the game thread.
- **[Collision](./collision/)** covers simple shapes, per-triangle collision, custom collision geometry, and async cooking.
- **[Heightfield Collision](./heightfield-collision/)** (Pro) covers `URealtimeMeshHeightfieldCollision`, grid-based terrain collision whose heights you can edit while the game runs.
- **[Instanced Meshes](./instancing/)** (Pro) covers `URealtimeMeshInstancedComponent`, which draws one mesh many times with per-instance LOD, culling, custom data, collision and navigation.
