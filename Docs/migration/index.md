---
title: Migration Notes
description: What to change when upgrading an existing project to RMC v5.4. Renames, moved headers, removed APIs, and behaviour changes.
---

What to change when upgrading an existing project to v5.4. New features are listed in the [changelog](/realtime-mesh/changelog/).

v5.4 requires **UE 5.5 through 5.9**. Most items below are mechanical. The one to check carefully is **actor replication**, because it changes behaviour silently.

## Actor replication is opt-in

`ARealtimeMeshActor` no longer forces replication on in `BeginPlay`. It respects the actor's `bReplicates`.

**If your Realtime Mesh actors need to replicate, set `bReplicates = true`** in your class defaults, Blueprint, or the placed actor's details panel.

## Section groups are now buffer sets

| Old | New |
| --- | --- |
| `FRealtimeMeshSectionGroupKey` | `FRealtimeMeshBufferSetKey` |
| `FRealtimeMeshSectionGroupConfig` | `FRealtimeMeshBufferSetConfig` |
| `MakeSectionGroupKey*` | `MakeBufferSetKeyUnique` / `Indexed` / `Named` |
| `CreateSectionGroup[Unique]`, `UpdateSectionGroup`, `GetSectionGroup`, `ProcessSectionGroup` | `CreateBufferSet[Unique]`, `UpdateBufferSet`, `GetBufferSet`, `ProcessBufferSet` |
| `GetSectionGroups`, `GetSectionsInGroup`, `RemoveSectionGroup` | `GetBufferSets`, `GetSectionsInBufferSet`, `RemoveBufferSet` |
| `Core/RealtimeMeshSectionGroupConfig.h` | `Core/RealtimeMeshBufferSetConfig.h` |
| `FRealtimeMeshSectionGroupRef`, `FRealtimeMeshSectionGroupPtr` and the other `FRealtimeMeshSectionGroup*` types | `FRealtimeMeshBufferSetRef`, `FRealtimeMeshBufferSetPtr` and so on |
| C++ data layer: `GetSectionGroup[As]`, `GetSectionGroupKeys`, `CreateOrUpdateSectionGroup`, `RemoveSectionGroup`, `HasSectionGroups`, `ProcessSectionGroups[As]`, `AddSectionGroupTask`, `FRealtimeMeshSectionKey::SectionGroup()`, the `SectionGroups` member of `FRealtimeMeshLOD` | `GetBufferSet[As]`, `GetBufferSetKeys`, `CreateOrUpdateBufferSet`, `RemoveBufferSet`, `HasBufferSets`, `ProcessBufferSets[As]`, `AddBufferSetTask`, `FRealtimeMeshSectionKey::BufferSet()`, `BufferSets` |
| `FRealtimeMeshSimple::CreateSectionGroup`, `UpdateSectionGroup` (from `GetMeshData()`) | `CreateBufferSet`, `UpdateBufferSet`. Without mesh data, `CreateBufferSet` takes the config explicitly |
| Overriding `CreateSectionGroup(Key)` on a mesh data class | Override `CreateBufferSet(Key)` |
| Generators (Pro): `GetSectionGroup`, `FRealtimeMeshSectionGroupData`, `FRealtimeMeshLODStructure::SectionGroups` and `AddSectionGroup`, `MarkSectionGroupDirty`, `IsSectionGroupDirty` | `GetBufferSet`, `FRealtimeMeshBufferSetData`, `BufferSets` and `AddBufferSet`, `MarkBufferSetDirty`, `IsBufferSetDirty` |
| The **Section Group** option of `FRealtimeMeshDynamicMeshConversionOptions` | **Buffer Set** (`BufferSet` in C++) |
| Blueprint pins: `SectionGroupKey` on the section key functions, `SetShouldAutoCreateSectionsForPolyGroups` and the `URealtimeMeshSDFLibrary` functions, and `GroupName` on Make Buffer Set Key Named | `BufferSetKey`, `BufferSetName` |

The old C++ names still compile as `UE_DEPRECATED` aliases and the old Blueprint nodes still run with a deprecation warning, so you can update at your own pace. Saved assets and Blueprint graphs are unaffected, and renamed pins keep their links and values.

One exception: on a mesh data class derived from `FRealtimeMeshManaged` or `FRealtimeMeshSimple`, an override of `CreateSectionGroup(Key)` is now a compile error, so it can't be skipped without notice. Rename it to `CreateBufferSet(Key)`. On a class derived straight from `FRealtimeMesh`, the old override still works.

## One spelling for poly groups

Names that said polygon group or material group now say poly group. The old names still work, with a deprecation warning.

| Old | New |
| --- | --- |
| `ShouldAutoCreateSectionsForPolygonGroups` | `ShouldAutoCreateSectionsForPolyGroups` |
| `MakeSectionKeyForPolygonGroup` | `MakeSectionKeyForPolyGroup` |
| `RealtimeMeshAlgo::OrganizeTrianglesByPolygonGroup` | `RealtimeMeshAlgo::OrganizeTrianglesByPolyGroup` |
| The `NewMaterialGroup` pin of Append Box Mesh, Append Grid Mesh and Append Sphere Mesh | `NewPolyGroup` |

Blueprint pins that were renamed keep their links and values in saved Blueprints.

## Moved and renamed headers

* `Interface/Core/...` includes: drop the `Interface/` prefix (`Core/...`). Short-form includes are unaffected.
* `Interface/Ext/RealtimeMeshFactoryCommon.h` is now `Factory/RealtimeMeshFactoryCommon.h`.
* `Interface/Spatial/RealtimeMeshSpatialValidChunkProvider.h` is now `RealtimeMeshSpatialValidChunkProvider.h`.
* `RealtimeMeshInterfaceFwd.h` is now `Core/RealtimeMeshCoreFwd.h`.
* `RealtimeMeshNoExportTypes.h` is removed. Include the relevant `Core/*.h` header instead (most code already gets these transitively).
* `MeshOptimizer/meshoptimizer.h` is no longer supported. Include `RealtimeMeshMeshOptimizer.h`.
* `Mesh/RealtimeMeshAlgo.h` is split up. The `RealtimeMeshAlgo` namespace is unchanged, only the includes move:
  * `Mesh/RealtimeMeshPolyGroupUtils.h`: `OrganizeTrianglesByPolyGroup`, `GetStreamRangesFromPolyGroups`
  * `Mesh/RealtimeMeshTangentUtils.h`: `GenerateTangents`
  * `Mesh/RealtimeMeshStreamSetUtils.h`: `ComputeBounds`

  `ArePolygonGroupIndicesOptimal`, `PropagateTriangleSegmentsToPolygonGroups`, and the stream-to-stream `GatherSegmentsFromPolygonGroupIndices` overloads are removed.

## StaticMesh converter is in the core module

`URealtimeMeshStaticMeshConverter` is now in `RealtimeMeshComponent` rather than `RealtimeMeshExt`. The include path is unchanged and redirects handle existing Blueprint graphs. If you only depended on `RealtimeMeshExt` for this converter, you can drop it.

## Distance field and Lumen card generators removed

`URealtimeMeshDistanceFieldGeneration` and `URealtimeMeshCardRepresentationGenerator` are removed. Use:

* `URealtimeMeshSDFLibrary` to generate and apply to a mesh. See [Distance Fields](../rendering/distance-fields/) and [Lumen Cards](../rendering/lumen-cards/).
* Or the raw `RealtimeMesh::SDF` API: `GenerateDistanceFieldCPU` plus `PackToDistanceFieldVolumeData`, and `GenerateCardRepresentationCPU`, with their `...Async` variants.

Output is equivalent but not bit-for-bit identical. There is no pre-built BVH input, the `bUsePointQuery` and `bMultiThreadedGeneration` style options have no equivalent, and card generation returns **Failure** rather than a zero-card Success when no cards can be produced.

## Changes in v5.4.1

If you already moved to v5.4.0, these are the items in v5.4.1 that can need a change on your side.

* **Custom generators (Pro) need small edits to compile.** Each buffer set in a generator's structure has its own config, material slots are names and material paths instead of material pointers, and `GetCollision` and `GetNanite` return Set, Clear or Unchanged. Changing a buffer set's draw type or compute writable setting now rebuilds that buffer set, so that update must supply all of its streams. See [Upgrading a generator](../advanced/custom-providers/#upgrading-a-generator-written-for-an-earlier-version).
* **Dynamic meshes (Pro) make one section per material ID,** as `UDynamicMeshComponent` does, instead of one per polygroup. A Geometry Script mesh with a polygroup per face now gives one section per material instead of one per face. Meshes saved with an earlier version switch too when they load. For the old behaviour, call `SetSectionSource(ERealtimeMeshDynamicMeshSectionSource::PolyGroup)`, or set `SectionSource` to `PolyGroup` in the conversion options. See [Dynamic](../mesh-types/realtime-mesh-dynamic/#sections-and-materials).
* **Procedural sections draw with the material slot of the same index,** as in ProceduralMeshComponent. `CreateMeshSection` adds the slot if it is missing and keeps existing slots and their materials. A section also stores only the UV channels up to the last one you supply, so `GetMeshSection` returns the channels you never set as empty arrays.
* **A replaced request reports `Superseded`.** `Regenerate` and `Construct` on a Constructed mesh, the `URealtimeMeshSDFLibrary` functions and `BuildAndApplyNaniteResourcesAsync` complete with the new `ERealtimeMeshProxyUpdateStatus::Superseded` when a newer request replaced them. If you checked for `NoUpdate` to spot that, check for `Superseded`. In Blueprint, a **Switch** on the status gets a **Superseded** pin: connect it, or the **Default** pin, so a replaced request doesn't fall through.
* **The OBJ loader (Pro) flips V and keeps the file's normals,** so loaded meshes map textures and show hard edges as they do in the tool that exported them. If you flipped V yourself to compensate, remove that.
* **The Visual Studio visualizer moved** to `Extras/RealtimeMeshComponent.natvis`. Update any solution that referenced it at its old place under `Source/`.
* **Meshes saved with v5.4.1 can't be loaded by older versions.** Saves from older versions still load. If several tools or builds share saved meshes, update them all together.
* **Pro needs Unreal's PCG plugin.** Pro turns PCG on in every project you add it to, even if you don't use PCG graphs. Epic marks PCG as beta on UE 5.5 and 5.6.
* **Integer conversions to a narrower type clamp instead of wrapping.** For example, a `uint32` index above 65535 written to a `uint16` stream becomes 65535, and a warning is logged. Conversions to the same width or wider keep the value's bits, so -1 written as `int32` to a `uint32` stream still reads back as -1. If your code relied on the wrap, convert the values yourself first. Better still, use 32-bit indices for meshes with more than 65,536 vertices.
* **The first examples build their mesh on the next frame.** HelloTriangle, StreamBuilders, MultipleUVs, VertexColors, BasicShapes, MultipleSections, LODs, Collision and HighPoly now build in `OnGenerateMesh` with Defer Generation on, as do Procedural_Basic, Dynamic_Basic and Simple_StaticMeshConvert, so they have no mesh straight after construction. If you subclassed one and changed its mesh in `OnConstruction`, do that in `OnGenerateMesh_Implementation` after calling `Super`, or set `bDeferGeneration` to false in your constructor. The examples also log under `LogRealtimeMeshExamples` and `LogRealtimeMeshNaniteExamples` now.
* **`LogRealtimeMesh` shows Log and above by default,** so its Verbose lines no longer appear. Run `Log LogRealtimeMesh Verbose` in the console when you need them.
* **Dynamic meshes (Pro) in the LinearToSRGB color mode look slightly different.** Colors are now encoded from their float values, as `UDynamicMeshComponent` does, so dark gradients no longer band. Expect small changes, mostly in dark areas.
* **The basic shape functions pick the index type.** `AppendBoxMesh`, `AppendGridMesh` and `AppendSphereMesh` give a stream set with no triangles yet 16-bit indices, or 32-bit ones for a shape with more than 65,536 vertices. A stream set that already has 16-bit indices keeps them, so if the new vertices are out of their reach the shape logs an error and adds nothing. Give the stream set a 32-bit Triangles stream first.
* **The distance field and Lumen card functions (Pro) cover the whole LOD.** `URealtimeMeshSDFLibrary` now builds from the visible sections of every buffer set in the LOD of the key you pass, instead of every triangle of only the named buffer set. A mesh with several buffer sets gets one result for all of them, and hidden sections are left out.
* **Spatial streaming (Pro) adds a source at every player's pawn,** whatever kind of pawn it is, unless the player controller or the pawn has a streaming source component. Before, only the first player's pawn got one, and only if it was a Character. Add a source component where you want to control this yourself.
* **Compute providers (Pro) run only for meshes that are drawn.** A hidden mesh, a mesh outside every view and a mesh on no component cost nothing; the first frame it is drawn again shows what the provider wrote last.
* **Ray tracing caches Realtime Meshes that don't change,** as it does engine static meshes. A mesh is cached when every LOD has one Static buffer set (not CPU or compute writable) with ray tracing geometry. Replacing a cached mesh's geometry recreates its components' render state. If you replace a Static mesh's geometry often with ray tracing on, use a Dynamic buffer set, set `r.RealtimeMesh.RayTracing.StaticSettleFrames`, or turn the caching off with `r.RealtimeMesh.RayTracing.Static 0`.
* **The step by step Nanite calls (Pro) check their input.** `CreateFromRawMesh` and `CreateFromRawMeshOptimized` return an empty mesh, with a warning, when a material index is outside 0 to 63, instead of drawing those triangles with material 0. Keep material indices in that range.
* **Built Nanite data (Pro) from an earlier version can't be reused.** RMC never saves Nanite data, but if you keep built data yourself, its `EncoderVersion` has changed, so build it again. `BuildNaniteMesh` now builds the hierarchy itself, so calling `BuildMinimalHierarchy` or `BuildLODAwareHierarchy` first is no longer needed.

### C++ subclasses and custom rendering code

* **`GenerateComplexCollision` is `final` on `FRealtimeMeshLODManaged` and `FRealtimeMeshManaged`,** so an override of either fails to compile. Override `FRealtimeMeshBufferSetManaged::GenerateComplexCollision` instead, or set custom complex geometry. If your buffer set override builds collision from anything other than the buffer set's streams and its sections' collision settings, call `InvalidateCollision` on the buffer set when that changes, or the old collision stays.
* **`URealtimeMeshDynamic` subclasses (Pro):** the protected members `LastVertexCount`, `LastIndexCount`, `FConvertStreamMask` and `Convert` are removed.
* **`FRealtimeMeshBufferSet::Streams` is an `FRealtimeMeshStreamSet`,** and `FRealtimeMeshBufferSetManaged` no longer declares its own `Streams`. Getting mutable access to a stream copies it first while an upload still shares it, so hold stream pointers only while you edit.
* **Using an `FRealtimeMeshUpdateContext` after its `Commit()` is a `check()` failure.**
* **`SetDistanceField`, `ClearDistanceField`, `SetCardRepresentation`, `ClearCardRepresentation` and `ResetInternal` on `FRealtimeMeshManaged` no longer take the mesh lock,** since the update context you pass holds it. Pass a context of the same mesh that hasn't committed yet.
* **Assigning to a stream that belongs to a linkage keeps it in the linkage,** and the new data is fitted to the linkage's row count (padded with the default value, or cut with a warning). Before, the stream silently left the linkage. A stream you move from is left empty and unlinked.
* **Your own component class that creates `FRealtimeMeshComponentSceneProxy`** has two jobs that `URealtimeMeshComponent` already does: call `MarkRenderTransformDirty` when the mesh's `OnRenderDataChanged` reports a version the scene proxy adopted (`bShouldRecreateProxies` false), and call `EnableStaticRayTracing` on the scene proxy before handing it to the scene.
* **Renderer code:** in `FRealtimeMeshLODProxy`, `BufferSetMap` and `SectionMap` are shared references, and the render entry arrays, the active section and the ray tracing index lists moved into an immutable `FRenderLists`. `FRealtimeMeshComponentSceneProxy::StaticResources` is removed. `GetSection`, `CreateSectionIfNotExists` and `RemoveSection` on `FRealtimeMeshBufferSetProxy` are deprecated: call them on `FRealtimeMeshLODProxy`. `InitializeMeshBatch` and the vertex factory's `GetIndexBuffer` no longer add to the `Resources` list, so code that builds its own mesh batches should hold the `FRealtimeMeshProxy` version it draws to keep its buffers alive. `FRealtimeMeshBufferSetStreamUpdateData::GetResource()` returns null once the GPU buffer is created.
* **`tiny_obj_loader.h` and `earcut.hpp` are no longer on other modules' include path.** They now live next to the OBJ loader inside `RealtimeMeshExt`. If your module included them through RMC, ship your own copy.
* **Modules that depend on `RealtimeMeshNanite` (Pro)** can include only the encoder headers the `RealtimeMeshNanite` headers use (`NaniteBuilder.h`, `NaniteBuiltData.h`, `NaniteLODBuilder.h`, `NaniteIndexEncoder.h`, `NaniteUtilities.h` and `NaniteCoreConfig.h`). Include `RealtimeMeshNaniteBuilder.h` and the other `RealtimeMeshNanite` headers instead of the encoder's own.
* **Deprecated, still compiling with a warning:** the depth-only streams and the builder functions for them, `AddRowsZeroed`, `AddVerticesZeroed` and `AddTrianglesZeroed` (use the `Defaulted` versions), `GetRealtimeMeshDatumTypeStride` (use `GetRealtimeMeshDatumTypeAlignment`), `CopyPositionsForPreviousPositions`, and the `OnGenerateMesh` event on `URealtimeMesh` (implement `OnGenerateMesh` on `ARealtimeMeshActor` instead).

## Other changes

* Nanite builder console variables moved from `r.RealtimeMesh.Nanite.*` to `r.TriAxisNanite.RMC.*`. Update any config or scripts that set them.
* The Blueprint and editor default shown for `FRealtimeMeshSectionConfig::bForceOpaque` is now `false`, matching the native default and runtime behaviour. If a graph relied on the displayed `true`, set it explicitly.
