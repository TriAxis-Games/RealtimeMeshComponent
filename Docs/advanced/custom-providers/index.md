---
title: Custom Providers
description: Write a reusable, thread-safe mesh generator with FRealtimeMeshGenerator and drive a Constructed mesh from it.
---

A *generator* answers one question: "given this descriptor, produce the requested parts of a mesh."

It holds no per-mesh state and no `UObject` references, so one generator can be shared across many meshes and called concurrently on worker threads. In [spatial streaming](../spatial-streaming/), hundreds of chunks share a single generator.

Generators live in the Pro **`RealtimeMeshExt`** module. Add it to `PrivateDependencyModuleNames` in your `Build.cs`:

```csharp
PrivateDependencyModuleNames.AddRange(new string[] {
    "RealtimeMeshComponent",
    "RealtimeMeshExt",   // FRealtimeMeshGenerator, URealtimeMeshConstructed
});
```

Everything here is in the `RealtimeMesh::` namespace. The worked example is `FRealtimeMeshPlaneGenerator`, a procedural sine-height plane, in `Source/RealtimeMeshExt/Public/Factory/RealtimeMeshGeneratorPlane.h` with its implementation in the matching `Private/Factory/RealtimeMeshGeneratorPlane.cpp`. This page walks through it phase by phase.

## The two halves of a generator

A generator keeps *fixed configuration* separate from *per-mesh identity*:

* **Config** is set once per configured generator and shared by every mesh it drives: grid resolution, UV scale, material choices. It doubles as the editor surface, since a designer picks and edits it through an `FInstancedStruct` dropdown.
* **Descriptor** is the identity of one particular mesh, supplied at generation time: cell coordinates, LOD, seed. It travels *in the request* rather than sitting in a map inside the generator.

Do not cache per-mesh state on the generator between calls; that is what keeps it safe off the game thread.

## The base class and its phases

Every generator derives from `FRealtimeMeshGenerator`. You override only the parts you produce and the rest default to producing nothing. `GetStructure()` and `GetBufferSet()` are required, because a generator that produces no geometry would be pointless. Bounds, collision, and Nanite are all optional.

> Generators written for earlier versions use the older *section group* names (`GetSectionGroup`, `FRealtimeMeshSectionGroupData`). They still compile, with a deprecation warning, and mean the same as the buffer set names.

```cpp
// Source/RealtimeMeshExt/Public/Factory/RealtimeMeshGenerator.h
class FRealtimeMeshGenerator : public TSharedFromThis<FRealtimeMeshGenerator>
{
public:
    // Which thread(s) the phases may run on. Async by default.
    virtual ERealtimeMeshThreadType AllowedThread() const { return ERealtimeMeshThreadType::AsyncThread; }

    // The descriptor struct this generator reads. Null accepts any descriptor.
    virtual const UScriptStruct* GetDescriptorType() const { return nullptr; }

    // Work out shared data once per update, for the phases below to read. Optional.
    virtual void PreUpdate(const FRealtimeMeshGenerationRequest& Request,
                           FRealtimeMeshGenerationScratch& OutScratch) const {}

    // The LOD and buffer set layout for this mesh, with each buffer set's config. (required)
    virtual FRealtimeMeshStructure GetStructure(const FRealtimeMeshGenerationRequest& Request,
                                                const FRealtimeMeshGenerationScratch& Scratch) const = 0;

    // Fill the streams and sections for one buffer set. Called once per out-of-date buffer set. (required)
    virtual void GetBufferSet(const FRealtimeMeshGenerationRequest& Request,
                              const FRealtimeMeshGenerationScratch& Scratch,
                              const FRealtimeMeshBufferSetKey& BufferSetKey,
                              FRealtimeMeshBufferSetData& OutData) const;

    // Mesh bounds. Default: unset, meaning existing bounds are left alone.
    virtual TOptional<FBoxSphereBounds3f> GetBounds(const FRealtimeMeshGenerationRequest& Request,
                                                    const FRealtimeMeshGenerationScratch& Scratch) const;

    // Collision. Return Set, Clear, or Unchanged (the default).
    virtual ERealtimeMeshGeneratorDataAction GetCollision(const FRealtimeMeshGenerationRequest& Request,
                                                          const FRealtimeMeshGenerationScratch& Scratch,
                                                          FRealtimeMeshCollisionInfo& OutCollision) const;

    // Nanite resources. Return Set, Clear, or Unchanged (the default).
    virtual ERealtimeMeshGeneratorDataAction GetNanite(const FRealtimeMeshGenerationRequest& Request,
                                                       const FRealtimeMeshGenerationScratch& Scratch,
                                                       FRealtimeMeshNaniteResourcesPtr& OutNanite) const;
};
```

The orchestrator (`FRealtimeMeshConstructed::Construct`) only calls the phases whose dirty bit is set, so partial updates stay cheap. Regenerating just the bounds does not re-run geometry.

### What's in a request

```cpp
struct FRealtimeMeshGenerationRequest
{
    FInstancedStruct Descriptor;              // per-mesh identity (your descriptor struct)
    FRealtimeMeshDirtyFlags DirtyFlags;       // which parts to regenerate
    FRealtimeMeshCancellationToken CancellationToken;
    uint64 RequestId;                         // grows with every Construct on the same mesh

    template <typename T> const T& Get() const;     // Request.Get<FMyDescriptor>()
    template <typename T> const T* GetPtr() const;  // null if the descriptor isn't a T
    template <typename T> bool IsDescriptorOfType() const;
};
```

`Get<T>()` unwraps the descriptor into your concrete struct. It asserts if the descriptor is some other type, so declare the type you expect with `GetDescriptorType()` (or use `TRealtimeMeshProvider`, below, which does it for you). The mesh then checks the descriptor before any of your phases run: a wrong or missing descriptor logs an error and nothing is generated.

`PreUpdate()` is where you compute anything several phases need, for example a sampled density field, and stash it in the `FRealtimeMeshGenerationScratch`. Every phase then reads it from there, so a full update computes it once rather than once per phase.

## Threading

`AllowedThread()` decides where the phases run. The default, `ERealtimeMeshThreadType::AsyncThread`, means **all** of them (`PreUpdate`, `GetStructure`, `GetBufferSet`, `GetBounds`, `GetCollision`, `GetNanite`) run on a worker thread.

If a phase genuinely has to touch game-thread-only state, override `AllowedThread()` to return `ERealtimeMeshThreadType::GameThread`. You give up all the concurrency, though, so prefer keeping everything async and passing what you need through the descriptor instead. The values are flags (`RenderThread`, `GameThread`, `AsyncThread`, `Any`) defined in `Core/RealtimeMeshFuture.h`.

Whatever `AllowedThread()` says, the final commit of generated data onto the mesh always happens on the game thread. The orchestrator handles that for you.

Because the phases can run on a worker, `FRealtimeMeshBufferSetData` holds no `UObject` pointers. Materials are passed as paths (see [Materials](#materials) below) and turned back into materials on the game thread.

### Overlapping updates

You can start a new update before the last one has finished, for example every frame while a designer drags a slider. Each update on a mesh gets a number that grows by one each time, and results are applied in that order:

* A result that finishes after a newer one has already been applied is thrown away. Its future resolves `Superseded`.
* So nothing gets lost, a new update also redoes whatever older, still running updates were asked to do. If an older update was changing the structure, the newer one changes it too.
* An update that doesn't rebuild the structure works against the layout the mesh had when the update started. If that layout changes before it finishes, the result is thrown away, and its future resolves `Superseded` too.
* Cancelling an update through its cancellation token stops it from being applied (its future resolves `NoUpdate`), and `Reset()` throws away every update still running (they resolve `Superseded`).
* An update started while another is being applied (for example from an `OnRenderDataChanged` handler, which applying a result can trigger, or from another thread) waits until that one is finished, so it always sees a complete result.

So `Superseded` means a newer update or a `Reset()` replaced this one, and `NoUpdate` means it was cancelled, refused (a descriptor of the wrong type, a structure with no LODs; the log says which) or had nothing to change.

## The convenience base: TRealtimeMeshProvider

Most generators do not want to unwrap the config `FInstancedStruct` by hand. `TRealtimeMeshProvider<TConfigType, TDescriptorType>` stores a typed, value-copied config, declares your descriptor type, and gives you `GetConfig()` and `GetDescriptor(Request)`:

```cpp
template <typename TConfigType, typename TDescriptorType = void>
class TRealtimeMeshProvider : public FRealtimeMeshGenerator
{
public:
    using FConfig = TConfigType;
    using FDescriptor = TDescriptorType;
    explicit TRealtimeMeshProvider(const TConfigType& InConfig) : Config(InConfig) {}
    const TConfigType& GetConfig() const { return Config; }

    // Returns TDescriptorType's struct, so the mesh checks the descriptor for you.
    virtual const UScriptStruct* GetDescriptorType() const override;
    // The request's descriptor as a TDescriptorType.
    static const TDescriptorType& GetDescriptor(const FRealtimeMeshGenerationRequest& Request);
protected:
    TConfigType Config;
};
```

Your config struct must derive from `FRealtimeMeshProviderConfig`, a `USTRUCT`. That is what marks it as a provider config and lets the editor filter its dropdown to valid choices. Your descriptor can be any `USTRUCT` as far as the mesh is concerned, but to show up in a descriptor dropdown filtered with `BaseStruct = "...RealtimeMeshGeneratorDescriptor"` (like the one on `ARealtimeMeshConstructedActor`) it must derive from `FRealtimeMeshGeneratorDescriptor`. Leave `TDescriptorType` as `void` if your generator reads no descriptor.

## Worked example: the plane generator

### 1. The config and descriptor

From `RealtimeMeshGeneratorPlane.h`. The config is the editor surface. The descriptor is the per-chunk identity that the streaming layer, or a one-off caller, supplies.

```cpp
USTRUCT(BlueprintType)
struct FRealtimeMeshPlaneProviderConfig : public FRealtimeMeshProviderConfig
{
    GENERATED_BODY()

    // Number of quads per side of the grid.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Plane")
    FIntPoint GridSize = FIntPoint(128, 128);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Plane")
    FVector2f UVScale = FVector2f(1.0f / 1.28f, 1.0f / 1.28f);
};

USTRUCT(BlueprintType)
struct FRealtimeMeshPlaneCellDescriptor : public FRealtimeMeshGeneratorDescriptor
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Plane")
    FIntPoint CellLocation = FIntPoint(0, 0);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Plane")
    int32 LOD = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Plane")
    FVector2f CellSize = FVector2f(64.0f, 64.0f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RealtimeMesh|Plane")
    float CellHeight = 256.0f;
};
```

Both have to be `USTRUCT`s. That is a hard requirement, because they travel as `FInstancedStruct` payloads across the worker thread boundary.

### 2. The generator class

```cpp
namespace RealtimeMesh
{
    class FRealtimeMeshPlaneGenerator
        : public TRealtimeMeshProvider<FRealtimeMeshPlaneProviderConfig, FRealtimeMeshPlaneCellDescriptor>
    {
        static const FRealtimeMeshBufferSetKey MainBufferSet;
        static const FRealtimeMeshSectionKey MainSection;

    public:
        using TRealtimeMeshProvider::TRealtimeMeshProvider;   // inherit the (const FConfig&) constructor

        virtual FRealtimeMeshStructure GetStructure(const FRealtimeMeshGenerationRequest& Request,
                                                    const FRealtimeMeshGenerationScratch& Scratch) const override;
        virtual void GetBufferSet(const FRealtimeMeshGenerationRequest& Request,
                                  const FRealtimeMeshGenerationScratch& Scratch,
                                  const FRealtimeMeshBufferSetKey& BufferSetKey,
                                  FRealtimeMeshBufferSetData& OutData) const override;
        virtual TOptional<FBoxSphereBounds3f> GetBounds(const FRealtimeMeshGenerationRequest& Request,
                                                        const FRealtimeMeshGenerationScratch& Scratch) const override;
    };
}
```

It overrides only the three phases it needs. The second template argument declares the descriptor type, so a mesh given anything else refuses to generate. The plane keys everything to one buffer set in one LOD, declared as static members.

### 3. GetStructure, the layout

Return the LOD and buffer set skeleton, with the config for each buffer set (`FRealtimeMeshBufferSetConfig`): its draw type (`Static` for geometry that rarely changes, `Dynamic` for geometry you update often), whether compute shaders can write to it (`bComputeWritable`), whether it gets ray tracing geometry (`bGenerateRayTracingGeometry`, on by default), and whether a static buffer set can be edited in place from the CPU (`bCPUWritable`). The plane uses a single LOD with a single static buffer set:

```cpp
FRealtimeMeshStructure FRealtimeMeshPlaneGenerator::GetStructure(
    const FRealtimeMeshGenerationRequest& Request, const FRealtimeMeshGenerationScratch& Scratch) const
{
    FRealtimeMeshStructure Structure;
    Structure.LODs.SetNum(1);
    Structure.LODs[0].AddBufferSet(MainBufferSet, FRealtimeMeshBufferSetConfig(ERealtimeMeshSectionDrawType::Static));
    return Structure;
}
```

When the structure is applied, buffer sets that already exist keep their data and get the new config if it changed, new ones are created, and ones you left out are removed. A structure with no LODs is an error: it is logged and the mesh is left as it was.

> **Common mistake:** changing a buffer set's draw type or compute-writable setting changes how its GPU buffers are made, and the mesh keeps no CPU copy to rebuild them from. So the buffer set starts over, and that update must supply all of its streams, even if it normally leaves some out with `bReplaceAllExistingStreams = false`.

### 4. GetBufferSet, the geometry

This is where the mesh actually gets built, into `OutData`. It runs once per out-of-date buffer set.

You unwrap the descriptor with `GetDescriptor(Request)`, then build streams with the usual [stream builders](../../keyconcepts/). Here that means a `TRealtimeMeshBuilderLocal` writing straight into `OutData.Streams`:

```cpp
void FRealtimeMeshPlaneGenerator::GetBufferSet(
    const FRealtimeMeshGenerationRequest& Request, const FRealtimeMeshGenerationScratch& Scratch,
    const FRealtimeMeshBufferSetKey& BufferSetKey, FRealtimeMeshBufferSetData& OutData) const
{
    const FRealtimeMeshPlaneCellDescriptor& Cell = GetDescriptor(Request);
    const FIntPoint GridSize = Config.GridSize;                       // from the config
    const FVector2f Size = Cell.CellSize * FMath::Pow(2.0f, static_cast<float>(Cell.LOD));

    OutData.bReplaceAllExistingStreams = true;
    OutData.bAutoCreatePolygroupSections = true;
    OutData.SectionConfigs.Add(MainSection, FRealtimeMeshSectionConfig());

    TRealtimeMeshBuilderLocal Builder(OutData.Streams);
    Builder.EnableTangents();
    Builder.EnablePolyGroups();
    Builder.EnableTexCoords();

    // ... sample a sine-height field over the (GridSize+1)^2 grid, adding a vertex per sample ...
    Builder.AddVertex(FVector3f(X * GridSpacing.X, Y * GridSpacing.Y, Height))
        .SetTexCoord(UVOffset + FVector2f(X, Y) * UVStepSize)
        .SetTangents(Normal, Binormal, Tangent);

    // ... then two triangles per quad ...
    Builder.AddTriangle(BaseIndex, BaseIndexNextRow + 1, BaseIndex + 1);
    Builder.AddTriangle(BaseIndex, BaseIndexNextRow, BaseIndexNextRow + 1);
}
```

Notice how the config and the descriptor divide the work. The config (`GridSize`, `UVScale`) sets the resolution, shared by every chunk. The descriptor (`CellLocation`, `LOD`, `CellSize`, `CellHeight`) places and sizes this one.

The `FRealtimeMeshBufferSetData` fields (`bReplaceAllExistingStreams`, `bReplaceAllExistingSections`, `bAutoCreatePolygroupSections`, `SectionConfigs`, `SectionRanges`, `MaterialSlots`) control how the streams you built get merged into the mesh. The three flags are all on by default. With `bAutoCreatePolygroupSections` on, every poly group becomes a section with its stream range worked out for you (one section covers the whole buffer set when there is no `PolyGroups` stream); turn it off and list each section's range in `SectionRanges` yourself.

### Materials

A buffer set lists the material slots it needs in `OutData.MaterialSlots`, and each section's `MaterialSlot` is an index into that list. Each entry is a slot name and a material **path** (an `FSoftObjectPath`), not a material pointer, because this code may run on a worker thread where holding a `UObject` pointer isn't safe:

```cpp
// In your config: a soft reference, which is safe to read on any thread.
UPROPERTY(EditAnywhere, Category = "MyGenerator")
TSoftObjectPtr<UMaterialInterface> GroundMaterial;

// In GetBufferSet:
OutData.MaterialSlots.Add(FRealtimeMeshGeneratedMaterialSlot(Config.GroundMaterial.ToSoftObjectPath(), "Ground"));
OutData.SectionConfigs.Add(MainSection, FRealtimeMeshSectionConfig(0));   // slot 0 of this list
```

Each buffer set gets its own mesh material slots, named `<buffer set key>_<slot name>` (or `_Mat<index>` when the name is empty), and they keep the same index every time the mesh regenerates. A few rules keep this safe:

* When a buffer set goes away, all its slots are released. When it lists fewer slots, the extra ones are released too, unless it sets `bReplaceAllExistingSections = false`: then sections it didn't list again may still use them, so they are kept.
* Released slots are left empty and reused by later buffer sets, but only while they are still empty: a released slot you fill yourself (with `SetupMaterialSlot`) stays yours.
* When `MaterialSlots` has entries, every section's `MaterialSlot` must be an index into it. One that isn't is logged as an error and the section uses the buffer set's first slot. When `MaterialSlots` is empty, `MaterialSlot` is used as a mesh slot index, unchanged.

> **Common mistake:** the path is turned into a material on the game thread when the result is applied, and nothing is loaded at that point. If the material isn't already in memory, the slot stays empty (the section draws with the engine's default material) and a warning is logged. Load your materials on the game thread before you generate, and keep them loaded with a hard reference, for example a `UPROPERTY` on the actor that owns the mesh.

### 5. GetBounds, cheap and separate

Bounds are their own phase so they can be recalculated without rebuilding any geometry. Return an unset `TOptional` to leave the existing bounds alone:

```cpp
TOptional<FBoxSphereBounds3f> FRealtimeMeshPlaneGenerator::GetBounds(
    const FRealtimeMeshGenerationRequest& Request, const FRealtimeMeshGenerationScratch& Scratch) const
{
    const FRealtimeMeshPlaneCellDescriptor& Cell = GetDescriptor(Request);
    const FVector2f Size = Cell.CellSize * FMath::Pow(2.0f, static_cast<float>(Cell.LOD));
    const FVector3f Extent = FVector3f(Size.X, Size.Y, Cell.CellHeight);
    return FBoxSphereBounds3f(FBox3f(FVector3f::ZeroVector, Extent));
}
```

### 6. Collision and Nanite

The plane doesn't make collision or Nanite data, so it leaves `GetCollision` and `GetNanite` alone. If yours does, return one of three answers:

* `ERealtimeMeshGeneratorDataAction::Set`, after filling the output, to replace what the mesh has.
* `ERealtimeMeshGeneratorDataAction::Clear` to remove it, for example when a chunk becomes empty.
* `ERealtimeMeshGeneratorDataAction::Unchanged`, the default, to keep what the mesh already has.

```cpp
ERealtimeMeshGeneratorDataAction FMyGenerator::GetCollision(const FRealtimeMeshGenerationRequest& Request,
    const FRealtimeMeshGenerationScratch& Scratch, FRealtimeMeshCollisionInfo& OutCollision) const
{
    if (IsEmptyChunk(GetDescriptor(Request)))
    {
        return ERealtimeMeshGeneratorDataAction::Clear;
    }
    OutCollision.ComplexGeometry.Add(BuildCollisionMesh(GetDescriptor(Request)));
    return ERealtimeMeshGeneratorDataAction::Set;
}
```

Collision is cooked on the same thread as the phase, so a big collision mesh doesn't stall the game thread.

For `GetNanite`, build the resources with `BuildNaniteResources` from the `RealtimeMeshNanite` module (see [Runtime Nanite](../../rendering/nanite/#build-and-apply-in-one-call)). It can run on any thread, so it is safe inside the phase. Returning `Set` with null resources clears the mesh's Nanite data, the same as `Clear`, so check the build result and return `Unchanged` if you want a failed build to keep the old data.

## Registering a generator

Registration is what connects a config struct type to the generator that handles it. Once registered, picking that config struct in the editor resolves to your generator with no extra wiring.

Add one line at file scope inside `namespace RealtimeMesh` in the generator's `.cpp`:

```cpp
// In RealtimeMeshGeneratorPlane.cpp
namespace RealtimeMesh
{
    RMC_REGISTER_PROVIDER(FRealtimeMeshPlaneGenerator, FRealtimeMeshPlaneProviderConfig)
    // ... phase implementations ...
}
```

`RMC_REGISTER_PROVIDER(GeneratorType, ConfigType)` registers the pair with `FRealtimeMeshProviderRegistry` once the object system is ready. It also records the generator's descriptor type, which `FRealtimeMeshProviderRegistry::Get().GetDescriptorType(ConfigStruct)` returns, so editor code can offer the right descriptor for a config.

`GeneratorType` needs a constructor taking `const ConfigType&`, which `TRealtimeMeshProvider<ConfigType>` gives you for free.

To build a generator from a config at runtime, ask the registry:

```cpp
FInstancedStruct ProviderConfig = /* picked in the editor, or FInstancedStruct::Make(MyConfig) */;
FRealtimeMeshGeneratorPtr Generator =
    FRealtimeMeshProviderRegistry::Get().CreateGenerator(ProviderConfig);
if (!Generator.IsValid())
{
    // that config type wasn't registered
}
```

`CreateGenerator` returns null if the config type is not registered or the struct is invalid, so always check.

To let designers pick a config in the editor, expose it as a filtered `FInstancedStruct` property. See [Picking a generator in the editor](../../mesh-types/realtime-mesh-constructed/#picking-a-generator-in-the-editor).

## Using a generator

Bind a generator and a descriptor to a `URealtimeMeshConstructed` with `SetGenerator`, then call `Regenerate`. See [RealtimeMesh Constructed](../../mesh-types/realtime-mesh-constructed/). The [spatial streaming](../spatial-streaming/) example drives one Constructed mesh per chunk from a single shared generator.

## Upgrading a generator written for an earlier version

The generator interface changed in v5.4.1. The compiler points at each place that needs work, as long as your overrides are marked `override` (for `GetNanite`, the old signature is declared `final` in the base class, so it fails to compile even without `override`):

* **Names.** The section group names are now buffer set names: `GetSectionGroup` is `GetBufferSet`, `FRealtimeMeshSectionGroupData` is `FRealtimeMeshBufferSetData`, `FRealtimeMeshLODStructure::SectionGroups` and `AddSectionGroup` are `BufferSets` and `AddBufferSet`, `MarkSectionGroupDirty` and `IsSectionGroupDirty` on `FRealtimeMeshDirtyFlags` are `MarkBufferSetDirty` and `IsBufferSetDirty`, and in a subclass of `FRealtimeMeshConstructed`, `ApplySectionGroupUpdate` is `ApplyBufferSetUpdate`. The old names still compile, with a deprecation warning, and forward to the new ones, so you can rename at your own pace: the base `GetBufferSet` calls your `GetSectionGroup` override, and entries you add to `SectionGroups` are applied as if they were in `BufferSets` (`BufferSets` wins for a key that is in both). A generator that overrides neither `GetBufferSet` nor `GetSectionGroup` compiles, but reports an error when it runs and its buffer sets come out empty.
* **Buffer set layout.** `FRealtimeMeshLODStructure::BufferSets` is a map from key to `FRealtimeMeshBufferSetConfig`. `BufferSets.Add(Key)` gives a default (static) config; use `AddBufferSet(Key, Config)` to pick another. A loop over it gets key and config pairs (`Pair.Key`). The `DrawType` field of the generated data and `FRealtimeMeshStructure::Config` are gone: they were never applied. Put the draw type in the buffer set's config instead.
* **Materials.** `OutData.Materials` (material pointers) is now `OutData.MaterialSlots`, a list of slot names and material paths. Replace `OutData.Materials.Add(Material)` with `OutData.MaterialSlots.Add(FRealtimeMeshGeneratedMaterialSlot(MaterialPath))`, where the path comes from a `TSoftObjectPtr` or `FSoftObjectPath` in your config, and keep the material loaded on the game thread.
* **Collision and Nanite.** `GetCollision` and `GetNanite` now return an `ERealtimeMeshGeneratorDataAction`, and `GetNanite` writes its resources to an output parameter. Return `Set` where you used to fill the output, and `Unchanged` where you used to leave it empty. An empty collision or a null Nanite result no longer means "keep": return `Unchanged` for that.
* **Descriptor.** Pass your descriptor struct as the second template argument of `TRealtimeMeshProvider`, or override `GetDescriptorType()`, so a wrong descriptor is caught before generation. If you pick the descriptor in a dropdown filtered to `FRealtimeMeshGeneratorDescriptor`, as the example actor does, derive the descriptor from it.
