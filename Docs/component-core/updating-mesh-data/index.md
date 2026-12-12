---
title: Updating Mesh Data
description: Every way to change a mesh after you've built it, from a full rebuild to poking bytes in a GPU buffer, plus reading data back and building off the game thread.
---

Once a buffer set exists there are several ways to change its geometry, from a full re-upload to changing a few bytes of a buffer already on the GPU. Picking the right one matters most for update performance.

The calls on this page belong to `URealtimeMeshSimple`. [Procedural](../../mesh-types/realtime-mesh-procedural/) and [Dynamic](../../mesh-types/realtime-mesh-dynamic/) meshes take their geometry through their own APIs.

The short version:

- Changing the **shape of the mesh** (different number of vertices or triangles) means a full rebuild with `UpdateBufferSet`.
- Changing **only values** (positions, colors, normals) on a **Dynamic** buffer set, or a Static one with `bCPUWritable`, means `EditMeshInPlace` or `EditMeshInPlaceRanged`, which are far cheaper.

## Full rebuild: UpdateBufferSet

Rebuild the `StreamSet` and hand it back. This works on any buffer set, copes with the vertex count changing, and is the right default when the mesh is not changing every frame:

```cpp
FRealtimeMeshStreamSet StreamSet;
// ...rebuild the whole grid into StreamSet with a builder...

const FRealtimeMeshBufferSetKey GroupKey =
    FRealtimeMeshBufferSetKey::Create(0, FName("DynamicMesh"));

// Creates the buffer set on the first call, and just updates it afterwards.
RealtimeMesh->CreateOrUpdateBufferSet(GroupKey, StreamSet);
```

`CreateOrUpdateBufferSet` creates the buffer set if it isn't there yet, and otherwise does exactly what `UpdateBufferSet` does. The config you pass (the third parameter, which defaults to a Static buffer set) is only used when it creates the buffer set. An existing buffer set keeps its config and its sections, so change the config with `UpdateBufferSetConfig`. Blueprint has a `CreateOrUpdateBufferSet` node with a `Config` pin that works the same way.

If you only want to know whether a buffer set or section is there, `HasBufferSet(Key)` and `HasSection(Key)` tell you, in C++ and Blueprint.

Pass `MoveTemp(StreamSet)` when you are done with it to avoid a copy: the mesh keeps your streams as its CPU copy and uploads them to the GPU from there, without copying them again. Passing the stream set by const reference copies it once, and it stays yours. On a **Static** buffer set this makes the renderer rebuild its cached draw data, which is fine occasionally. For per-frame animation use a Dynamic buffer set and the in-place path below.

`ARealtimeMeshExample_Simple_DynamicUpdate` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_DynamicUpdate.cpp`) does this every frame on a rippling grid.

## In-place: EditMeshInPlace

When the shape stays fixed and you are only changing vertex *values*, you can edit the CPU data in place and upload only the streams you touched. The GPU buffers are written in place, and the render proxy isn't rebuilt.

The fast path needs a buffer set created with the **Dynamic** draw type, `FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Dynamic)`, or a Static one with `bCPUWritable` set (see [Buffer Sets & Sections](../sections/#buffer-set-config)). On any other buffer set the call still works, but each edit costs a full update.

`EditMeshInPlace` takes a callback that changes the `FRealtimeMeshStreamSet` and returns the set of streams it touched:

```cpp
RealtimeMesh->EditMeshInPlace(GroupKey,
    [Time](FRealtimeMeshStreamSet& Streams) -> TSet<FRealtimeMeshStreamKey>
    {
        FRealtimeMeshStream* Positions = Streams.Find(FRealtimeMeshStreams::Position);
        if (!Positions)
        {
            return {};
        }

        TRealtimeMeshStreamBuilder<FVector3f, void> Position(*Positions);
        for (int32 Index = 0; Index < Position.Num(); ++Index)
        {
            FVector3f V = Position.GetValue(Index);
            V.Z = /* ...new height... */;
            Position.Set(Index, V);
        }

        // Tell RMC which streams changed, so only those get uploaded.
        return { FRealtimeMeshStreams::Position };
    });
```

RMC uploads exactly the streams you name. Only vertex streams can be written in place; the others (such as `Triangles`) and edits that change a stream's length fall back to a full update, so results are correct either way. That includes edits that add or remove vertices or triangles: the automatic sections are updated to cover the new data. If you name a stream the buffer set doesn't have, RMC logs an error and skips it.

Only reach for the streams you change. The renderer can still hold the last upload of a stream, and finding a stream through the editable stream set then copies it first. To read a stream you don't change, look it up through a const reference (`const FRealtimeMeshStreamSet& ReadOnly = Streams;`). For the same reason, don't keep stream pointers after the callback returns.

### Narrowing it further with EditMeshInPlaceRanged

If you only touched part of a stream, `EditMeshInPlaceRanged` lets you say which part. For each changed stream you return the half-open element range `[lower, upper)` you actually wrote, and only that slice of the GPU buffer is updated:

```cpp
RealtimeMesh->EditMeshInPlaceRanged(GroupKey,
    [/* captures */](FRealtimeMeshStreamSet& Streams) -> TMap<FRealtimeMeshStreamKey, FInt32Range>
    {
        TMap<FRealtimeMeshStreamKey, FInt32Range> Updated;

        FRealtimeMeshStream* Positions = Streams.Find(FRealtimeMeshStreams::Position);
        if (!Positions) { return Updated; }

        TRealtimeMeshStreamBuilder<FVector3f, void> Position(*Positions);
        for (int32 Index = VertexStart; Index < VertexEnd; ++Index)
        {
            FVector3f V = Position.GetValue(Index);
            V.Z = /* ...new height... */;
            Position.Set(Index, V);
        }

        Updated.Add(FRealtimeMeshStreams::Position, FInt32Range(VertexStart, VertexEnd));
        return Updated;
    });
```

Everything outside the range you name is left exactly as it was.

Both patterns come from `ARealtimeMeshExample_Simple_FastUpdate` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_FastUpdate.cpp`): its full-grid mode uses `EditMeshInPlace` and its middle-band mode `EditMeshInPlaceRanged`.

## Reading data back: ProcessMesh

To read a buffer set's current CPU data without copying it, use `ProcessMesh`. It calls your callback with the `FRealtimeMeshStreamSet` while the lock is held:

```cpp
RealtimeMesh->ProcessMesh(GroupKey, [](const FRealtimeMeshStreamSet& Streams)
{
    // Inspect Streams here. Do NOT keep the reference past this callback.
});
```

Do not keep the reference beyond the callback, and do not write to the same mesh from inside it. If the buffer set does not exist, the callback is not called. `ProcessBufferSet` hands you the buffer set object instead, under the same rules.

## Building off the game thread

A `FRealtimeMeshStreamSet` is plain CPU data, so it is safe to build on a worker thread. The mesh calls are thread safe too: `CreateBufferSet`, `UpdateBufferSet`, `EditMeshInPlace`, `RemoveBufferSet` and the section calls can be made from any thread, even from several threads at once on the same mesh. Each call applies as a whole, and the last one to run wins.

What has to stay on the game thread is anything that touches a `UObject` you don't already hold: creating the mesh, `InitializeRealtimeMesh`, the component, and resolving a `TWeakObjectPtr`. The easy way to respect that is to build on a worker and hop back to the game thread to hand the data over. The helpers are in `Core/RealtimeMeshFuture.h`, in the `RealtimeMesh` namespace:

```cpp
using namespace RealtimeMesh;

TWeakObjectPtr<URealtimeMeshSimple> WeakMesh(RealtimeMesh);

// 1) Build the expensive StreamSet off the game thread.
TFuture<FRealtimeMeshStreamSet> BuildFuture = DoOnAsyncThread([]()
{
    return BuildGridStreamSet(); // pure CPU, safe on a worker thread
});

// 2) Hop back to the game thread to create or update the buffer set.
ContinueOnGameThread(MoveTemp(BuildFuture),
    [WeakMesh](TFuture<FRealtimeMeshStreamSet>&& Result)
    {
        const FRealtimeMeshStreamSet& StreamSet = Result.Get();
        if (URealtimeMeshSimple* Mesh = WeakMesh.Get())
        {
            Mesh->CreateBufferSet(
                FRealtimeMeshBufferSetKey::Create(0, FName("AsyncMesh")), StreamSet);
        }
    });
```

If you'd rather call the mesh straight from the worker, keep the mesh alive for the whole job (hold it in a `TStrongObjectPtr` you create on the game thread before starting) and don't resolve weak pointers on the worker. The returned future can complete on that worker, so do any `UObject` work in its continuation through `ContinueOnGameThread`.

This is the recommended pattern for anything expensive, shown in `ARealtimeMeshExample_Simple_AsyncBuild` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_AsyncBuild.cpp`), which runs the build in `BeginPlay` so it does not restart every time you move the actor in the editor. Capture the mesh with `TWeakObjectPtr` as shown, so the callback does nothing if the mesh was destroyed in the meantime.

## Motion vectors for deforming meshes

A mesh that changes shape every frame ghosts and smears under TSR or TAA, because the renderer does not know where each vertex was last frame. Add a `PositionPrev` stream alongside `Position` to switch on per-vertex motion vectors, and use the Dynamic draw type. Seed it as a copy of `Position`; RMC (and the compute driver) keep it updated from there:

```cpp
using namespace RealtimeMesh;

if (const FRealtimeMeshStream* PositionStream = StreamSet.Find(FRealtimeMeshStreams::Position))
{
    FRealtimeMeshStream PrevStream(FRealtimeMeshStreams::PositionPrev, PositionStream->GetLayout());
    PrevStream.Append(*PositionStream);
    StreamSet.AddStream(MoveTemp(PrevStream));
}
```

After that, every update that changes `Position` (`UpdateBufferSet`, `EditMeshInPlace` and its ranged version) fills `PositionPrev` with the positions from before the update, so that frame's motion vectors show the change. You never write `PositionPrev` yourself:

- Keep it in the stream set you pass to `UpdateBufferSet`, or the update removes it like any other missing stream. Whatever it holds is ignored; a copy of `Position` is fine.
- If an update changes the vertex count, there is nothing to compare against, so that one update shows no motion.
- Motion vectors for deforming meshes need UE 5.6 or later. On UE 5.5 the stream is stored but has no effect.

`ARealtimeMeshExample_Simple_ComputeWave` (Pro examples) lets you toggle the stream to see the difference.

## What the return value is for

Every call that changes geometry (`CreateBufferSet`, `UpdateBufferSet`, `EditMeshInPlace` and its ranged version, `SetSectionVisibility`, and so on) returns a `TFuture<ERealtimeMeshProxyUpdateStatus>`. It completes once the render thread has caught up.

The status is one of:

- `Updated`, the proxy was updated.
- `NoUpdate`, nothing needed updating, or the request was cancelled.
- `NoProxy`, there was no render proxy to update. The change is still made to the mesh data. You get this when no component is rendering the mesh yet, and always on a dedicated server or anything else that can't render.
- `Superseded`, a newer request replaced this one before it was applied, so it changed nothing. Only Pro calls that work in the background and keep just the newest result report this: `Regenerate` and `Construct` on a Constructed mesh, the distance field and Lumen card functions in `URealtimeMeshSDFLibrary`, `BuildAndApplyNaniteResourcesAsync`, and `GenerateAndApplyNaniteAsync` (the **Generate And Apply Nanite** node). The newer request is the one that lands.

If you switch on the status in Blueprint, add a branch for `Superseded` (or use the default pin) so a replaced request doesn't fall through. In C++, a `switch` without a `default` skips it.

You can ignore it completely and the update still happens. Or you can wait on it to chain follow-up work:

```cpp
RealtimeMesh->UpdateBufferSet(GroupKey, MoveTemp(StreamSet))
    .Next([](ERealtimeMeshProxyUpdateStatus Status) { /* ...after the proxy updates... */ });
```

**In Blueprint** there are no futures. The same operations take an `OnComplete` callback pin (`FRealtimeMeshManagedCompletionCallback`) that fires with the same status once the update lands.
