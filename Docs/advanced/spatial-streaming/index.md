---
title: Spatial Streaming
description: Load and unload mesh chunks around the player with the RealtimeMeshSpatial quadtree and LOD streaming state machine.
---

For worlds too big to keep in memory all at once, like procedural terrain or endless grids, you want to stream mesh *chunks* in and out around the player.

The Pro **`RealtimeMeshSpatial`** module does that. A world subsystem tracks where your streaming sources are, and a per-actor manager runs a quadtree and LOD state machine that fires events as chunks load, become visible, hide, and unload.

You provide the geometry. The module decides *which* chunks should exist right now, and *when*.

It pairs naturally with [custom providers](../custom-providers/), where a single shared generator produces the geometry for every chunk and the per-chunk variation lives in the descriptor.

Add the module to your `Build.cs`:

```csharp
PrivateDependencyModuleNames.AddRange(new string[] {
    "RealtimeMeshComponent",
    "RealtimeMeshExt",       // generator plus URealtimeMeshConstructed
    "RealtimeMeshSpatial",   // streaming manager and subsystem
});
```

The worked example, followed throughout this page, is `ARealtimeMeshSpatialStreamingActor` (`Source/RealtimeMeshProExamples/Private/RealtimeMeshSpatialStreamingActor.cpp`). It streams a plane field around the player using the plane generator.

## The pieces

* **`URealtimeMeshSpatialStreamingSubsystem`** is a `UTickableWorldSubsystem`, one per world. It holds the registered streaming *sources* and *managers*, and ticks every manager each frame. You never create it, the engine does. It ticks in the editor and while paused, so streaming keeps working in PIE and in the editor viewport.

* **`URealtimeMeshSpatialStreamingManager`** is a `UObject` you create and own, usually on your streaming actor. It runs the quadtree and LOD traversal and calls your event handlers. You initialise it once and it registers itself with the subsystem.

* **Streaming sources** are the points streaming radiates out from, usually the player. The subsystem adds one automatically at every player's pawn. For anything else that should stream chunks around it, add a `URealtimeMeshSpatialStreamingSourceComponent`.

* **A structure provider** is your implementation of `IRealtimeMeshSpatialStreamingStructureProvider`. It defines the shape of the grid: where it sits, how coarse it can get, whether streaming is 2D or 3D, and which chunks are valid.

## How a chunk is identified

Every event is keyed by a chunk location, which is the unit of streaming:

```cpp
// Source/RealtimeMeshSpatial/Public/RealtimeMeshSpatialComponentLocation.h
struct FRealtimeMeshSpatialComponentLocation
{
    FInt64Vector Location;   // integer grid coordinates
    int32 LOD;               // quadtree level, 0 is finest
};
```

It works directly as a `TMap` key, which is how the example tracks the component it made for each live chunk.

## The lifecycle events

You drive everything through delegates on `FRealtimeMeshSpatialStreamingStateInitParams`:

```cpp
// Source/RealtimeMeshSpatial/Public/RealtimeMeshSpatialStreamingState.h
struct FRealtimeMeshSpatialStreamingStateInitParams
{
    TSharedPtr<RealtimeMesh::IRealtimeMeshSpatialStreamingStructureProvider> ChunkProvider;

    TDelegate<void(const FRealtimeMeshSpatialComponentLocation&)> OnActivateCell;
    TDelegate<void(const FRealtimeMeshSpatialComponentLocation&)> OnDeactivateCell;
    TDelegate<TFuture<bool>(const FRealtimeMeshSpatialComponentLocation&,
                            RealtimeMesh::FRealtimeMeshCancellationToken)> OnLoadCell;
    TDelegate<void(const FRealtimeMeshSpatialComponentLocation&)> OnUnloadCell;

    // Optional: a load that ended without the chunk loading.
    TDelegate<void(const FRealtimeMeshSpatialComponentLocation&,
                   ERealtimeMeshSpatialLoadAbandonReason)> OnLoadCellAbandoned;

    // Width of a chunk at LOD 0, in grid units. Above 0; an even size keeps chunk centers exact.
    uint32 BaseChunkSize = 64;
};
```

A chunk's life goes like this:

1. **`OnLoadCell`** fires when the chunk comes into streaming range. This is the only *async* event: it returns a `TFuture<bool>` so you can build the geometry off the game thread and report success (`true`) or failure (`false`) when you are done. It also gets a `FRealtimeMeshCancellationToken`. Pass it on to your generation work, so the work stops if the chunk leaves range before it finishes. Create the mesh here, but keep it hidden.
2. **`OnActivateCell`** fires when the loaded chunk is close enough to be seen. Show it.
3. **`OnDeactivateCell`** fires when it moves out of the visible band but is still loaded. Hide it, do not destroy it, because it may come back cheaply.
4. **`OnUnloadCell`** fires when it leaves streaming range entirely. Destroy its resources.

Splitting load from activate lets chunks build slightly outside the visible radius, so they appear already finished.

### Cleaning up loads that never finished

`OnUnloadCell` only fires for chunks that finished loading. A load can also end without the chunk ever loading, and anything you created in `OnLoadCell` (a component, a mesh) still has to be destroyed then. That is what **`OnLoadCellAbandoned`** is for. It fires with a reason:

* **`Cancelled`**: the chunk left streaming range, or the manager stopped (`Stop`, `Reset`, or the manager being destroyed), while the load was still running. It fires straight away, at the same moment the token is cancelled. Your work may still be running, so it should check the token; whatever it returns later is ignored.
* **`Failed`**: your future returned `false`. The chunk is tried again later (see below), and that retry is a brand new `OnLoadCell` call.

Put together, this is the rule: **every `OnLoadCell` call is followed by exactly one `OnUnloadCell` or one `OnLoadCellAbandoned`, never both and never neither.** A chunk is never asked to load again until its previous load has ended this way. So if you keep a map from chunk location to whatever you created, you can add to it in `OnLoadCell`, remove from it in the other two, and it will never leak or overwrite a live entry.

`OnLoadCellAbandoned` is optional. If you leave it unbound, the only sign of a cancelled load is its token.

When a chunk switches to finer detail, its smaller chunks are shown before the bigger one is hidden, and when it switches back the bigger chunk is shown first. Either way there is never a frame with a hole in the ground.

### When a load fails

If your `OnLoadCell` future returns `false`, the chunk is not shown and `OnLoadCellAbandoned` fires with `Failed`. The manager tries it again later: first after 1 second, then the wait doubles each time it fails again, up to 30 seconds. It logs one warning the first time a chunk fails, not on every retry. If the chunk goes out of range, its failure history is forgotten: when it comes back into range it is tried again straight away (and warns again if it still fails). A chunk that is waiting to retry doesn't keep `IsStreamingStable()` false, so a chunk that can never load won't stall your loading screen.

While a smaller chunk is missing, the bigger chunk that covers the same area stays visible, so a failed load leaves coarser detail rather than a gap.

It works the other way too. If a bigger chunk fails to load while its smaller chunks are loaded (say the player is walking away and it is time to switch to coarser detail), the smaller chunks stay loaded and visible until the bigger chunk loads. You keep the finer detail for a little longer instead of seeing a gap.

## Defining the grid

The manager needs to know the shape of your world. Implement `IRealtimeMeshSpatialStreamingStructureProvider`:

```cpp
// Source/RealtimeMeshSpatial/Public/RealtimeMeshSpatialValidChunkProvider.h
class IRealtimeMeshSpatialStreamingStructureProvider
{
protected:
    int32 MaxLOD;                       // coarsest LOD the grid streams to
    uint32 bShouldUse3dStreaming : 1;   // false is a 2D quadtree, true is a 3D octree
public:
    int32 GetMaxLOD() const;
    bool ShouldUse3dStreaming() const;

    virtual bool IsCellValid(const FRealtimeMeshSpatialComponentLocation& CellLocation) const = 0;
    virtual FTransform GetGridTransform() const = 0;

    // Optional: lets the manager skip updates in which nothing changed (see below).
    virtual TOptional<uint64> GetStructureRevision() const;
};
```

Set `MaxLOD` and `bShouldUse3dStreaming` in your constructor. `IsCellValid` lets you carve holes or bound the world, by returning `false` for chunks that should not exist. If none of a chunk's smaller chunks are valid, the chunk itself stays visible even up close. `GetGridTransform` places and orients the grid in world space.

**Distances are always in world units.** Moving, rotating or scaling the grid doesn't change how far from the player chunks load and change detail. Scaling the grid by 2 makes every chunk twice as big in the world, but a chunk still loads at the same distance from the player as it would on an unscaled grid. On a 2D grid only the distance across the grid's plane counts, so the player's height above it doesn't matter.

The example's provider is about as simple as it gets, an unbounded 2D grid anchored at the actor:

```cpp
class FExampleChunkProvider : public IRealtimeMeshSpatialStreamingStructureProvider
{
public:
    FExampleChunkProvider(int32 InMaxLOD, const FTransform& InGridTransform)
        : GridTransform(InGridTransform)
    {
        MaxLOD = InMaxLOD;
        bShouldUse3dStreaming = false;
    }
    virtual bool IsCellValid(const FRealtimeMeshSpatialComponentLocation& Cell) const override { return true; }
    virtual FTransform GetGridTransform() const override { return GridTransform; }
    // Every cell is always valid, so the answers never change.
    virtual TOptional<uint64> GetStructureRevision() const override { return 0; }
private:
    FTransform GridTransform;
};
```

> **Get your sizes to agree.** The manager's chunk size and your generator's per-chunk size have to match, so that each generated patch exactly fills its streaming chunk. Set the size once, in `BaseChunkSize` on the init params (it defaults to `64` grid units), and read it back with `Manager->GetBaseChunkSize()` wherever you build a chunk, as the example does. A chunk at LOD *n* covers `BaseChunkSize << n` units. If the two sizes drift apart you get visible seams or overlaps, and it is not obvious why.

### Skipping updates when nothing changed

Every update, the manager walks the grid to decide which chunks should exist. When the player stands still that walk usually finds nothing to do, and on a big grid it still costs time. The manager can skip it, but only if it knows your provider's `IsCellValid` answers haven't changed, and only your provider knows that.

So it is opt in. Override **`GetStructureRevision`** to return a number that stays the same for as long as `IsCellValid` gives the same answers, and changes whenever they change:

* A provider whose answers never change (like the example's) returns a constant, such as `0`.
* A provider that opens up more of the world over time keeps a counter and adds one each time it does.

With a revision, an update is skipped when the revision, the sources, the grid's transform, `MaxLOD` and the 2D or 3D setting are all the same as last time, no load has finished and no failed chunk is due for its retry. Without one (the default), every update walks the grid, so a provider whose answers change is always picked up.

`Manager->MarkStructureDirty()` makes the next update walk the grid whatever the revision says.

## Wiring it up

The manager's control surface:

```cpp
// URealtimeMeshSpatialStreamingManager
void Initialize(const FRealtimeMeshSpatialStreamingStateInitParams& InitParams, bool bAutoStart = true);
void Start();
void Stop();
void Reset();
bool IsStreamingStable() const;   // nothing pending and nothing changed last frame
uint32 GetBaseChunkSize() const;  // the size from the init params
void MarkStructureDirty();        // walk the whole grid on the next update
```

`Initialize` takes your parameters and, when `bAutoStart` is true, registers with the subsystem so it starts ticking immediately. `Start` and `Stop` toggle that registration, and `Reset` tears everything down. `Stop` and `Reset` end every chunk: loaded chunks get `OnDeactivateCell` (if they were visible) and then `OnUnloadCell`, and loads still running get `OnLoadCellAbandoned` with `Cancelled`.

You can call `Initialize`, `Start`, `Stop`, `Reset` and `MarkStructureDirty` from inside any of your callbacks, and you can let the manager be destroyed there too. If the manager is in the middle of going through its chunks when you do (during an update, or a `Stop` or `Reset`), `Initialize`, `Start`, `Stop` and `Reset` wait until it has finished, then run in the order you called them. Every load still ends exactly once.

`IsStreamingStable()` returns true once every pending load and unload has settled, which is useful for gating teleports, screenshots, or "world is ready" logic.

From the example's `BeginPlay`:

```cpp
void ARealtimeMeshSpatialStreamingActor::BeginPlay()
{
    Super::BeginPlay();

    // Resolve the shared generator from the config picked in the editor.
    Generator = FRealtimeMeshProviderRegistry::Get().CreateGenerator(ProviderConfig);
    if (!Generator.IsValid())
    {
        return;
    }

    ChunkProvider = MakeShared<FExampleChunkProvider>(MaxLOD, GetActorTransform());
    Manager = NewObject<URealtimeMeshSpatialStreamingManager>(this);

    FRealtimeMeshSpatialStreamingStateInitParams Init;
    Init.ChunkProvider = ChunkProvider;
    Init.OnLoadCell.BindUObject(this, &ARealtimeMeshSpatialStreamingActor::OnLoadCell);
    Init.OnActivateCell.BindUObject(this, &ARealtimeMeshSpatialStreamingActor::OnActivateCell);
    Init.OnDeactivateCell.BindUObject(this, &ARealtimeMeshSpatialStreamingActor::OnDeactivateCell);
    Init.OnUnloadCell.BindUObject(this, &ARealtimeMeshSpatialStreamingActor::OnUnloadCell);
    Init.OnLoadCellAbandoned.BindUObject(this, &ARealtimeMeshSpatialStreamingActor::OnLoadCellAbandoned);
    Init.BaseChunkSize = GBaseChunkSize;   // 64

    // bAutoStart registers with the streaming subsystem, which then ticks and drives us.
    Manager->Initialize(Init, /*bAutoStart*/ true);
}
```

And tearing down cleanly in `EndPlay`. Resetting the manager ends every chunk through the callbacks above, which destroys their components. The loop after it is only a safety net:

```cpp
void ARealtimeMeshSpatialStreamingActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (Manager)
    {
        Manager->Reset();
        Manager = nullptr;
    }
    for (auto& Pair : CellComponents)
    {
        if (Pair.Value) { Pair.Value->DestroyComponent(); }
    }
    CellComponents.Empty();
    Super::EndPlay(EndPlayReason);
}
```

## Handling the events

### Load: build the mesh, return a future

`OnLoadCell` creates a `URealtimeMeshComponent`, positions it at the chunk corner, initialises a `URealtimeMeshConstructed`, binds the shared generator with a per-chunk descriptor, and kicks off `Regenerate` with the cancellation token. It returns that future mapped to `bool`: a cancelled generation counts as a failed load. `Regenerate` reports `NoUpdate` both when it had nothing to change (an empty chunk, for example) and when it gave up, so the example doesn't treat `NoUpdate` as a failure; otherwise an empty chunk would be retried forever.

The component starts hidden. Activation is what makes it visible.

```cpp
TFuture<bool> ARealtimeMeshSpatialStreamingActor::OnLoadCell(
    const FRealtimeMeshSpatialComponentLocation& Cell, FRealtimeMeshCancellationToken CancellationToken)
{
    const uint32 BaseChunkSize = Manager->GetBaseChunkSize();
    const int64 ChunkSize = int64(BaseChunkSize) << Cell.LOD;
    const FVector Corner(double(Cell.Location.X) * ChunkSize, double(Cell.Location.Y) * ChunkSize, 0.0);

    // Attach, place and hide before registering, so the component never shows up in the wrong place.
    URealtimeMeshComponent* Component = NewObject<URealtimeMeshComponent>(this);
    Component->SetupAttachment(RootComponent);
    Component->SetRelativeLocation(Corner);
    Component->SetVisibility(false);              // shown later, in OnActivateCell
    Component->RegisterComponent();
    CellComponents.Add(Cell, Component);

    URealtimeMeshConstructed* Mesh = Component->InitializeRealtimeMesh<URealtimeMeshConstructed>();
    if (!Mesh)
    {
        return MakeFulfilledPromise<bool>(false).GetFuture();
    }

    // Per-chunk descriptor. Same generator, different chunk.
    FRealtimeMeshPlaneCellDescriptor Descriptor;
    Descriptor.CellLocation = FIntPoint(int32(Cell.Location.X), int32(Cell.Location.Y));
    Descriptor.LOD = Cell.LOD;
    Descriptor.CellSize = FVector2f(float(BaseChunkSize), float(BaseChunkSize));
    Descriptor.CellHeight = CellHeight;

    Mesh->SetGenerator(Generator.ToSharedRef(), FInstancedStruct::Make(Descriptor));

    // Only a cancelled request is a failed load; NoUpdate can mean there was nothing to change.
    return Mesh->Regenerate(FRealtimeMeshDirtyFlags::AllDirty(), CancellationToken)
        .Next([CancellationToken](ERealtimeMeshProxyUpdateStatus)
        {
            return !CancellationToken.IsCancelled();
        });
}
```

The component goes into the `CellComponents` map before generation starts. If the mesh can't be created, the function returns `false` straight away, and `OnLoadCellAbandoned` then removes the component like any other failed load.

Every chunk shares the generator resolved in `BeginPlay`; only the descriptor differs.

### Activate and deactivate: just visibility

```cpp
void ARealtimeMeshSpatialStreamingActor::OnActivateCell(const FRealtimeMeshSpatialComponentLocation& Cell)
{
    if (URealtimeMeshComponent* Component = CellComponents.FindRef(Cell))
    {
        Component->SetVisibility(true, true);
    }
}

void ARealtimeMeshSpatialStreamingActor::OnDeactivateCell(const FRealtimeMeshSpatialComponentLocation& Cell)
{
    if (URealtimeMeshComponent* Component = CellComponents.FindRef(Cell))
    {
        Component->SetVisibility(false, true);
    }
}
```

### Unload and abandon: destroy

Both end the chunk's load, so both release what `OnLoadCell` made:

```cpp
void ARealtimeMeshSpatialStreamingActor::OnUnloadCell(const FRealtimeMeshSpatialComponentLocation& Cell)
{
    ReleaseCell(Cell);
}

void ARealtimeMeshSpatialStreamingActor::OnLoadCellAbandoned(const FRealtimeMeshSpatialComponentLocation& Cell,
                                                             ERealtimeMeshSpatialLoadAbandonReason Reason)
{
    ReleaseCell(Cell);
}

void ARealtimeMeshSpatialStreamingActor::ReleaseCell(const FRealtimeMeshSpatialComponentLocation& Cell)
{
    TObjectPtr<URealtimeMeshComponent> Component;
    if (CellComponents.RemoveAndCopyValue(Cell, Component) && Component)
    {
        Component->DestroyComponent();
    }
}
```

## Streaming sources

The subsystem adds a source automatically at the pawn of every player, whatever kind of pawn it is (a Character, a vehicle, a spectator). It skips a player when the player controller or the pawn has a streaming source component, so the component's settings win. Without a player, an editor world streams around the level viewport. While Play In Editor runs, editor worlds stop following the viewport, and every PIE client world keeps following its own players.

To stream around anything else, or to change a player's range, attach a `URealtimeMeshSpatialStreamingSourceComponent`:

```cpp
// Source/RealtimeMeshSpatial/Public/RealtimeMeshSpatialStreamingSourceComponent.h
UCLASS(Meta = (BlueprintSpawnableComponent))
class URealtimeMeshSpatialStreamingSourceComponent : public UActorComponent,
                                                     public IRealtimeMeshSpatialStreamingSourceProvider
{
public:
    UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Streaming") void EnableStreamingSource();
    UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Streaming") void DisableStreamingSource();
    UFUNCTION(BlueprintPure,     Category = "RealtimeMesh|Streaming") bool IsStreamingSourceEnabled() const;

    // True once every manager in this world has settled its loads and unloads.
    UFUNCTION(BlueprintCallable, Category = "RealtimeMesh|Streaming") bool IsStreamingStable() const;
};
```

The component registers itself and reports its owning actor's position each frame. `IsStreamingStable()` is useful for holding gameplay back until the world around the player has finished building.

The component also has the range settings, under RealtimeMesh, Streaming in the details panel and in Blueprint. They are the fields of `FRealtimeMeshSpatialStreamingSource`, and all distances are in world units (centimeters). The source's `Name` and `DebugColor` fields, and the component's **Debug Color**, are deprecated: nothing reads them, and debug drawing colors cells by LOD. For each LOD level n, where 0 is the finest and `BaseChunkSize` is the manager's chunk size:

```
Distance(n)          = StreamingDistanceMultiplier * BaseChunkSize * 2^(n + 1) * (1 / LODVisibilityThreshold)^(1 / LODFalloff)
StreamingDistance(n) = Distance(n) + StreamingOffset, but at most MaxVisibilityDistance
RenderingDistance(n) = Distance(n) + VisibleOffset,  but at most MaxVisibilityDistance
```

* A chunk of LOD n loads while a source is within `StreamingDistance(n)` of its center.
* A loaded chunk shows at its own LOD when every source is farther than `RenderingDistance(n - 1)`. Closer than that, its smaller chunks show instead, once they have all loaded.
* **`StreamingDistanceMultiplier`** (3 by default) scales every distance. This is the one to change first.
* **`StreamingOffset`** (128) and **`VisibleOffset`** (32) are added on top. Keep `StreamingOffset` bigger, so a chunk has loaded by the time it should show.
* **`LODVisibilityThreshold`** (1) below 1 pushes every LOD farther out; above 1 pulls them in. **`LODFalloff`** (1) softens its effect: the higher it is, the less the threshold changes anything.
* **`MaxVisibilityDistance`** (100000) is the limit: nothing loads or shows beyond it, and the coarsest LOD a source uses is the first one that reaches it.

A common mistake is setting `MaxVisibilityDistance`, `LODFalloff` or `LODVisibilityThreshold` to 0. The source is then ignored and nothing streams around it.
