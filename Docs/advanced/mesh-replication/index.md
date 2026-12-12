---
title: Mesh Replication
description: Build a runtime mesh on the server and let every client receive it, with later edits, through the experimental mesh replication in RMC Pro and the UnrealNet plugin.
---

In a multiplayer game, the server usually decides what the world looks like. Mesh replication lets you build or edit a Realtime Mesh on the server and have every client receive it on its own. You don't write RPCs or serialization code, and clients don't need to run your generation code.

On a client, the component then holds a **replica**: a copy of the server's mesh that mesh replication builds from what the server sends. It renders, has bounds and collision, and changes when the server's mesh changes.

**Mesh replication is a Pro feature, and it is experimental.** Its behaviour, its settings and the format it sends over the network may change between releases. The server and every client must run the same build of the plugin on the same Unreal Engine version.

## What you need

* **RMC Pro.** Mesh replication is the Pro `RealtimeMeshNetSync` module. You only need to add it to your `Build.cs` if you call its C++ functions.
* **The UnrealNet plugin.** [UnrealNet](/unreal-net/) is a separate TriAxis plugin that sends large amounts of data over Unreal's own network connection. Mesh replication sends mesh data through it. Installed from Fab, UnrealNet is an engine plugin, so you have to turn it on in your project: open `Edit -> Plugins`, search for "UnrealNet", tick it, and restart the editor. It has to be on in the server build and in the client build: if only one side has it, Unreal drops the connection.
* **A replicated actor in a world with a game mode.** The component's owning actor has to replicate. Mesh replication runs its network streams through the world's game state, which a game mode creates.

Without UnrealNet, nothing breaks. Your project builds and runs, every component reports **Not Replicated**, **Wait For Mesh In Sync** continues at once, and the log has one line naming the first component that asked to replicate.

## Setup

1. **Turn on UnrealNet** in your project, as described above.
2. **Raise the engine's network rate caps.** See [Raise the rate caps](#raise-the-rate-caps) below. Skipping this is the most common reason replication feels slow.
3. **Make the owning actor replicate.** Tick **Replicates** in the actor's Blueprint defaults, or set `bReplicates = true` in its C++ constructor.
4. **Turn on Replicate Mesh Data** on each Realtime Mesh Component that should replicate. It is off by default. In the component's Details panel it is in the **Replication** section under **RealtimeMesh**. It is an advanced setting, so expand the section, or type "Replicate Mesh Data" in the Details panel's search box. In C++, call `SetReplicateMeshData(true)` on the component in the actor's constructor.
5. **Build the mesh only on the server.** See [Build the mesh where the actor has authority](#build-the-mesh-where-the-actor-has-authority) below.

Set Replicate Mesh Data in the actor's defaults or constructor, so the server's actor and every client's copy have it. The setting itself doesn't replicate, and a client only asks for meshes on components that have it. Turning it on only on the server, at runtime, is a common mistake: the client's copy never asks. You can still call `SetReplicateMeshData` at runtime to start or stop replication, as long as you call it on both sides.

Mesh replication works the same with a dedicated server and with a listen server. On a listen server, the host player sees the server's own meshes, not replicas.

### Raise the rate caps

By default, Unreal limits each network connection to about **100 KB/s** (100,000 bytes a second). Mesh data is large, so at that rate it takes a long time to arrive. In testing on a local connection, three meshes of 500,000 triangles each took 60 seconds to reach a client with the engine's defaults, and under 4 seconds with the caps raised. 200 meshes took 95 seconds, against under 3.

Four settings make the difference. Add them to your project's `Config/DefaultEngine.ini`:

```ini
[/Script/Engine.Player]
ConfiguredInternetSpeed=10000000
ConfiguredLanSpeed=10000000

[/Script/OnlineSubsystemUtils.IpNetDriver]
MaxClientRate=10000000
MaxInternetClientRate=10000000
```

The first two are the speed the client asks for. The last two are the most the server allows each client. A connection gets the lower of the two, so raise both. `10000000` is 10 MB/s (about 80 Mbit/s). These are the engine's own settings, so they also apply to the rest of your game's network traffic.

The second section is the engine's default network driver. If your project uses a different one, for example an online platform's driver, set `MaxClientRate` and `MaxInternetClientRate` in that driver's section instead.

UnrealNet's [installation page](/unreal-net/docs/installation/) has a longer block that also raises the server tick rate and the socket buffer sizes. You can use that one instead: it contains these four lines.

### Build the mesh where the actor has authority

The server has **authority** over a replicated actor: its copy is the real one. A client has a copy that the server keeps up to date.

Unreal runs an actor's construction on every copy, the clients' too. That means `OnConstruction`, `OnGenerateMesh` (which construction triggers) and the Blueprint construction script also run on each client. If they build the mesh there, every client builds its own mesh as well. That is wasted work, and any edits the client makes fight the data arriving from the server.

**Build and edit the mesh only where the actor has authority.** In C++, check `HasAuthority()`. In Blueprint, put a **Switch Has Authority** node in front of your mesh building and connect only its **Authority** pin. In the editor and in a standalone game your machine has authority, so the mesh still builds there as usual.

Here is the pattern, in the shape of the `ARealtimeMeshExample_Replicated` example:

```cpp
AMyReplicatedMeshActor::AMyReplicatedMeshActor()
{
    // Set both here, so the server's actor and every client's copy agree.
    bReplicates = true;
    GetRealtimeMeshComponent()->SetReplicateMeshData(true);
}

void AMyReplicatedMeshActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);

    // A client's copy gets the server's mesh through replication.
    if (!HasAuthority())
    {
        return;
    }

    URealtimeMeshSimple* RealtimeMesh = GetRealtimeMeshComponent()->InitializeRealtimeMesh<URealtimeMeshSimple>();
    // Set up material slots, LODs and collision, then build the buffer sets as usual.
}
```

Edits work the same way. Make them on the server (behind the same `HasAuthority()` check in `Tick`, for example), and each one reaches the clients as an update to the streams that changed.

## Try the example

`ARealtimeMeshExample_Replicated` (`Source/RealtimeMeshProExamples/Private/Replication/RealtimeMeshExample_Replicated.cpp`) builds a mesh with two LODs, two material slots and collision on the server, and edits it twice a second. Clients receive it instead of building it.

To try it, raise the rate caps, drop the actor into a level, and play in the editor with two or more players: in the Play options, set **Number of Players** to 2 and **Net Mode** to **Play As Listen Server** or **Play As Client**. Without UnrealNet, the server or standalone game still shows its own mesh, and clients show nothing.

## What gets replicated

* **The managed mesh types:** Simple, Procedural and Dynamic meshes (`URealtimeMeshSimple`, `URealtimeMeshProcedural` and `URealtimeMeshDynamic`). Constructed meshes don't replicate.
* **Everything about the mesh:** its LODs, buffer sets and sections, its streams, its material slots, and its collision settings and simple collision shapes. Clients create the same mesh class and apply the data through the normal pipeline, so rendering, bounds and collision behave as if the client had built the mesh itself. Clients cook their own collision from the replicated geometry.
* **Edits, and only what changed.** A mesh is sent in pieces: its layout, its materials, its collision settings, and each stream of each buffer set. A color-only edit sends just the colors. A material parameter change sends just the materials.
* **Materials.** A material replicates as its asset path. A material the client hasn't loaded yet loads in the background and appears when it is ready. Runtime material instances replicate too: the client rebuilds them from their nearest material asset plus the scalar, vector and texture parameters you changed. The server checks for parameter changes every 0.25 seconds by default. Textures you create at runtime can't replicate and are skipped.
* **Distance fields and Lumen cards**, if the server's mesh has them. They travel on their own low priority stream, so they don't hold up the geometry. Clearing them on the server clears them on clients.

A client only receives meshes for actors the server replicates to it. When an actor stops being relevant to a client, the client keeps its replica for a while (see **Replica Cache Size** below). If the actor becomes relevant again, the client only receives what changed in between. A client that joins mid-session, or whose copy of an actor appears later, receives the mesh as it is now.

## How fast it is

* **Raise the rate caps first.** At the engine's default of about 100 KB/s, large meshes take a long time. See [Raise the rate caps](#raise-the-rate-caps).
* **The coarsest LOD shows first.** The coarsest LOD of every mesh has its own high priority stream, and meshes near a player usually come before meshes far away. Each LOD shows once all of it has arrived, and normal LOD selection takes over from there. A replica shows its coarsest LOD first, or together with the finer ones: a finer LOD that arrives early waits for it. The finer LODs only skip that wait when the coarsest LOD can't show anything, because it is hidden, has no buffer sets, or was refused. Use **Get Available Mesh LODs** if you need to know which LODs a replica shows.
* **Edits are coalesced.** Clients receive the latest state of the mesh, not every step on the way. A mesh you edit every frame keeps reaching every client, and doesn't crowd out the other meshes.
* **A slow client sees edits late.** In testing, a client on a 100 KB/s link that lost some of its packets saw the edits of a mesh changed every frame about 4 to 5 seconds after the server made them. How late depends on the client's connection and on the **Max Send Buffer Bytes** setting. A slow client doesn't hold the other clients back. The same goes for a client that is slow to decode what it receives: the server waits for it to catch up instead of sending data it would have to throw away, and the other clients don't wait with it.
* **One set of streams per client.** Every replicated mesh in the world shares four streams per client, however many meshes there are. Data is compressed and encoded once, then shared by every client that needs it.

## Knowing when a mesh has arrived

On a client you can ask how far a replica has got. In Blueprint, these nodes take the component (search for their names in the Blueprint context menu):

* **Is Mesh Replica**: true when the component's mesh is a replica of the server's.
* **Get Mesh Sync State**: one of these states.
  * **Not Replicated**: the component is not a replica. This is what you get on the server, in a standalone game, without UnrealNet, and for a component without Replicate Mesh Data.
  * **Waiting For Server**: nothing has arrived yet, or the client lost its connection to the server's mesh replication and is connecting again.
  * **Receiving**: the mesh is arriving. Some LODs are not complete yet.
  * **In Sync**: every LOD has arrived. Later edits on the server keep arriving while it stays In Sync.
  * **Refused**: the client refused something the server sent.
* **Get Mesh Sync Refusal Reason**: why the replica is Refused.
  * **Version Mismatch**: the server runs a different version of the plugin. The client gets no mesh data and doesn't try again.
  * **Mesh Class Unavailable**: the server's mesh class isn't loaded on the client.
  * **Data Refused**: some of the mesh's data broke the client's limits or failed its checks. The log says which.
* **Get Available Mesh LODs**: the LODs the replica shows. A LOD stays listed once it shows.
* **Wait For Mesh In Sync**: continues once the mesh is In Sync. It also continues when the mesh is refused, when the component can't become a replica (for example on the server), or after the timeout you give it, if that is above 0. Its **Final State** output tells you which happened: In Sync means the mesh arrived.

To react to every change, bind to **On Sync State Changed** on the **Realtime Mesh Net Sync Subsystem**, a world subsystem (search for "Net Sync Subsystem" in the Blueprint context menu to get it). It tells you the component and its new state.

In C++, the same functions are on `URealtimeMeshNetSyncSubsystem`: `IsReplica`, `GetSyncState`, `GetSyncRefusalReason`, `GetAvailableLODs`, `OnSyncStateChanged` (or `OnSyncStateChangedNative()` for lambdas), and `WaitForInSync`, which returns a `TFuture`. Get the subsystem with `URealtimeMeshNetSyncSubsystem::GetInstance(World)`; it is null when **Enable Mesh Replication** is off. The Blueprint nodes are in `URealtimeMeshReplicationLibrary`.

A common mistake is waiting for In Sync on the server. The server has the real mesh, so its components are Not Replicated and the wait ends at once.

## Project settings

The settings are in **Project Settings -> Plugins -> Realtime Mesh Net Sync (Experimental)**. The defaults suit most projects.

| Setting | Default | What it does |
|---|---|---|
| **Enable Mesh Replication** | On | The master switch. Even when it's on, nothing replicates until a component turns on Replicate Mesh Data. Each world reads it when it starts. |
| **Compress Payloads** | On | Compresses mesh data before sending it. Mesh data compresses well. |
| **Replicate Collision** | On | Sends each mesh's collision settings and simple collision shapes. Clients cook complex collision from the replicated geometry either way. |
| **Chunk Byte Size** | 262144 (256 KiB) | The size of the pieces large data is cut into for sending. |
| **Control Priority**, **Coarsest LODPriority**, **Detail LODPriority**, **Lighting Data Priority** | 48, 32, 8, 2 | How much of the connection each of the four streams gets: the control stream (layouts, materials, collision), the coarsest LOD of every mesh, the finer LODs, and distance fields with Lumen cards. |
| **Max Send Buffer Bytes** | 262144 (256 KiB) | How much data the server queues for each stream of each client. See below. |
| **Max Encode Bytes in Flight** | 256 MiB | Server: how much mesh data may be encoding on background threads at once. |
| **Replica Cache Size** | 16 | Client: how many replicas of meshes that stopped being relevant are kept, so a mesh that comes back only receives what changed. 0 keeps none. |
| **Level Mesh Subscribe Distance** | 0 | Client: above 0, only meshes on level-placed actors within this distance of the client's view replicate. 0 replicates them all. See [Things worth knowing](#things-worth-knowing). |
| **Material Parameter Recheck Seconds** | 0.25 | How often the server checks a mesh's materials and collision settings for changes that don't come from a mesh edit, such as a material instance parameter. 0 turns the check off. |

**Max Send Buffer Bytes** is a trade-off. A smaller buffer keeps edits fresh on slow connections, because a new edit waits behind less old data. A larger one lets large meshes reach distant clients on fast connections sooner, because a stream carries at most about one buffer per round trip. Raise it if large meshes reach far away, fast clients too slowly. 0 uses UnrealNet's automatic sizing, which can queue several seconds of older data for a slow client.

The **Limits** section sets what a client accepts from a server. Each client tells the server its limits when it connects, and the server doesn't send that client anything over them. It logs a warning instead, once per mesh, so raise the limits if your meshes are very large.

When the server can't send a buffer set within a client's limits, that mesh reports **Refused** with **Data Refused** on that client. Both sides log a warning, and the client's warning names the buffer set. The replica shows without that buffer set, or keeps the version it already had. To fix it, raise the client's limits, or split the buffer set into smaller ones.

| Setting | Default | What it limits |
|---|---|---|
| **Max Payload Bytes** | 64 MiB | The largest single piece of data a client accepts, such as one stream of one buffer set, or a distance field. |
| **Max Uncompressed Payload Bytes** | 256 MiB | The same, after decompression. |
| **Max Reassembly Bytes** | 256 MiB | How much of one buffer set update a client holds before applying it. |
| **Max Decode Queue Bytes** | 512 MiB | How much received data may wait to be decoded at once. The server sends a client more only as that client makes room, so a client that decodes slowly gets its data later instead of losing it. It is never less than Max Reassembly Bytes. |
| **Max Groups Per Mesh** | 4096 | How many buffer sets one mesh may have. |
| **Max New Names Per Connection** | 65536 | How many new names one server may add on a client. See [Things worth knowing](#things-worth-knowing). |

## Things worth knowing

* **Don't edit the replica on a client.** The server's state always wins, so a client's edits are overwritten by the next update.
* **The mesh class must be loaded on the client.** The built-in mesh classes always are. A Blueprint mesh class has to be referenced by something the client loads, or the replica is Refused with Mesh Class Unavailable.
* **Components added at runtime need the same name on both sides.** Each replicated mesh is identified by its actor and its component. Components made in the editor or in the actor's constructor always match up. A component you add at runtime has to be added with the same name on the server and on clients. Unreal won't create it on clients for you, even if it is set to replicate.
* **Level-placed actors are always relevant.** Every client loads the actors placed in a level along with the level, and Unreal never stops replicating them, however far away they are. So every client downloads every replicated mesh on a level-placed actor, including actors that start dormant or are never relevant. Which levels a client has loaded is something the client reports itself, so treat these meshes as visible to every connected client. If you have many of them, set **Level Mesh Subscribe Distance**: clients then only download level-placed meshes within that distance of their view, keep what they had when they move away, and catch up when they come back. Actors you spawn at runtime follow the normal relevancy rules and don't need this.
* **The Iris replication system is not supported.** With Iris on, the log says so once per world and meshes don't replicate.
* **Runtime Nanite data doesn't replicate.** Clients draw the mesh's regular LODs.
* **Dynamic meshes replicate their render geometry only.** A `URealtimeMeshDynamic` replica renders correctly, but the client's source `UDynamicMesh` is not rebuilt.
* **Names are budgeted.** Buffer set, section, stream and material parameter names a client doesn't know yet are added to its name table, which Unreal never shrinks. A client accepts up to **Max New Names Per Connection** of them for as long as it stays in the world. Past that it refuses data that needs more names and logs a warning every 10 seconds. If your meshes invent new names all the time, for example a fresh buffer set name for every edit, reuse names instead.
* **Reconnecting starts over.** A client that leaves and reconnects is in a new world, so it receives every mesh again. Only a mesh that goes away and comes back while the client stays connected comes back cheaply. Travel to another map also starts over in the new world.
* **Version mismatches are refused.** A client whose plugin version doesn't match the server's gets no mesh data. Both sides log one line, the client's components report Refused with Version Mismatch, and the client doesn't try again.
* **It stays out of the way until you use it.** A server only starts listening for mesh replication once a component in its world turns on Replicate Mesh Data, so a project that uses UnrealNet for its own streams sees no change. UnrealNet's `OnUnclaimedActorStreamOpened` hook stays free for your own streams.
* **Both sides check what they receive.** Malformed data is dropped, with a warning the first time each kind of problem appears. A client that floods the server with requests is cut off from mesh replication for 30 seconds, then let back. Normal clients pace themselves well below that limit, however many meshes they have.
