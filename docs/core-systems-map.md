# Sencha Core Systems Map

Snapshot: 2026-06-12.

This is a reader's map of the engine as it exists in this tree. It is meant to
sit beside static analysis: use it to understand which systems own what, which
dependencies are intended, and which constraints should make you suspicious
when new code appears.

The shortest version:

- `app/Engine` is the integration root. It owns services, the frame loop, the
  schedule, zone runtime, timing, and the two worker lanes.
- `World` is the ECS storage unit, and the runtime has exactly one. `RuntimeWorld`
  owns it; a streamed zone is a `StoragePartitionId` tagging that zone's chunks.
  `Registry` (a `World` plus registry-local resources) survives as the editor's
  document container, not as a runtime shape.
- A frame is built by a fixed phase pipeline in `FrameDriver`. Game systems
  are ordinary C++ objects registered into `EngineSchedule` by the methods
  they implement.
- Zone streaming uses publish-by-handoff: build a detached `ZoneLoadPackage` — plain
  data — on an async task thread, then import and finalize it on the main thread
  during `DrainAsyncTasks`.
- Assets use the same split: stage bytes/decoded CPU data off-thread, commit
  into caches and GPU resources on the owner thread.
- Render extraction copies simulation state into transient render-domain data:
  camera data, `RenderQueue`, and packet flags. Vulkan features draw from that
  staged data, not from live ECS state.
- Audio source components are driven only for registries in the audio view, so
  dormant preloaded zones are silent by construction.

## Orientation

High-value files to read first:

| Topic | Start here |
| ----- | ---------- |
| Process and engine lifetime | `engine/include/app/Application.h`, `engine/src/app/Engine.cpp` |
| Frame order | `engine/include/runtime/FrameDriver.h`, `engine/src/app/EngineFramePhases.cpp` |
| System registration | `engine/include/app/EngineSchedule.h`, `engine/include/app/GameContexts.h` |
| ECS storage | `engine/include/ecs/World.h`, `engine/include/ecs/Query.h`, `docs/ecs/overview.md` |
| Zones | `engine/include/zone/ZoneRuntime.h`, `engine/include/zone/AsyncZoneLoader.h` |
| Transforms | `engine/src/world/transform/TransformPropagation.cpp` |
| Scene files | `engine/src/world/serialization/SceneSerializer.cpp`, `engine/src/world/serialization/SceneFieldCodec.cpp` |
| Asset front door | `engine/include/assets/runtime/AssetSystem.h`, `engine/include/core/assets/AssetStager.h` |
| Asset streaming | `engine/include/assets/runtime/AssetPreloader.h`, `engine/src/assets/runtime/AssetPreloader.cpp` |
| Render extraction | `engine/src/app/DefaultRenderPipeline.cpp`, `engine/src/render/RenderExtractionSystem.cpp` |
| Vulkan backend | `engine/src/graphics/vulkan/GraphicsServices.cpp`, `engine/src/graphics/vulkan/Renderer.cpp` |
| Audio runtime | `engine/include/audio/AudioSourceComponent.h`, `engine/src/audio/AudioSystem.cpp` |
| Logging | `engine/include/core/logging/LoggingProvider.h`, `docs/architecture/logging.md` |
| Concurrency contracts | `engine/include/jobs/JobSystem.h`, `engine/include/jobs/AsyncTaskQueue.h`, `docs/ecs/parallelization.md` |

## Top-Level Ownership

The runtime ownership shape looks like this:

```text
Application
  Engine
    EngineConfig value
    LoggingProvider              (Foundation: owned first, destroyed last)
    DebugService                 (always-present singleton services)
    AudioService                 (mixing; opens no playback device when headless)
    CaptionRuntime
    PlatformServices             (SDL video + window; null when headless)
    GraphicsServices             (the Vulkan chain + Renderer; null when headless)
    EngineSchedule
      DefaultRenderPipeline
      AudioSystem
      CaptionSystem
      game systems
    RuntimeWorld
      World                      (one; zones are storage partitions in it)
      per-zone RuntimeZoneRecord (partition, state, participation, resources)
    RuntimeFrameLoop
    FrameDriver
    AsyncTaskQueue
    JobSystem
    TimingHistory

Game-owned in CubeDemo
  RuntimeAssets
    AssetRegistry
    TextureCache
    MaterialCache
    StaticMeshCache
    AudioClipCache
    AssetSystem
  AssetPreloader
  AsyncZoneLoader
  scene-specific handles and system state
```

`Engine` intentionally does not own every gameplay-facing object. In CubeDemo,
the game owns `RuntimeAssets`, `AssetPreloader`, and `AsyncZoneLoader` because
those are content/runtime policy objects. The engine owns the lower-level
services and frame machinery.

Service lifetime is explicit, and ownership is named rather than type-erased.
The engine's services are `Engine` members (singletons) and dependency-ordered
groups (`PlatformServices`, `GraphicsServices`); there is no service container.
Teardown is reverse member-declaration order: inside `GraphicsServices` the
Vulkan services are declared in dependency order with `Renderer` last, so it is
destroyed first; `GraphicsServices` is declared after `PlatformServices`, so
Vulkan tears down before the SDL window it draws on. `Engine` declares the
worker/task queues last, so they are destroyed (threads joined, pending commits
dropped) before the zones and services they reference. Access is by name --
`Engine::Graphics()`, `Engine::Platform()`, `Engine::Audio()` -- resolved at
compile time, not by runtime type lookup.

## Frame Contract

`FrameDriver` owns the outer loop. The default engine phases are registered by
`Engine::RegisterFramePhases` (defined in `EngineFramePhases.cpp`).

| Phase | What happens |
| ----- | ------------ |
| `AwaitFrameSlot` | Before input is sampled: wait for the GPU to finish the frame slot this frame will use. The display's wait is acquire, in `Render` (`docs/renderer/frame.md`, Pacing). |
| `PumpPlatform` | Begin input frame, poll SDL, let `Game::OnPlatformEvent` consume events, update `InputFrame`, apply pointer capture and discard the motion a capture change teleported, route graceful exit requests. |
| `ResolveLifecycle` | Apply window resize/minimize/restore to `RuntimeFrameLoop`. |
| `RebuildGraphics` | Recreate swapchain/frame/render resources when needed. |
| `DrainAsyncTasks` | Run ready async commits on the owner thread, within `AsyncCommitBudgetMs`. Zone attaches and asset publishes happen here. |
| `ScheduleTicks` | Build `FrameZoneView` from zone participation, apply any pending temporal discontinuity, and convert elapsed wall time into this frame's fixed-tick budget. Then `PreSimulate`, where the input mapper resolves and the application shell may cancel the budget that was just computed -- the one window in which a frame still has ticks to cancel. |
| `Simulate` | Run fixed-phase systems, physics systems, transform propagation, then post-fixed systems. |
| `Update` | Run presentation-rate systems, track the shell surface against the window, update the application shell and the authored UI, re-drive pointer capture, then audio systems. |
| `ExtractRender` | Propagate visible transforms, extract camera and render queue data. |
| `Render` | Record and submit the frame through `Renderer`. |
| `EndFrame` | Run cleanup/end systems, record lifecycle timing, end runtime frame, pace. |

Simulation runs on a fixed timestep decoupled from presentation.
`RuntimeFrameLoop` accumulates each frame's elapsed wall time (zero while
`SetSimulationSuspended` is set, otherwise scaled by `SetSimulationTimescale` --
two facts with one owner each, so a pause cannot overwrite
a rate somebody else chose) through `FixedStepScheduler` and emits however many
whole ticks that time now covers: zero on a short frame, several on a long one.
Simulated time therefore tracks wall time at any frame rate, and every tick is
still exactly `FixedSimTime::DeltaSeconds` long, so per-tick behavior stays
deterministic. The sub-tick remainder carries to the next frame and is
published as `PresentationTime::Alpha`.

Two bounds keep a stall from cascading. `MaxFrameWallDeltaSeconds` caps the
elapsed time one frame may contribute, and `MaxFixedTicksPerFrame` caps the
ticks it may run; whole ticks past the cap are dropped rather than deferred, so
simulated time falls behind wall time instead of the next frame inheriting an
even larger debt. Dropped ticks appear as `RuntimeFrameSnapshot::TicksDropped`
and in the timing history. Lifecycle-only frames accumulate nothing, and a
temporal discontinuity clears the residual so the new state does not replay
time that belonged to the old one.

Fixed systems consume `FixedSimTime`; `FrameUpdateContext::WallDeltaSeconds` is
for presentation-rate behavior only, such as camera look smoothing or UI. A
frame runs its fixed ticks before presentation-rate systems, so a
presentation-rate system must not write simulation state: with a variable tick
count its writes land outside the simulation's own cadence.

Within the simulation an actor can run on its own clock. `ActorTime` advances
by the actor's scale every tick (`time/ActorTime.h`), and the scale is the
product of the `ActorTimeLeases` in force on that tick. A lease taken during tick
T counts from T + 1; one released during T counts through T. Ended leases are kept
for `kActorTimeHistoryTicks`, in room of their own so history never refuses a new
lease, which lets a replayed tick recompute the scale it had. The factors are
multiplied in ascending order with Q16 rounding at each step, so machines that hold
the same leases reach the same scale whoever holds them, and the result is clamped
to `time.actor_scale_min` and `time.actor_scale_max` (at most 4). A lease of
scale zero is a hold, not a slowdown: while one is in force the scale is zero
whatever the limits, so the actor's movement, effects and phases stand still.
Only the engine takes one (a level change holds the bodies it keeps,
`docs/gameplay/game-module.md`, "Changing level"); `time.scale` refuses a scale
below 0.01. A lease whose holder's entity is gone ends the tick after. Dilation never changes the tick
cadence: it changes how far an actor's own timers move per tick. Effects count in
their target's time unless authored `time_domain: simulation`, and ability phases in
their actor's unless authored `simulation`. Abilities scale time through the
`time.scale` lease; an effect does through `time_scale`.

Because a frame renders between ticks, an entity that carries
`WorldTransformHistory` (a character, a projectile, every body the physics moves) keeps its last two simulated poses and renders the
blend at `PresentationTime::Alpha`. Mesh and shadow-caster extraction and the
follow camera all read that blended pose, so they agree about where a thing is;
entities without the component render their live `WorldTransform` unchanged.
The history snaps rather than blends where there is no meaningful earlier pose:
a spawn, a streamed-in entity, a teleport with no mapping
(`RequestTransformHistorySnap`, which `CharacterMoverPool::SetPosition` calls),
or a frame-wide temporal discontinuity. What is parented under an entity that snaps
snaps with it. Poses are propagated and captured in every zone that runs logic or
physics (`FrameZoneView::Simulated`), and a zone that stops running either rests its
histories on the last one (`SettleWorldTransformHistory`). A relocation through a rigid mapping
(`RelocateEntity`) is carried instead: the blend stays continuous in the new
space and the entity is drawn on the side it came from until the alpha at which
it crossed (`docs/gameplay/relocation.md`, "Presenting"). A body a tilted link
stood up is drawn as the link carried it and turns upright from there ("Righting a
body" in the same document); what aims, places a camera or measures from the
body reads the pose without that lean, `PlacedPoseOf` (`world/transform/PresentationPose.h`).

**Pose discontinuities.** One signal says an entity moved discontinuously:
its `RelocationSerial` (`world/relocation/RelocationSerial.h`,
`docs/gameplay/relocation.md`, "RelocationSerial"). Every relocation through a
mapping advances it (`RelocateEntity`), and so does every snap requested of a
history without one (`RequestTransformHistorySnap`, so `PlaceSpawnedRoot`,
`CharacterMoverPool::SetPosition`, a level change's placement and anything
later get it), once per capture and only on the simulation authority. A frame-wide
temporal discontinuity (`snapAll`) moves no entity and advances nothing; nor
does the first snap of a new history, which has nothing drawn before it. A
presentation consumer that keeps its own record of an entity's drawn pose
across frames (a particle trail, an emitter's velocity) remembers the serial
of the pose it last drew and treats the pose as discontinuous whenever it
differs. `PresentationSampleOf` returns the drawn pose with that serial: the
serial of the entity whose pose decides it (the entity's own history or the
nearest one up its parent chain, an attachment's coming from its body; else
the root of the chain), one behind while that history is still drawn from
before its latest jump. That is a snap that advanced the serial and waits for the
capture that takes the new pose (on a mirror or after a reconcile, a snap whose caller
set the serial itself: `RequestTransformHistorySnapForSerial`), or a crossing drawn at
an alpha before its tick fraction. So the serial changes exactly in the frame the
drawn pose jumps; several ticks in one frame, several requests before one capture,
a frame with no tick and a consumer that skipped frames all read correctly. The serial replicates, so a
teleport on the authority reaches every mirror, and a mirror's interpolation
holds the pose taken under the old serial until the presented tick reaches the
new one, then changes pose and serial together (`docs/plans/networking.md`,
section 7.5).

Input edges follow from the same rule. A frame's ordered transitions are
attributed to actions once, before its ticks, and the first tick of the frame
takes them all; later ticks of a catch-up burst see held state only, and a frame
that runs no tick keeps them for the next one rather than dropping the press
(`docs/gameplay/input.md`, "Frame and tick semantics").
Per-frame accumulated values such as `InputFrame::MouseDeltaX` are
presentation-rate inputs: consuming one per fixed tick would apply it several
times on a catch-up frame and not at all on a short one. Gameplay does not face
that choice, because the mapper resolves motion separately per clock: the
presentation snapshot carries the frame's displacement, and the first tick of a
frame carries everything accumulated since the previous tick, with later ticks
of a catch-up burst carrying none.

Lifecycle-only frames are real frames. They still pump platform, drain async
tasks, and run end-frame bookkeeping, but skip extraction/render when the
surface is not renderable.

## Scheduling Model

`EngineSchedule` owns scheduled systems. A system is any type with one or more
phase methods:

- `FixedLogic(FixedLogicContext&)`
- `Physics(PhysicsContext&)`
- `PostFixed(PostFixedContext&)`
- `FrameUpdate(FrameUpdateContext&)`
- `PresentationUpdate(PresentationUpdateContext&)`: after every FrameUpdate
  system and before UI layout, with the frame's published view
  (`docs/gameplay/camera.md`, "The presented frame")
- `ExtractRender(RenderExtractContext&)`
- `Audio(AudioContext&)`
- `EndFrame(EndFrameContext&)`

Registration must happen before `EngineSchedule::Init()`. Per-phase ordering is
topologically sorted from each system's own `static void Order(SystemOrder&)` and
from any `schedule.After<T, TDep>()`; dependencies only apply inside phases where
both systems participate.

The built-in systems registered by `Engine::Initialize()` are:

- `DefaultRenderPipeline`
- `AudioSystem`

Game systems are registered from `Game::OnRegisterSystems`.

## ECS, Registries, And Zones

`World` is the archetype ECS:

- Entities are generational `EntityId`s.
- Components get `ComponentId`s at registration time.
- Component signatures select archetypes.
- Archetype chunks store SoA columns in 16 KB blocks.
- Queries cache matching archetypes and iterate chunks.
- Change detection is chunk-conservative, based on per-column last-written
  frame counters.

`RuntimeWorld` owns:

- one `World`, holding every entity in the runtime — one entity namespace, so an
  entity in one zone can reference an entity in another with a plain `EntityId`
- a `RuntimeZoneRecord` per loaded zone: its `ZoneId`, its `StoragePartitionId`,
  its state, its `ZoneParticipation`, and its zone-scoped resources
- the persistent partition, which is what non-zone entities live in

`BuildFrameView()` produces a `FrameZoneView` of five `StoragePartitionSet`
domains — `Visible`, `Physics`, `Logic`, `Audio`, `Resident` — each holding the
partitions that participate in it, plus the persistent partition in all of them.
Systems iterate with `Query::ForEachChunkIn(domain, fn)`, which tests membership
once per 16 KB chunk.

A zone with no participation is dormant. Its rows stay resident and queryable by
tools or game code, but its partition is absent from every frame domain, so the
per-chunk test skips it and it cannot affect simulation, render, physics, or audio.
Cost tracks the active set, not the resident set.

`Registry` still wraps a `World` as `registry.Components`, whose resource store holds its
resources, and the editor's documents use it. It is no longer a runtime isolation unit.

## ECS Constraints

Treat these as hard rules:

- Register all component types before the first entity is created in a `World`.
- Do not call direct structural APIs (`CreateEntity`, `DestroyEntity`,
  `AddComponent`, `RemoveComponent`) while a query or lifecycle hook is active.
  Use `CommandBuffer` inside systems and flush at explicit boundaries.
- Lifecycle hooks may retain/release external handles or stop voices, but must
  not perform structural ECS mutation.
- Do not store owning runtime resources directly in components. Current chunk
  storage relocates component bytes; prefer small trivially copyable component
  data, handles, IDs, and registry/world resources.
- Non-const `TryGet<T>` and `ForEachComponent<T>` count as writes and bump
  change detection. Use const access for pure reads.
- Do not cache chunk row pointers across structural changes unless the cache is
  invalidated by `World::StructuralVersion()`.

The transform system is the main example of the last rule. It keeps a
`PropagationOrderCache` world resource with parent-before-child entries and
cached row pointers. It rebuilds when structural version changes or
`Changed<Parent>` reports a hierarchy edit. It also answers which entries hang
below an unparented root (`AppendDescendantsOfRoot`), the way straddling meshes
find a mover's attachments; that lookup is built by the first such question after
a rebuild, so a world that never asks does not pay for it. It is 32-bit tables
sized by the order and by the highest entity index among roots with children.

## Scene Serialization

Scene serialization is schema-driven:

- `TypeSchema<T>` describes the authored fields of a component. For a
  component it is projected from `ComponentDefinition<T>`, which
  `sencha-component-codegen` generates from the `SENCHA_*` annotations on the
  struct (`ecs/ComponentAnnotations.h`) into a `<Header>.sencha.h` companion
  the component header includes. Value types such as the math types keep
  handwritten schemas, and a handwritten specialization always wins over the
  projection.
- `Field` descriptors name members and can carry defaults/optional flags.
- `ComponentSerializer<T>` saves/loads a component by visiting its schema.
- `SceneFieldCodec<T>` handles special field types, especially runtime handles
  that serialize as asset paths.
- Integers up to 32 bits wide go through the archive's signed or unsigned
  32-bit field, so a member nested in a struct gets the same form as a
  component's own. JSON holds the number itself; binary holds four bytes. A read
  refuses a number that is not whole or does not fit the member's type rather
  than truncating it. An integer wider than 32 bits has no archive form and
  fails to compile; identities have their own codecs.
- A named-id field (`GameplayTagId`, `ItemId`, `AbilityId`,
  `EquipmentLayoutId`, `LocomotionModeId`) is described in "Named-id fields" below; its scene form
  is its name.
- `ComponentStorageTraits<T>` defines how a serialized component enters
  registry storage. The primary template handles any component whose schema
  names a `SceneChunkId`; only `LocalTransform` is specialized (it co-registers
  `WorldTransform` and `Parent`), in its own header beside the component.

Each feature names the components it owns in one `Register*Components(
ComponentRegistrar&)` function, and `RegisterEngineComponents()` walks those in
a fixed order. `ComponentRegistrar::Add<T>` reads `SceneChunkId` and
`Replicated` off the schema and fans one call out to storage, the serializer
registry, and the replication table, whichever the host supplied, so the three
cannot drift apart. `RegisterEngineSceneSerializers()` walks the same
registrars with serializers alone, for hosts that read scenes without a World.
Each component's JSON key and chunk FourCC live on its own schema (`Name`,
`SceneChunkId`).

JSON scene format:

- root object with `version`, `entities`, and `hierarchy`
- entities are saved in alive-entity order
- each entity has a `components` object keyed by serializer JSON key
- hierarchy entries use entity array indices, not serialized runtime IDs

### Named-id fields

A 32-bit id that names an entry of a vocabulary a World holds says so once,
beside the id type: `NamedIdField<Id>` (`core/metadata/NamedIdField.h`) gives
it a `Kind` and a `NamedIdVocabulary`
(`world/serialization/NamedIdVocabulary.h`), a table of functions over the
World: the name of an id, a non-creating `Find`, the `Resolve` a read uses, the
names it holds, for a vocabulary whose ids differ between machines the
name's wire key, and, for one whose names an author may make up, `Keep`. Every reader takes the fact from there:

- **Scene and save.** `SceneFieldCodec<Id>` writes the name and reads it back
  through the World the serializer was handed (`ComponentSerializer<T>` passes
  it to a codec whose `Save` and `Load` take one). A tag and a registered name
  (a locomotion mode, which reads an unregistered or absent name as the free
  mode, with a warning for the former) are a string; a definition is an asset reference (`{id, path}`, or the path).
  An unset id writes nothing, or a blank name where the field is required, and an absent optional or defaulted field reads
  as what the vocabulary resolves for no name. A name the vocabulary does not
  hold refuses the field with `'<key>' names <label> '<name>', which this
  content does not declare`; a definition is reserved by name instead, so a
  scene may name an item before its asset is declared. In the binary archive
  every named id is its name as a string, empty for none. The field's
  composition kind is `GameplayTag` or `DataAssetRef`, and its saved form
  follows its row (`WrittenFromValue`), since a vocabulary never renames an id.
  A hand-written serializer calls the same codec for its named members.
- **Wire.** The flattened description marks a named leaf with its vocabulary
  (`RuntimeField::Names`, and `Optional` for a field that may be absent); the
  leaf stays a `UInt32` and is no longer read-only. `ReplicationLayout::Add<T>`
  gives a component with such a leaf, whose vocabulary has wire functions, a
  translated image of its own size and offsets: each named leaf is sent as its
  name's wire key and read back as the receiver's id, so two machines that
  registered names in different orders agree. A leaf whose vocabulary has no
  wire functions travels as its bytes. A component that declares lifecycle
  hooks still travels only through a `ReplicationCodec`, named members or not:
  the translated image covers named leaves alone, and its hooks would be handed
  whatever else it holds as another machine wrote it (`Counter` and `Held` have
  codecs).
- **Inspector.** Kyusu's generic inspector draws a named leaf as a choice among
  the vocabulary's names, with "None" first for an optional field, and commits
  the chosen name's id through the ordinary component edit, undoable like any
  other. A vocabulary with `Keep` (tags) also takes a name it does not hold, under
  "Find or Name"; any other refuses one.
- **What a save does with a name content no longer declares** is in
  `docs/gameplay/saves.md` ("The entity patch"): a patched component that does not decode
  follows content.

A named id may be a value type with a schema of its own (`LocomotionModeId`
describes one `value`); its leaf keeps that name and is marked as the named
field. A mode has no wire functions: it travels as its id between two
processes of one build.

A component's own members only: a named id nested inside a struct member, or a
list of them, has no codec (`docs/deferred.md`).

Binary scene format exists and uses chunk IDs, but asset-backed handle codecs
currently reject binary serialization. In practice, scene assets with meshes,
materials, or audio clips use JSON until binary handle encoding is implemented.

`SceneSerializationContext` is the dependency channel for serialization:

- `LoggingProvider` is required.
- `AssetSystem` is required when serializing/deserializing asset-backed handles.

Runtime fields should be omitted from `TypeSchema`. For example,
`AudioSourceComponent::Voice` and `Started` are runtime-only and reset on load.

## Asset Pipeline

Asset identity is currently virtual path based:

```text
asset://meshes/dev/cube.smesh
asset://materials/dev/red.smat
asset://audio/ambient.wav
```

`AssetRegistry` maps virtual paths to `AssetRecord`s. The directory scanner
registers runtime formats only:

- `.smesh` -> static mesh
- `.smat` -> material
- `.stex` -> texture
- `.smap` -> scene
- `.sclip` -> audio

Source formats such as PNG, glTF, Blender, WAV, and OGG are handled by the
cook library, `sencha_cook`, which no shipped game links. The scanner
skips `.cooked/`.

`AssetSystem` is the front door for runtime code:

- resolves a path through `AssetRegistry`
- deduplicates against caches
- runs `LoadStaged` and `CommitTyped` synchronously for direct loads
- exposes loaders for async drivers
- provides `TryAcquire*` and `Release*` helpers for cached-only paths

The staged-load contract is the core asset rule:

```text
LoadStaged(record, catalog)
  file IO + decode into plain CPU data
  no caches, no services, no Vulkan
  may run on an async task thread

Commit(staging)
  owner thread only
  inserts into cache
  performs GPU upload if needed
  returns/retains runtime handles
```

Caches are path-keyed, ref-counted, and generational. They are owner-thread
objects, not thread-safe containers. Component lifecycle hooks retain and
release cache handles so entity lifetime owns asset references.

Materials are the important dependency case. A `.smat` stage parses a material
description. Its commit resolves texture references through `AssetSystem`, so
manifest preloading loads textures first and submits materials second.

`AssetPreloader` drives manifest batches through the async lane:

- wave 1: leaf assets such as textures, meshes, and audio clips
- wave 2: materials, after wave 1 commits
- in-flight table coalesces duplicate path requests
- held handles keep committed assets alive until the real consumer takes its
  own references
- failures count toward completion; final scene load has a synchronous fallback

`AssetManifest` is derived data, not authored data. `CollectAssetPaths` walks a
JSON tree and collects unique `asset://` strings without knowing component
schemas.

## Zone Loading

`AsyncZoneLoader` is the first complete async consumer.

Flow:

1. Main thread reserves the zone's identity.
2. Async work builds a detached `ZoneLoadPackage` — plain data, no ECS storage —
   and calls the build callback.
3. Commit runs at `DrainAsyncTasks`.
4. If an `AssetPreload` is attached and not complete, the import is deferred until
   the preload's final commit.
5. The package is imported into the World's partition for that zone, hidden, then
   published.
6. Finalize runs on the owner thread.
7. The zone takes the preload's handles, and holds them until it unloads.
8. `ZoneLoad` discontinuity is marked only if initial participation is nonzero.

Build callback rules:

- may mutate only the detached package it was given
- must not touch service host, asset caches, Vulkan, audio service, or live
  zones
- may store plain cache/service pointers as registry resources if they are not
  dereferenced off-thread

Finalize callback rules:

- runs on the owner thread
- may deserialize scene JSON, resolve assets, touch services, and do game
  wiring
- runs after attach but before the frame can observe the zone

Dormant preloading is the intended room-streaming path: attach with no
participation, then later flip participation live in game code.

## Render And Graphics

This section is the map. `docs/renderer/` is the reference: topology and
dependency graphs, the Vulkan setup, lighting and shadows, constraints, and
recipes for extending the renderer.

The render path has three layers:

1. Scene/render-domain data in `render/`: camera components, mesh components,
   material data, render queue, extraction.
2. Vulkan backend services in `graphics/vulkan/`: instance, surface, device,
   queues, allocator, buffers, images, descriptors, pipeline/shader caches,
   swapchain, frame service, scratch buffers, renderer.
3. Render features, such as `MeshRenderFeature`, which bridge render-domain
   data to Vulkan commands.

`DefaultRenderPipeline` owns the built-in render queue and camera render data,
and the built-in mesh feature receives references to those extracted objects.
Extraction and rendering happen in the same frame: there is no buffered
sim-to-render handoff, so the renderer reads the state extraction just built.
During `ExtractRender`, the pipeline:

- finds the first active camera in visible registries
- builds Vulkan-style camera matrices and frustum
- extracts static mesh components into `RenderQueue`
- sorts opaque items

`RenderExtractionSystem` copies data out of ECS. It intentionally emits
`RenderQueueItem` values, not pointers into chunks, so structural changes after
extraction cannot invalidate draw submission.

`Renderer` owns `IRenderFeature`s. Features receive `RendererServices` during
`Setup()` and cache direct pointers. They should not resolve engine services in
the hot draw path.

`Renderer::DrawFrameScheduled()` owns:

- acquire swapchain image
- rotate frame scratch
- record render phases
- submit and present
- return structured lifecycle results to `RuntimeFrameLoop`

`VulkanFrameService` owns per-frame command pools, semaphores, fences, present
wait handling, and deletion queue advancement. Swapchain instability is reported
as lifecycle state, not leaked into simulation time.

## Audio

`AudioService` is an SDL-backed service. It owns:

- audio device
- bus table from `EngineAudioConfig`
- built-in `Engine` bus
- voice slots and SDL audio streams

It does not own clips. Clips live in `AudioClipCache`. `AudioService::Play`
copies data into SDL streams and returns a generational `VoiceId`.

`AudioSourceComponent` is a scene-authored emitter:

- serialized fields: sound (a `sound.definition` data asset), gain, looping, play-on-active
- runtime fields: voice, started
- component trait `OnAdd` retains the sound, which holds its clips
- component trait `OnRemove` stops the voice, then releases the sound

The invariant is: a voice never outlives the clip reference that feeds it.

`AudioSystem` runs during `FramePhase::Update` over `FrameZoneView::Audio`:

1. `SoundPlayer::Update` sets each sound's loudness and side from the drawn view, then `AudioService` ticks
2. sweep voices for partitions no longer in the audio domain
3. visit active `AudioSourceComponent`s and apply start rules

Dormant zones are silent because they are absent from the audio span. Distance and
direction come from the sound's definition (`docs/audio/sound-definitions.md`).
Music is decoded as it plays (`docs/audio/music.md`).

## Platform And Input

SDL integration is split:

- `PlatformServices` owns the video and window services as a group and creates
  the primary window; `Engine` owns it as `Engine::Platform()`.
- `SdlWindowService` owns windows and window state. A window asked for client
  decorations (`EngineWindowConfig::ClientDecorations`) draws its own frame:
  the application publishes `WindowFrameRegions` (caption rects, whether
  dragging is permitted, the resize border) and `SdlWindow` classifies the
  platform's hit test against them (`ClassifyWindowFrameHit`); where hit
  testing is unavailable the platform frame stays.
- `SdlInputCapture` translates SDL events into `InputFrame`.

`Game::OnPlatformEvent` sees each SDL event before input capture. If it marks
the event handled, the default input path skips it.

`InputFrame` has held state plus edge lists. Edges persist until something
drains them, so a frame running zero fixed ticks cannot lose an impulse during
a lifecycle frame or a stall: the mapper drains them once per frame into its own
per-clock latches, and `FrameDriver` drains them on the first fixed tick for
hosts running no mapper.

Only `PreSimulateContext` (where the mapper runs) and `FrameUpdateContext`
(editor viewports and debug tooling) carry the raw frame. The fixed-tick,
physics, post-fixed, extract, audio, and end-frame contexts do not: simulation
reads resolved actions, and a fixed tick reading devices directly would have no
defined answer on a frame that ran several ticks.

`InputActionResolveSystem` (`input/InputActionResolveSystem.h`) is the mapper
over `InputFrame`, and the only thing on the gameplay path that reads it.
`SdlGamepadCapture` folds connected pads into the same frame; keyboard, mouse,
and gamepad all bind through one control vocabulary.
Gameplay reads `InputActionState`: `Tick()` for the simulation, `Frame()` for
presentation. Controls are bound in `input.profile` assets against actions
declared in an `input.actions` asset; contexts are activated by lease through
`InputContextSet`. See `docs/gameplay/input.md`.

The mapper takes the frame's edges during `PreSimulate` and latches them per
clock, which is what lets a motion or wheel impulse survive a zero-tick frame
rather than only a button press.

## Concurrency

There are two worker lanes. Do not mix their contracts.

`JobSystem` is the frame lane:

- fork/join inside the current phase
- caller participates
- zero workers means deterministic inline execution
- no nested `ParallelFor`
- one active `ParallelFor` per pool
- jobs must not throw
- jobs must not touch ambient mutable engine state

There is no intra-frame ECS parallelism in the runtime frame. The former
one-job-per-zone helper was retired with the per-registry storage it depended on,
and nothing replaced it: a room-shaped span costs tens of microseconds against a
dispatch floor of roughly 300 µs. Disjoint storage partitions remain a valid axis
if a workload ever clears the floor — see
[`ecs/parallelization.md`](ecs/parallelization.md). The pool's consumers today are
editor and asset-side.

`AsyncTaskQueue` is the cross-frame lane:

- work runs on task threads
- commit runs on owner thread during `DrainAsyncTasks`
- owner-thread APIs are `Submit`, `Cancel`, `DrainCompletions`, `PumpWork`
- zero workers is test mode only; `PumpWork` runs work inline
- commits are atomic and cannot be split by the drain budget
- work and commit must not throw

Async work should produce plain data. Engine state is re-entered only through
the commit callback.

Runtime knobs in `EngineRuntimeConfig`:

| Field | Purpose |
| ----- | ------- |
| `JobWorkerCount` | `-1` auto, `0` deterministic inline, positive fixed worker count. |
| `AsyncTaskThreadCount` | Dedicated async task threads. Engine config requires at least one. |
| `AsyncCommitBudgetMs` | Soft owner-thread commit budget. First ready commit always runs. |
| `FixedTickRate` | Simulation tick rate. |
| `TargetFps` | Optional frame-rate limit (`r.target_fps`); see `docs/renderer/frame.md`, Pacing. |

## Dependency Directions

Think of the modules as layers with a few intentional integration modules:

```text
app
  -> runtime, zone, jobs, platform, graphics, render, audio, debug, core

runtime
  -> time, input, render packet, frame registry views

zone
  -> world/registry, jobs async queue, runtime discontinuities

world
  -> ecs, math, core metadata/serialization
  -> render/audio only in built-in serialization and default registry helpers

ecs
  -> standard library data structures only

assets
  -> core assets/serialization/logging
  -> render/audio/graphics caches through AssetSystem and loaders

render
  -> math, ecs/world data, asset handles/caches
  -> graphics/vulkan only for render features and current camera extent type

graphics/vulkan
  -> core services/logging, platform window/surface, Vulkan
  -> renderer owns render features, but does not know ECS

audio
  -> core config/logging/services, SDL
  -> world/ecs, transforms and the presented view only for AudioSourceComponent,
     AudioSystem and SoundPlayer

platform/input
  -> SDL, core services/config

math
  -> no engine dependencies
```

Important nuance: `core/assets` is an integration layer, not pure low-level
core. It knows about render, graphics texture caches, and audio clip caches.
Do not use its dependency shape as permission for other low-level `core/`
systems to know about gameplay or backend modules.

## Adding New Things

New component:

1. Define plain data near the owning feature. Components must be trivially
   copyable (enforced by a `static_assert` in `World::RegisterComponent`).
2. Annotate the struct with `SENCHA_COMPONENT("<identity>")`, the identity
   whose hash names it in cooked content and on the wire. Once content exists
   the identity is frozen; `test/core/ComponentIdentityFreezeTests.cpp` pins
   every engine one.
3. If it is authored, add `SENCHA_SCHEMA("<name>")` and tag each authored
   member with `SENCHA_FIELD("<snake_case key>")`. A member initializer is the
   field's default; a member without one is required. A member whose type is
   a named id (a tag, an item, an ability, an equipment layout) is written by
   its name ("Named-id fields"). An initializer may be
   any expression, so a `SENCHA_DEGREES` angle, stored in radians, states its
   default as `ToRadians(60.0f)` from `<math/Angle.h>`. Untagged members are
   invisible to the schema, so adding one never changes the scene format or
   the wire layout. `SENCHA_SCENE_CHUNK("XXXX")` makes it persist into scenes,
   `SENCHA_REPLICATED` puts it on the wire. `SENCHA_AUTHORITY_MATERIALIZED`
   says only the simulation authority creates what carries it:
   - a machine that is not the authority imports none of those entities, nor
     anything parented beneath one, from a level, a zone or a prefab, and does
     not count them among the zone's authored entities;
   - a prefab whose root carries it is a bare entity there, which the wire fills;
   - the writer never sends such an entity's authored id;
   - the component must travel (a static assertion says so), since the wire is
     the only way it arrives.

   `SENCHA_SAVED` says a save holds it: a body keeps it as a patch against its
   prefab. A component without it follows content and a save never holds it
   there, so state a player must keep is annotated and session state is not
   (`docs/gameplay/saves.md`, "What a save holds of an entity"). A hand-written
   serializer derived from `TypedComponentSerializer` reads the same
   annotation off its component. On a `SENCHA_SAVED` component two field
   annotations split the forms: `SENCHA_RUNTIME` is in the saved form only,
   never authored and never offered by tools, and `SENCHA_UNSAVED` is in the
   scene form only; either needs a member initializer
   (`docs/gameplay/saves.md`, "Run-time fields").
4. List the header under `sencha_generate_component_metadata(...)` in the
   owning target's CMake (a game module lists it as `COMPONENT_HEADERS` of
   `sencha_game_module`) and include `<path/Header.sencha.h>` at the end of
   the header, guarded by `#if !defined(SENCHA_CODEGEN)`. The path is the
   header's own relative to its include root.
5. Add the type to the feature's `ComponentSet` (`AudioComponents`,
   `MovementComponents`, ...). That is the only registration edit; the
   registrar reads what follows off the schema, and
   `test/core/EngineComponentRosterTests.cpp` fails on an annotated engine
   component no feature names.
6. Add `ComponentTraits<T>` only if lifetime hooks are needed, declared in the
   component's header with the bodies in its `.cpp`. A component holding
   asset handles retains on add and releases on remove through a world
   resource that stores cache pointers.

New asset type:

1. Add/confirm an `AssetType` and registry extension.
2. Add a cache or runtime store with generational handles if residency matters.
3. Implement `IAssetStager::LoadStaged` and owner-thread `CommitTyped`.
4. Wire it into `AssetSystem::Load*`, `TryAcquire*`, `Release*`, and `LoaderFor`.
5. Extend `AssetPreloader` if the type should stream from manifests.
6. Keep importers cook/dev-only if they parse source formats not meant to ship.

New system:

1. Pick the phase based on the data contract, not convenience.
2. Use the context's active registry span.
3. Avoid global registry mutation inside registry-parallel work.
4. Use `CommandBuffer` for structural changes during ECS iteration.
5. Register before schedule init, and declare phase-local order with `After`
   only when there is a real dependency.

New render feature:

1. Keep scene extraction separate from draw submission.
2. Add render queue or packet data if the renderer needs new copied state.
3. Implement `IRenderFeature`.
4. Cache Vulkan service pointers during `Setup()`.
5. Release GPU resources in `Teardown()`.

## Sharp Edges And Current Gaps

- Binary scene serialization does not support asset-backed runtime handles yet.
- `AssetSystem` logs `Generated` and `Embedded` sources as not implemented for
  current asset types.
- Runtime asset stores are game-owned in CubeDemo, not engine-owned.
- Asset caches and Vulkan services are owner-thread objects.
- No chunk-parallel query API exists yet.
- No concurrent execution of multiple systems inside one phase exists yet.
- Transform propagation can run zone-parallel, but is serial by default because
  the target workload is a few room-sized zones.
- `DefaultRenderPipeline` uses the first active camera it finds in visible
  registries.
- Transparent materials currently warn and render through the opaque path.
- Audio has no listener/spatial attenuation and no streamed music path yet.
- Debug UI requires Vulkan and `SENCHA_ENABLE_DEBUG_UI`.
- Cook/import code lives in `sencha_cook`, which links the engine and is never linked
  by it.

## Architectural Smells

Be cautious when you see:

- a task-thread lambda capturing engine services, caches, `Renderer`, or live
  registries by reference
- worker jobs writing global or shared mutable state without explicit merge
  slots
- a component containing `std::string`, `std::vector`, owning pointers, or
  backend resources
- a lifecycle hook calling structural ECS APIs
- direct `World::AddComponent` or `DestroyEntity` inside query iteration
- a renderer or Vulkan service reading live ECS state during draw
- a service resolving sibling services at use time instead of taking them as
  explicit constructor dependencies
- a handwritten asset manifest
- a scene field storing runtime handles without a path/string serialization
  story
- a low-level `core/` module including `app/`, `graphics/`, `render/`, or
  gameplay-specific headers, except for the known `core/assets` integration
  layer

## Existing Documentation

Read this map with:

- `docs/ecs/overview.md` for ECS concepts and new-component basics
- `docs/ecs/queries.md` for query accessors
- `docs/ecs/command-buffers.md` for deferred structural mutation
- `docs/ecs/component-traits.md` for lifecycle hooks
- `docs/ecs/parallelization.md` for job/async rationale and constraints
- `docs/assets/pipeline.md` for the asset pipeline plan and current status
- `docs/audio/runtime.md` for voices, buses, clips and scene audio sources
- `docs/audio/captions-and-dialogue.md` for the planned subtitle, closed
  caption, audio cue, and dialogue-line layer
