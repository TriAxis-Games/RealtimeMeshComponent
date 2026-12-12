---
title: Glossary
description: Short definitions of the words RMC uses, including the ones that mean more than one thing.
---

RMC uses a few words in more than one way. This page says what each one means, and which meaning a name is using.

## Words that mean more than one thing

**Simple** can mean three things:

* `URealtimeMeshSimple`, the mesh type most projects use. You give it stream sets, and it makes sections from your poly groups. When the docs say "a Simple mesh", this is what they mean.
* Simple collision: boxes, spheres, capsules and convex hulls instead of the triangles themselves. `FRealtimeMeshSimpleGeometry` holds these shapes, and `URealtimeMeshSimpleGeometryFunctionLibrary` builds them in Blueprint. They work with any mesh type, not just the Simple one.
* `IRealtimeMeshSimple_V1`, the interface other plugins use to make a Simple mesh without linking to RMC. You only need it if you write such a plugin.

**Dynamic** can mean three things:

* The Dynamic draw type of a buffer set (`ERealtimeMeshSectionDrawType::Dynamic`). It suits geometry that changes often. See [Static or Dynamic](#static-or-dynamic) below.
* `URealtimeMeshDynamic`, a Pro mesh type that holds a `UDynamicMesh`, the editable mesh that Geometry Script works on.
* `FRealtimeMeshDynamicBuilder`, a builder that picks its stream formats while your game runs, instead of when your code compiles.

## The pieces of a mesh

**Stream**: one column of mesh data, such as every vertex position, or every triangle's three indices. See [Streams](../streams/).

**Stream set**: the streams that make up one piece of geometry, kept together. You build one, then hand it to a mesh. See [Stream Set](../stream-set/).

**Row**: one entry of a stream. A vertex stream has one row per vertex; the triangle stream has one row per triangle.

**Buffer set**: the GPU copy of one stream set, inside a mesh. One buffer set can draw as several sections. Older names call it a *section group*; they mean the same thing.

**Section**: a part of a buffer set that draws with one material. It covers a range of the buffer set's triangles.

**Poly group**: a number stored for each triangle. A Simple mesh makes one section per poly group, and that section uses the material slot with the same number. You will also see *polygon group* or *material group* in older names; they mean the same thing.

**LOD** (level of detail): a version of the mesh with fewer triangles, drawn when the mesh is small on screen. Every mesh has at least LOD 0.

**Key**: the name of a LOD, buffer set or section inside a mesh (`FRealtimeMeshLODKey`, `FRealtimeMeshBufferSetKey`, `FRealtimeMeshSectionKey`). You make a key, then use it to create, update or remove the thing it names.

**Material slot**: a numbered place for a material on the mesh. Sections pick a slot by number, and the component decides which material is in each slot.

## Drawing

**Render proxy**: the copy of the mesh that the render thread draws from. RMC updates it for you when you change the mesh; you only deal with it if you write your own rendering code.

<a id="static-or-dynamic"></a>
**Static or Dynamic draw type**: how a buffer set is drawn. Static is the cheapest to draw, and the default. Dynamic costs a little more each frame, but takes new data more cheaply. A common mistake is to replace a Static buffer set's data every frame: use Dynamic for that.

**CPU-writable**: a buffer set whose GPU buffers your edits can overwrite in place, without making new ones. Dynamic buffer sets always are; a Static one is when you set `bCPUWritable` in its config.

## Multiplayer

**Replica**: on a client, a copy of the server's mesh that Pro's experimental [mesh replication](../../advanced/mesh-replication/) builds from what the server sends. It renders and has collision like any mesh, but the server's state always wins, so don't edit it on the client.
