# Sencha Engine Roadmap

Status: standing master plan (2026-07-02). Supersedes `docs/plans/real-engine-roadmap.md`;
that plan's phase spine (0 through 4) is absorbed here. Its Phase 0 (the SDK boundary)
and most of Phase 1 (the editor product loop) are recorded as shipped; Phases 2 through 4
map into the v1.0 tracks below. Companion execution docs remain authoritative for their
own detail (see Section 12).

Audience: whoever implements any item here (human or agent), and reviewers. This document
owns versions, gates, and sequencing for the whole engine. Execution detail lives in the
specialist docs it references.

---

## 0. Thesis

Sencha v1.0 is the release where an indie team ships a real 3D action-adventure game on
installed Sencha binaries and never touches engine source. Measured against shipping the
same game on a general-purpose commercial engine, the reasons to choose Sencha are the
workflow: the brush-to-cook-to-play loop, gameplay authored as data over uniform systems,
scripting for content logic, and streaming that does not hitch.

Sencha v2.0 is the release where a small studio ships a bigger and prettier game and
iterates fast enough that the tooling disappears from their critical path.

Sencha v3.0 is the release that is credible for a first-party, large-scale, open-field
action-adventure production: the streaming, rendering, animation, and editor stability
hold up at content-team scale.

Two internal target games are the forcing functions: Loss Function (an FPS-Metroidvania)
and a 3rd-person Zelda-like. Per CLAUDE.md directive 1, those names and genres appear in
planning prose only. Every item below is a shape-neutral mechanism the two games
configure with data; the genre is never a type.

---

## 1. Invariants

The CLAUDE.md prime directives bind every item in this plan: name mechanisms, never
intents; requirements are user-facing, not engineering directives; behavior comes from
data, not branches; earn every abstraction. So do the concurrency rules (two lanes, no
third), the determinism rules (serial equals parallel where it matters), and the layering
rules (editor and cook code never link into the runtime).

Carried forward from the superseded roadmap, still load-bearing:

- **The engine, editor, and runtime are a versioned binary product. A game developer
  never rebuilds them.** The published contract is the module ABI (the fingerprint
  handshake) plus the cooked-content formats. Anything that would force a game developer
  to recompile the engine to change gameplay is a defect.

One invariant this document adds:

- **Every roadmap item names the seam or code it builds on.** An item that names no
  existing seam is a design task, not a build task, and is labeled as such. This is the
  containment for the vocabulary-vs-code problem in Section 3.

---

## 2. Where we are (the honest starting line)

Verified against the tree at the time of writing, not against older docs' claims.

Done and load-bearing:

- ECS: archetype SoA storage in 16KB chunks, `CommandBuffer` structural changes,
  `Changed<T>` chunk-conservative change detection, cached queries, `ComponentTraits`
  lifecycle hooks, generational entity ids, roughly 852 green tests.
- Concurrency: `JobSystem` fork-join plus `AsyncTaskQueue`,
  with `worker_count == 0` as the deterministic reference path.
- Frame hosting: `FrameDriver` with the fixed eleven-phase frame, `EngineSchedule`
  topologically ordered systems, and fixed-tick simulation paced by a wall-time
  accumulator with presentation-only wall time and real sub-tick interpolation.
- Renderer: Vulkan forward pass for static meshes, `.smat`/`.stex` materials and
  textures, point lights (max 64, unshadowed), extraction by copy behind the
  render-domain vs `graphics/vulkan` split.
- World: `RuntimeWorld` over partitioned entity storage, `AsyncZoneLoader`
  publish-by-handoff streaming, `WorldPartitionRuntime` demand policy over a cooked
  manifest, `ZoneParticipation` compiled to Visible/Physics/Logic/Audio frame spans.
- Assets: `IAssetStager` staged-load contract, content-hashed `CookedCacheIndex`,
  `.cooked/` overlay, source importers, asset hot reload for materials and textures.
- SDK boundary: engine as a shared library, `install()`/`find_package(Sencha)`,
  `sencha_game_module()`, the ABI fingerprint handshake, the out-of-tree `templates/`
  project. (The superseded roadmap's Phase 0, shipped.)
- Reflection: module-stable `ComponentTypeId` and `TypeSchema`/`Field` metadata shared
  by serialization, the inspector, and the module boundary.
- Physics: Jolt behind a PIMPL firewall (`engine/src/physics/`), one shared
  `PhysicsWorld` bound to ECS by `RigidBodyBinding`, `CharacterControllerSystem`,
  `PhysicsQueries` (raycast/shapecast/overlap), `ZoneCollisionLoader`, enforced by the
  physics-isolation fitness test.
- Gameplay framework: AbilityKit (gameplay tags, attributes, effects, abilities as POD
  components plus data plus uniform systems), the data-driven movement stack
  (`MovementProfile`, ground/air locomotion, jump execution, `MovementIntent`), and
  `CameraRig` with first-person/third-person/fixed as data.
- Input action mapping: `input.actions`/`input.profile` assets over keyboard, mouse, and
  gamepad, resolved per fixed tick by `InputActionResolveSystem`, with lease-held contexts
  and priority claim. Aim lives on the controlled entity (`LookOrientation`), not the
  camera. (Track A item 1, shipped.)
- Editors: kyusu, shudei, and kettle over `editor_common` (docking UI, themes, keymap
  rebinding, `CommandStack` undo, reflection-driven inspector that picks up game-module
  components, out-of-process PIE spawning the real `app` host, material hot reload).
  The brush half-edge kernel with pure tested `BrushOps` verbs, the polygon face carve,
  four deep tools (Select, Brush, EdgeCut, FaceCarve), four-way viewports, gizmos with
  working-grid frames, and the level cook clustering brushes into per-cell static meshes.
  (Most of the superseded roadmap's Phase 1, shipped.)
- Fitness functions: layering, module ABI, physics isolation, framework isolation,
  mesh-edit dependency, and UI color checks exist as ctests and scripts.

Absent. This list is the roadmap's backlog:

- Animation runtime: clips and skeletons load, but nothing samples, blends, or poses.
  Skinned meshes cannot be drawn at all (no `SkinnedMeshComponent`, no GPU skinning).
- Game-facing UI/HUD: the authored UI substrate is in progress (Track A item 9); until it
  lands, ImGui is debug and editor only.
- Navigation: core in progress (`docs/plans/navigation-core.md`); no Kyusu tooling yet.
  AI: none. Save games: none. Localization: none.
- Rendering: no skybox, no probe GI; the post chain runs registered effects
  with bloom and nothing else (`docs/renderer/post-effects.md`). Blended materials
  draw sorted back to front in `MeshForwardPass`, and CPU particles (Phase 1,
  `docs/particles/runtime.md`) draw after them. (Spot and
  point shadows and baked static direct lighting shipped 2026-07; hemispheric ambient
  is still the only indirect term.)
- Cinematics/sequencer: none.
- World partition: authored Zone AABBs, Docks, Links, cooked manifests, graph
  streaming policy, and adjacency all shipped (`docs/plans/world-partition/`).
  Not shipped: see-through portals and multi-space presentation (Track C item 7).
- Scripting runtime: none (in scope for v1.0 by owner decision, Section 5 item 3).
- Shipping: no packaging step, no dev-vs-shipping build configurations, no incremental
  cook, binary cooked scenes blocked on the asset-handle codec.
- Editor: no prefab assets, no placement palette, no general asset browser, no
  collision or navigation view modes, no autosave, no game-module hot reload.
- Audio: no spatialization, no streamed music.
- Tooling: no memory tracking, no sampling profiler (a timing panel exists).
- CI: none. The fitness scripts exist and nothing runs them.
- Platforms: Linux plus SDL3 plus Vulkan only; no Windows bring-up yet, no headless
  render build.

---

## 3. Vocabulary vs code

Some terms used by CLAUDE.md and older docs read as if they name existing code. They do
not. This table is the containment: a reader must never mistake prose for substrate, and
an implementer must never "helpfully" build the named interface before its second
implementation exists. When a term lands as code, delete its row.

| Term | Appears in | Status today | Becomes code |
| --- | --- | --- | --- |
| `IZonePopulationStrategy` | CLAUDE.md | Stance only. No interface, no strategy. Not to be built until a second population policy exists (directive 4). | Deferred, Section 11 |
| `IPoseModifier` | CLAUDE.md, superseded roadmap | Stance only. No animation runtime exists to modify poses. The superseded roadmap's "skinned mesh exists" claim was about asset data; nothing renders skinned meshes. | Track A, v1.0; seam added only with the second modifier |
| Navigation (area classification, cost biasing, hierarchical cross-zone planner) | `docs/plans/navigation-core.md` | Core in progress: cook product, runtime queries and links, runtime tile rebuild. Area authoring (`BrushRole`), Kyusu tooling, and the planner are not started. | Track A, v1.0 core; planner v2.0 |
| Binary cooked scenes | core-systems-map.md | Codec seam exists (`SceneFieldCodec::IsText()`); the asset-handle binary path asserts unimplemented. | Track F, v1.0 |

---

## 4. The version arc and gates

Three versions, each with a demonstrable gate. Track detail follows in Sections 5
through 10; this section is the cut.

### v1.0: an indie team ships a real 3D action-adventure

The honest cut of what "ship a real game" requires. In: skinned animation, directional
shadows, transparency, skybox, minimal post (tonemap and exposure), CPU particles, HUD,
save games, input action mapping, in-zone navigation, a minimal AI substrate, spatial
audio and streamed music, streaming with budgets and state memory, the scripting runtime,
packaging for Linux and Windows, binary cooked content, CI with determinism gates, and
the designer editor loop (prefab assets, placement palette, asset browser, the first
batch of face-carve-class tools, collision and navigation view modes, play-from-here,
autosave, the validation dashboard).

Explicitly not v1.0, each recorded with a revisit trigger in Section 11: GI,
cinematics, full localization (string tables only in v1.0), game-module hot reload, the
hierarchical cross-zone planner, the sampling profiler, a second RHI or platform beyond
Windows.

Gate: the FPS-Metroidvania vertical slice (three interconnected zones authored in kyusu
with brushes, prefabs, and volume brushes; a skinned animated player and enemies; enemies
that perceive, path, and attack through data-authored abilities; a HUD bound to
`AttributeSet` values; remappable input from data; script-driven entity behavior; save
and restore mid-progression with world state intact) is cooked, packaged, and completes a
scripted playthrough on clean Linux and Windows machines containing no engine source and
no editor, with zero missed fixed ticks during a declared traversal corridor, and CI is
green including the determinism gate.

### v2.0: a small studio ships bigger, prettier, faster

In: baked GI, the full post stack, GPU particles, point and spot shadows,
cinematics/sequencer, visibility and vista proxies, the full earned set of participation
tiers, the hierarchical cross-zone planner, a grown AI substrate, full localization,
game-module hot reload, the sampling profiler, mature memory tracking, content version
migration with upgrade-on-load, deeper incremental cook, and the editor's partition map
view and sequencer timeline.

Gate: the 3rd-person target's slice (seamless indoor and outdoor traversal past vista
proxies, one data-authored cinematic, a second language selected by cvar, and a gameplay
change iterated via game-module hot reload without an editor restart) runs at the
configured frame budget as verified by the sampling profiler, and a v1.0-era cooked
project loads through migration with no authoring change.

### v3.0: credible for first-party scale

In: open-field cell streaming with HLOD and impostors, terrain, water, weather and
time-of-day as data, dynamic GI at scale, animation at production depth (full-body IK
layers through the earned pose-modifier seam), a second platform or RHI (trigger-driven,
Section 11), distributed cook, GPU profiling and frame capture tooling, and editor
stability at content-team scale (mass validation, soak-tested sessions, concurrent
authoring without data loss).

Gate shape (concrete numbers to be pinned when v2.0 ships): an open-field region of
stated size streams hundreds of cells through the traversal-hitch contract at 60 fps on
stated target hardware, authored by more than one person concurrently without data loss.

---

## 5. Track A: gameplay runtime

Each item states its mechanism, version, the seam it builds on, and its gate.

1. **Input action mapping (v1.0). SHIPPED.** `input.actions` and `input.profile`
   `.sdata` assets map device controls to named actions with edge, held, and axis
   semantics, resolved per fixed tick by `InputActionResolveSystem` over
   `input/InputFrame.h`. Contexts are activated by counted lease and claim shared
   controls by priority. Actions feed `movement/MovementIntent.h` and AbilityKit
   activations through the game's own bridge system, so player input and AI share one
   activation path. Gate met: the template game rebinds movement and jump from
   `templates/fps/assets/data/input_default.sdata` with no recompile, and an edge arriving on
   a zero-tick frame fires on the next fixed tick (`InputRuntimeFixture`,
   `InputResolve`). Keyboard, mouse, and gamepad all bind through one vocabulary.
   Resolved tick records are flat, tick-stamped, action-indexed value arrays — the shape
   a player command projects from, which is what the networking track builds on.
   Deferred: a rebinding UI, chords and timed sequences, analog-to-digital thresholds.

2. **Animation runtime (v1.0).** Shipped as specified by
   [animation-runtime.md](animation-runtime.md): stateless selection over gathered
   facts and requests, slot maps resolving behaviors to clips, blendspaces and flows,
   one clip clock (`anim/AnimPlayback.h`), gameplay and cosmetic events through the
   authored verb vocabulary, and a pose pass in the post-fixed phase whose parallel
   path matches the serial one (`AnimPose.TheParallelPassMatchesTheSerialOne`). Clip
   sampling (`anim/AnimationClipSampling.h`) and the `skinned_pose` golden came first,
   with Track B item 1. The earlier single-clip player was removed; the animation
   editor's migration panel converts scenes that still name it. The `IPoseModifier`
   seam is still added only when a second pose modifier exists (directive 4). Open
   animation work is recorded in `docs/deferred.md`.

3. **Scripting runtime (v1.0; owner decision 2026-07-02, recorded in Section 11).** An
   embedded Lua-family VM hosted as an engine service. The design constraints that keep
   it inside the invariants:

   - Scripts are assets: they flow through the `IAssetStager` staged-load contract and
     the cooked cache, and they hot-reload like materials do. Script iteration is the
     cheapest loop in the engine.
   - Scripts drive behavior only through existing seams: `CommandBuffer` for structural
     change, gameplay tags, AbilityKit definitions and intents, cvars, and component
     reads/writes through the reflection registry. No raw registry mutation surface, no
     parallel flag system.
   - Script-defined components register through the same `TypeSchema`/`ComponentTypeId`
     path as game-module components, so the kyusu inspector picks them up with zero
     editor changes.
   - Execution stays inside scheduled systems on the two existing lanes. A script
     callback is a system detail, not a third concurrency lane.
   - Determinism holds: no wall-clock time, no address-derived identity, no unseeded
     randomness exposed to scripts by default.

   Positioning: native game modules for systems-heavy code, scripts for entity behavior
   and content glue. Neither replaces the data path; a request that data vocabulary can
   express still lands as data. Guardrails ship as roadmap items alongside the runtime:
   a fitness ctest asserting the script API surface exposes only the seams above, and
   the determinism gate (Track E) extended over script-driven fixed-tick systems. The
   track's first task is a recorded design task: VM selection (recommendation: Lua
   through a minimal binding layer owned by the engine, no framework dependency).
   Gate: the template game's entity behavior is authored in a script asset, edits
   hot-reload in PIE without a restart, and the determinism gate passes with scripts
   in the loop.

4. **AbilityKit world sinks (v1.0).** Wire the framework's stubbed sinks to the world:
   `IImpulseSink` and `IHitQuery` to Jolt via `PhysicsQueries`, `IMontageSink` to the
   animation runtime. The framework itself is landed; this item is integration only.
   Gate: the Dash and Fireball fixtures from `docs/gameplay/abilitykit.md` Stage 6 run
   against real physics and animation.

5. **Navigation core (v1.0).** A navmesh cooked per zone as a sibling artifact of the
   level cook, from the shared static-collision triangle source that also feeds the
   collision bake (the cooked `.scol` is a Jolt blob and is not read). Area
   classification enters as area volumes, sourced from `BrushRole` volumes once they
   exist; cost biasing is policy data; a runtime query service answers projection,
   nav-raycast, reachability, travel cost, routes with explicit link traversals, and
   reachable-region enumeration. No authored waypoint-path primitive. Execution spec:
   `docs/plans/navigation-core.md`. Gate: an agent paths around cooked level geometry,
   and an area cost change re-routes it with a data change only.

6. **Hierarchical cross-zone planner (v2.0).** The one greenlit irreducible abstraction:
   zone-graph planning over partition adjacency (Track C metadata), refined per zone by
   the navmesh query service. Pull-in trigger: the v1.0 slice needs an AI that paths
   across a zone boundary.

7. **AI substrate (v1.0 minimal, v2.0 grown).** A perception system (sight cones via
   `PhysicsQueries` raycasts, hearing from staged stimuli) publishes each tick's
   observations and writes no gameplay state; authored behavior reads them through the
   engine's `perception.*` queries, and memory, if wanted, is a separate consumer
   (`docs/plans/perception.md`). Behavior selection is data (utility and consideration
   tables) producing AbilityKit intents. No behavior-tree object model and no per-entity behavior object, consistent
   with the posture recorded in `docs/gameplay/abilitykit.md`. Gate: an enemy authored
   entirely as data patrols, perceives the player, and attacks through an ability.

8. **Save system (v1.0).** Gameplay persistence as the zone state overlay (Track C
   stateful detach and `ZoneStateRecord`) plus a global record, serialized through the
   existing `TypeSchema` machinery, distinct from scene serialization. Gate: save
   mid-zone, kill the process, restore; opened doors and taken pickups stay opened and
   taken.

9. **Authored UI (v1.0 HUD and menus).** A retained authored presentation layer over
   RmlUi: RML for structure, RCSS for presentation, native code for state and behaviour.
   Documents consume copied presentation models and emit semantic actions; no pointer
   crosses the boundary and no gameplay state lives in a document. Cooked `.sui` packages
   through the existing asset pipeline, drawn in the `ApplicationUi` render phase, driven
   by the existing input action and context machinery. Hosted by games and by Sencha
   applications alike -- Kyusu is a first-class consumer, which is how its inspector,
   browsers and chrome stop being permanently docked ImGui panels. ImGui stays for
   diagnostics. Execution detail in `docs/ui/architecture.md`. Gate: a HUD showing
   `AttributeSet`-bound health renders in a shipping-config build with debug UI compiled
   out, and one real Kyusu surface is authored rather than immediate-mode.

   The menus half has landed as the application shell (`docs/gameplay/pause.md`): the
   runtime composes a pause menu for any host that can present one, so a game gets
   Resume / Options / Exit to Desktop without writing pause code, declaring an action or
   registering a context. Pause is a session transition with one owner rather than a
   timescale write -- suspension and rate are separate facts on `RuntimeFrameLoop`, a
   live session degrades to suppressing local input rather than freezing the match, and
   the frame that recognises the request runs no further ticks. Back is routed, with the
   shell as the fallback, so a future inventory or frontend takes it without fighting.
   Entries and options rows are data keyed by stable ids. `CVarArchive` makes
   `CVarFlags::Archive` mean something for the first time. Deferred with it: in-game
   control rebinding, and a slider control richer than a row that cycles.

10. **Audio spatialization and streamed music (v1.0).** A listener component and
    distance/pan attenuation in `AudioSystem` over the audio participation span; streamed
    long-form playback through the async lane. Builds on `AudioService` voices,
    `AudioClipCache`, and `CaptionRuntime`. Gate: a positioned emitter attenuates and
    pans as the listener moves, and a music stream plays without a resident full decode.

11. **Localization seam (v1.0 string tables, v2.0 full).** String-table assets keyed by
    a locale cvar; captions and the HUD read through the table. The full pipeline (font
    fallback, localized audio routing) lands in v2.0.

12. **Cinematics/sequencer (v2.0).** Keyed tracks over component fields, camera, and
    animation as a data asset, integrated with the Track C transition model. Deferral
    trigger in Section 11.

---

## 6. Track B: rendering

Ordering inside this track matters: item 1 blocks the animation runtime, which blocks
the 3rd-person target. Everything stays behind the existing render-domain vs
`graphics/vulkan` split (extraction copies, the renderer never reads live ECS); that
split is also what keeps the second-RHI decision cheap to revisit (Section 11).

1. **`SkinnedMeshComponent` plus GPU skinning (v1.0, first).** Skinning matrices from
   the animation pose buffer, palette upload, vertex-shader skinning. `MeshGeometry`
   already splits skinning streams from base vertex streams by design, so the mesh
   format seam exists; `render/skinned_mesh/` caches load the data today. Gate: a
   skinned character renders and animates in a cooked level.

2. **Shadows (spot and point shipped 2026-07; directional cascaded deferred).** The
   renderer lighting work superseded this row's ordering and shipped spot and point
   shadows first: a shared depth atlas, a depth cube array, and renderer-owned
   residency with budgets and caster-diff invalidation
   ([`docs/renderer/shadows.md`](../renderer/shadows.md)). There are no directional
   lights yet; directional plus CSM lands with the outdoor/sun need, and the rule that
   AO never contains sunlight is recorded against that future work
   ([`docs/renderer/baked-lighting.md`](../renderer/baked-lighting.md)).

3. **Transparency pass (v1.0). Shipped.** `MeshForwardPass` draws blended materials
   back to front per view (`BuildTransparentOrder`), depth write off. Order-independent
   transparency and blended shadow casters are not built
   ([`docs/renderer/open-work.md`](../renderer/open-work.md)).

4. **Skybox (v1.0).** A cubemap background pass.

5. **Post-processing (v1.0 minimal, v2.0 stack).** v1.0 fills the reserved post phase
   with tonemap and exposure. v2.0 grows the stack (bloom, SSAO, color grading) as
   data-ordered passes, one pipeline, features toggled by data.

6. **Particles (v1.0 CPU, v2.0 GPU).** v1.0 Phase 1 shipped: a CPU runtime per
   presenting World, `particle.effect` data, the cosmetic `vfx.emit` verb, and a
   premultiplied billboard feature drawn after the forward pass's blended meshes
   ([`docs/particles/runtime.md`](../particles/runtime.md),
   [`docs/renderer/particles.md`](../renderer/particles.md)). Since then: held
   (`vfx.attach`) and placed emitters, distance emission, cosmetic collision,
   wind and turbulence, the Hoshi workspace, and velocity-, upright- and
   flat-facing quads with culling and a level of detail by instance kind,
   ribbons and mesh particles, and extraction and wandering particles across
   the frame lane. Next: soft particles. v2.0: GPU simulation, if the
   investigation triggers in [`docs/particles/runtime.md`](../particles/runtime.md)
   ("GPU simulation") are met.

7. **Decals (shipped, ahead of v2.0).** Placed decals are cut out of the level's surfaces when it is
   cooked, and marks out of whatever is struck while the game runs: from a cue by the kind of surface, from a
   response, and from particles where they land ([`docs/renderer/decals.md`](../renderer/decals.md)). What was left
   out, and what would make it due, is in [`docs/plans/decals.md`](decals.md).

8. **GI (v2.0 baked, v3.0 dynamic at scale).** Explicitly not v1.0; hemispheric ambient
   remains the indirect stand-in. Trigger in Section 11. The accepted design is the
   renderer phase-3 plan's Phase 3B (zone-scoped L1 SH probe volumes plus cooked AO),
   and its first substrate slice shipped 2026-07 as baked static direct lighting
   (phase-3 plan Section 7C): static lights bake into per-zone lightmap atlases
   (charts grown across authored soft edges over brush geometry) and leave the
   runtime light set, answering the measured 64-light forward cap at raw brush
   density. Probes and AO ride the same bake machinery (BVH, chart/atlas/raster
   kernels, cook seam, staleness hashing, per-zone texture streaming) when GI lands.

9. **Terrain, water, volumetrics, weather and time-of-day as data (v3.0).**

---

## 7. Track C: world at scale

This track absorbs `docs/action-adventure-core-runtime.md`; that document remains the
execution spec (its stages are referenced below), this roadmap assigns versions and
gates.

1. **Streaming metrics and risk records (v1.0).** `ZoneBudgetRecord`,
   `TraversalBudgetRecord`, `StreamingTelemetryRecord`, `ContentRiskRecord` and their
   JSON writer (spec stage 1). Records first, UI second: these feed the editor
   validation dashboard (Track D).

2. **Traversal-hitch harness (v1.0).** A headless scripted traversal replay asserting
   zero missed fixed ticks and no synchronous fallback loads (spec stage 2). Wired into
   CI as a gate (Track E).

3. **`WorldPartitionRuntime` (v1.0).** SHIPPED. The metadata and policy layer over
   `RuntimeWorld`: zone identity, AABBs, graph adjacency, and Dock/Link topology; it
   issues load and unload requests to `AsyncZoneLoader` and participation changes to
   the resident set. Demand is graph policy, never an authored per-connection
   priority. Contracts: `docs/plans/world-partition/11-zone-runtime-model.md` and
   `12-spatial-compilation.md`.

4. **Participation tiers (v1.0 core subset, v2.0 full).** Grow `ZoneParticipation` only
   into the tiers the two targets measurably need first (Dormant, PhysicsShell,
   LogicHot; VisibleProxy arrives with the v2.0 visibility work). Tiers compile down to
   the existing frame spans (spec stage 4). Each tier is earned from a measured need,
   never adopted wholesale from the candidate list.

5. **Stateful detach (v1.0).** `DetachZone` by ownership handoff, off-thread overlay
   serialization, `ZoneStateRecord` (spec stage 5). Blocks the save system (Track A).

6. **Transition model (v1.0).** Typed transition scopes replacing ad hoc discontinuity
   handling (spec stage 6). v2.0 cinematics ride on it.

7. **Visibility, portals, vista proxies (v2.0).** Spec stage 8, paired with the
   VisibleProxy tier.

8. **Content risk dashboard (v1.0 minimal in debug UI, v2.0 as an editor panel over the
   same records).** Spec stage 9.

9. **Open-field cell streaming, HLOD and impostors (v3.0).**

---

## 8. Track D: editor and designer empathy

Two halves: the product loop, then the designer tool suite. The editor hardening backlog
(`docs/architecture/hardening-and-consolidation.md`, workstreams W1 through W6) is
absorbed here as v1.0 items with that document as the execution spec.

### 8a. Product loop

1. **Prefab assets (v1.0).** Entity templates as first-class cooked assets with
   instanced spawning and per-instance overrides. The deferral trigger recorded in
   `docs/plans/sencha-level-editor/00-overview.md` ("the first content need for a
   shared, overridable instance") has fired: placement UX needs it. Builds on the
   reflection and serialization path and the brush-instancing precedent.

2. **Placement palette and drag-place (v1.0).** A palette panel of prefabs and assets;
   drag into the viewport with surface snap via the picking service and the working-grid
   frames. Retires hierarchy-add-at-origin as the only placement path.

3. **General asset browser (v1.0).** Thumbnails and search over `AssetRegistry`;
   `MaterialLibrary` is the recorded seed. Requires a thumbnail render path (the feature
   dependency recorded in `docs/plans/sencha-level-editor/10-editor-ui-look-and-feel.md`).

4. **Collision and navigation view modes (v1.0).** Viewport overlays rendering cooked
   collision and the cooked navmesh through the consolidated editor line batch
   (hardening W5).

5. **Play-from-here (v1.0).** A PIE spawn override argument passed to the out-of-process
   `app` host.

6. **Autosave and crash recovery (v1.0).** Timed document snapshots plus a recovery
   prompt on next open.

7. **Content validation dashboard (v1.0 minimal).** An editor panel consuming Track C
   `ContentRiskRecord`s at save and cook time.

8. **Traversal probe overlays (v1.0).** Tool 9 in the suite below.

9. **Game-module hot reload (v2.0).** The recorded trigger ("gameplay-iteration pain on
   a real title") is expected to fire while dogfooding the two targets; honor it in
   v2.0. Script hot reload (Track A item 3) covers most iteration in v1.0.

10. **Sequencer timeline panel (v2.0), partition map view (v2.0), mass validation and
    concurrent-authoring stability (v3.0).**

11. **Editor hardening (v1.0).** W1 tier 2 (POD component descriptors, engine-owned
    serializer vtables), W2 (headless gizmo and picking math tests), W3 (whole-event
    routing), W4 (the unified live-edit transaction), W5 (consolidations), W6 (fitness
    suite growth), per the hardening doc.

### 8b. The face-carve-class tool suite

`FaceCarveTool` is the pattern: a tool born from a common level-design need (draw a
rectangle on a wall, decide it is a doorway, extrude), built as a pure tested `BrushOps`
verb (`CarveFacePolygon` over `BrushFaceFrame`) wrapped in an undoable command, restricted
to an honest domain, validated by `BrushValidateAndRepair`. Ten more tools in that mold,
mechanically named. Batch 1 (tools 1, 2, 3, 5, 8, 9, 10) is v1.0; batch 2 (tools 4, 6, 7)
is v2.0. Every batch-2 tool states its restricted domain up front, the way the carve
states that its host has to be flat enough to be a 2D workspace.

1. **`LoftSteps` (v1.0).** Stairs and ramps from a dragged rect plus rise-run data.
   Pattern: vertical traversal is the most common blockout task. Mechanism: a
   construction verb beside `MakeBox`/`MakeCylinder` taking step parameters (rise-run or
   count, steps or ramp) as data; a wedge primitive falls out for free. The default rise
   reads the project's `MovementProfile` step height through reflection, so stairs are
   climbable by construction.

2. **Through-openings (shipped).** Doorways and windows are `CarveFacePolygonThrough`:
   the shape is cut out of the picked face and of the first face opposite it, and the
   two openings are bridged into a tunnel whose walls inherit the host `FaceMaterial`.
   A run of the outline lying on the host rim opens a notch through the side beside it
   instead of walling, which is what makes a doorway rather than a window with a sill.

3. **`FrameFaceShape` (v1.0).** Opening framing: door and window trim, recessed panels,
   inset fixtures. Mechanism: two concentric `CarveFacePolygon` calls; the ring between
   them becomes its own face set carrying a designer-picked material; an optional
   `ExtrudeFace` of the ring gives raised or recessed trim.

4. **`ChamferEdgeLoop` (v2.0).** Ledge and trim strips along edge loops. Mechanism:
   `TraceEdgeLoop` (exists) supplies the loop; a new verb replaces each loop edge with a
   flat strip of stated width carrying its own material. Domain restricted to convex
   quad-face loops in v1 of the verb.

5. **`HollowBrush` (v1.0).** A room shell from a solid: block a room as one box, hollow
   it to walls of stated thickness. Mechanism: a pure one-to-many function producing
   wall slabs via per-face inward `Clip`; because it is one-mesh-in, many-meshes-out, it
   lives in a `BrushCompose` family beside `BrushOps`, and the document-level command
   mints the sibling brush entities under one undo step.

6. **`MirrorBrush` and radial array (v2.0).** Symmetric arenas and radial rooms.
   Mechanism: a pure `Mirror(mesh, plane)` verb (reflect positions, reverse windings,
   re-project UVs); array and radial duplication are document-level commands over brush
   instances through `CommandStack`.

7. **`AlignFacePlane` and `FitBrushToGrid` (v2.0).** Modular alignment so corridors and
   rooms meet flush and the per-cell cook welds cleanly. Mechanism: set a face coplanar
   to a picked reference face on another brush (eyedropper interaction); quantize face
   planes to the working grid (`GridSettings` is the single grid source).

8. **`FaceUvHotspotFit` (v1.0).** Trim-sheet and hotspot texture alignment, the largest
   texture-workflow accelerator in brush pipelines. Mechanism: a hotspot atlas (named
   rects with physical sizes) as sidecar data on the `.smat`; a pure function over
   `FaceMaterial` plus `RectFaceFrame` picks the best-fitting hotspot for the face's
   physical dimensions and writes the projection UV scale, offset, and rotation. It is a
   face-material op, not a topology op, so it lives in a `FaceMaterialOps` sibling with
   the same pure-tested discipline, plus a small `.smat` cook extension for the atlas.

9. **`TraversalProbeOverlay` (v1.0).** Answers "can the player make this jump, fit
   through this gap, climb this ledge" while authoring instead of in playtest. Mechanism:
   an editor overlay reading `MovementProfile`, `CharacterController`, and jump data from
   the loaded game module via the existing reflection; pure headless-tested math (jump
   arc from gravity and jump velocity and run speed, clearance boxes, step-height
   gauges) rendered through the consolidated editor line batch; probes placeable on faces
   and edges. Not a `BrushOps` verb, and correctly so: it follows the hardening W2
   discipline (pure math decoupled from the GUI, tested headless). The highest
   empathy-per-effort item in the suite.

10. **`BrushRole` volumes (v1.0).** Triggers, kill volumes, reverb zones, streaming hint
    volumes, and navigation area paint. Mechanism: a role field (data) on the brush
    entity: Solid (today's path), Volume (cooks to a convex physics sensor plus a volume
    component, no render mesh), AreaTag (contributes area classification to the navmesh
    cook). One cook pipeline, behavior selected by data (directive 3). Feeds Track A
    navigation and Track C streaming directly.

---

## 9. Track E: performance and determinism

1. **CI (v1.0, immediate, the first item in this entire roadmap).** A workflow that
   builds, runs ctest (llvmpipe for render-dependent tests), and runs the fitness
   scripts that today nothing executes, on a Linux and Windows matrix. Every gate in
   this document is prose until this exists.

2. **Determinism gates in CI (v1.0).** Serial (`worker_count == 0`) vs parallel
   state-hash comparison over the fixed-tick systems, extended over script-driven
   systems when Track A item 3 lands. Extends the existing fitness ctest family.

3. **Traversal-hitch harness as a CI gate (v1.0).** Track C item 2, wired in.

4. **Frame timing capture and export (v1.0); sampling profiler (v2.0).** v1.0
   serializes `TimingHistory` data per run for regression comparison. v2.0 adds a
   sampling profiler with flame output.

5. **Memory tracking (v1.0 counters per system and asset type, v2.0 tagged
   allocations).**

6. **Chunk-parallel queries (profile-gated, not version-scheduled).** They stay behind
   the roughly 1ms profile gate from CLAUDE.md. Revisit trigger: the profiler shows a
   single system exceeding the gate. Measurement drives this, not the calendar.

7. **GPU profiling integration and frame capture tooling (v3.0).**

---

## 10. Track F: product and shipping

1. **Windows platform bring-up (v1.0).** Build system, platform glue, and the CI matrix
   entry. Explicitly not a new RHI: SDL3 and Vulkan already run on Windows; the work is
   toolchain, filesystem and process details, and packaging. Gate: the full test suite
   and the template game pass on the Windows CI leg.

2. **Packaging (v1.0).** A bundle step producing app plus game module plus cooked
   content (no editor, no cook code) for Linux and Windows, and dev vs shipping build
   configurations (shipping strips `SENCHA_ENABLE_COOK`, the dev console, and asserts).
   Gate: the packaged directory runs standalone on a clean machine of each platform.

3. **Binary cooked scenes (v1.0).** Finish the asset-handle codec behind the existing
   `SceneFieldCodec::IsText()` seam; cooked content flips to binary, authoring stays
   JSON. Gate: a cooked binary scene round-trips and loads identically to its JSON twin.

4. **Incremental cook (v1.0 minimal, v3.0 distributed).** A dependency graph over
   sources so only affected artifacts re-cook; `CookedCacheIndex` is the seed.

5. **Graceful degradation (v1.0).** Missing, malformed, or stale cooked content logs,
   substitutes a placeholder, and never crashes the runtime.

6. **Content versioning (v1.0 stamps plus refuse-with-message, v2.0 upgrade-on-load
   migration).**

7. **Module ABI tier 2 (v1.0).** POD component descriptors plus C-ABI callbacks; the
   engine owns all serializer vtables (hardening W1). A changed serializer interface can
   then never break a shipped module.

8. **External-team documentation (v1.0).** SDK getting-started, component and script
   authoring, cook and packaging guides, versioned with the SDK install.

9. **SDK compatibility policy (v2.0).** A stable module ABI across minor engine
   versions, enforced by the fingerprint fitness test.

---

## 10a. Track G: sessions and replication

Server-authoritative multiplayer, on the idTech and Source posture: the infrastructure
is built for sessions, and games may be single-player. No session constructed means no
networking code in the frame at all. Execution detail is `docs/plans/networking.md`,
which is ratified; this section owns the sequence and the gate.

1. **Headless frame loop (v1.0).** The last unbuilt piece of that document's Section 3
   binding constraints; the other four shipped on Tracks A and C. A headless engine
   cannot tick today — `Engine::Initialize` returns before `FrameDriver` exists when
   there is no window, and phase registration is entirely inside the Vulkan guard.
   Independently valuable: it is the CI simulation-soak vehicle and the dedicated
   host's skeleton. Gate: a headless engine runs fixed ticks with no graphics
   services constructed, and exits clean. **Landed.** The engine ticks headless,
   and as of G7 so does the template game module: its asset stack composes
   without graphics services, and a scene declines the render assets the process
   cannot hold rather than failing to load.

2. **Transport, protocol, session (G1).** `INetTransport` with UDP, loopback, and a
   seeded deterministic simulated transport; two channel classes; pure span decoders
   with cap tables and a fuzz corpus; cookie handshake with compatibility and world
   identity gates; table sync for registration-order ids; `PumpNet` and `FlushNet`
   frame phases; `host`/`connect`/`disconnect`. Gate: an empty session held between
   two processes over loopback UDP, with the codec and channel suites green.
   **Landed**, with one deviation: registration-order ids ride no synced name
   table. Component identity is content-addressed already, and input actions ride
   the dense array both ends compile from the same content — recorded with its
   reasoning in `networking.md`. Crypto is G6; the packet header reserves its
   framing.

3. **Replication core (G2).** Schema annotations and the replicated-component
   manifest fold; type-erased component overwrite; identity maps over
   `PersistentEntityId` and `NetEntityId`; snapshot ring, per-client deltas, acks,
   budgets; client apply and interpolation. Gate: a pawn mirrors between two
   instances, stationary then moving under authority control. **Landed**, gate
   met on screen. Interest scoping is item 6; a snapshot today covers everything
   marked replicated.

4. **Ownership, input, prediction (G4). Track gate.** `NetOwner`; the input channel
   over the tick-stamped action records plus per-tick aim; per-peer pawn spawn;
   input-delay mode end to end. (Session role as composition at `OnRegisterSystems`
   was part of this item and is now closed rather than owed: a session is created by
   console command long after registration, so the role would be Standalone in every
   process that goes on to host. `networking.md` Section 7.2 records what ships
   instead.)
   Prediction and reconciliation follow item 5. **Track gate: two instances on one
   machine, one hosting, each seeing the other's pawn move under
   server-authoritative simulation** — where "seeing" is observed motion, not
   World state or log output. **Gate met** on 2026-08-07, owner-observed.

5. **Possession and spawn recipes (G4a). Added 2026-08-07, ahead of prediction.**
   The first live playtest traced its defects to one missing ownership: what a
   replicated entity is on the receiving machine. The input-source table
   (`InputActionSourceRef` on the pawn, slot zero local, one source per admitted
   peer fed from the command stream) replaces possession-by-marks and carries
   action columns so the authority interprets remote input with the same game
   code as local; the spawn payload gains a recipe identity so the receiver
   instantiates the full local shape — derived columns included — instead of
   each game hand-rolling adoption. Interim form of the prefab encoding the
   protocol reserves for Track D item 1; **superseded 2026-08-30** by
   `NetSpawnPrefab`, which carries the prefab's `AssetId` and lets the receiver
   instantiate it (see docs/plans/pawn-prefab-roadmap.md). Gate: a client jumps, and replicated
   motion is asserted at the extraction boundary. **Landed.** Motion is asserted
   through the components and derivation extraction queries match — a device-backed
   `Extract` call is out of reach of a headless suite — and the jump path is
   asserted through the action columns that carry it. Two live defects this phase
   found and closed: a standing input backlog one redundancy window deep, and
   local-only fields arriving zeroed on a snapshot-spawned entity.

6. **Zone interest (G3). Landed 2026-08-13.** Multi-source demand, per-peer zone
   grant/ack/revoke, per-peer interest, and the flow-control invariant: an
   authority holds the union of every player's neighbourhood, offers each peer
   only its own, and says nothing about a room a peer has not confirmed it holds
   — with anything leaving a peer's scope destroyed for that peer rather than
   left standing. Gate: two players cross an eight-room chain in opposite
   directions, checked at every step, and neither is ever missing what is in the
   room they are in; run live across two processes on a generated three-room
   world. *Desync mismatches are not asserted — desync hashing is G5 — so the
   gate is the zero-missed-handoff half of what the line originally asked for.*

   Two things it found. A `ResidentZoneCap` sized for one focus let the world
   lose track of where a second player was, because the cap evicted the room a
   held-back crossing was waiting on; a room a source is part way into is now
   immune the way its origin already was. And scope control has to apply only to
   zones a manifest names, or a map loaded whole is withheld from every peer
   forever.

   Not built, with reasons recorded in `networking.md`: zone baselines against
   authored state (no content anywhere is both authored and replicated, so there
   is nothing to measure and real bit-agreement risk to take on), and
   applier-side enforcement (needs the zone on the wire per entity and buys
   nothing against an honest authority — folded into G6).

7. **Session semantics (G5). Substantially landed.** `CVarFlags::Replicated` and
   enforced `Cheat` gating, cvar sync, and the stats surface shipped earlier;
   desync hashing landed 2026-08-13 (`net.desync_interval`, developer and off by
   default). Load-bearing rather than hygienic: the console ships in every build
   (see Recorded decisions), so this is the shipping gate on what a player's own
   console can reach in a session. Cue replication is recorded as having no
   consumer — there is no cue system in the tree to carry.

8. **Hardening (G6).** libsodium AEAD and the auth-token seam; rate budgets and
   strikes; malformed-traffic soak in both directions, including a hostile authority
   against a live client; interest-leak audit.

9. **Dedicated host and tooling (G7). Substantially landed 2026-08-11.** A
   dedicated host runs the template game headless, hosts, and serves pawns to
   joining clients with no local player of its own; `scripts/package_bundle.sh`
   produces server and client bundles; Kyusu's `playserver` launches the pair;
   and a two-process test runs the shipping binary as both ends over loopback.
   Still owed: the scripted traversal soak with zero-missed-tick assertions
   (rides Track C's script machinery and CI), and Windows packaging (Track F).

10. **Prediction (G-P). Split out 2026-08-08.** P1, the shared tick, has landed:
   the authority publishes its simulation tick and a client names its own clock in
   those terms, which is what lets a command ask for a tick and a prediction be
   compared against one. P2 is local prediction with rollback and replay of the
   owned pawn; P3 is error smoothing and prediction diagnostics.

Version placement for G1 onward is the open question in `networking.md` Section 14:
the recommendation is item 1 into v1.0 now with the rest gated as its own arc.

---

## 11. Recorded decisions and deferrals

The repo's deferral pattern: every deferral records the concrete trigger that revives it.

- **Scripting: in v1.0, by owner decision (2026-07-02).** This supersedes the earlier
  no-VM stance. The tension with directive 3 (a VM is a second behavior-entry channel
  beside the data path) is real and is contained structurally: the script API exposes
  only existing seams (Track A item 3), a fitness test enforces that surface, and
  requests expressible as data vocabulary still land as data. Scripts are for entity
  behavior and content glue; native modules remain the home of systems-heavy code.
- **Second RHI and further platforms: single Vulkan backend through v2.0, Windows and
  Linux via that backend.** The render-domain vs `graphics/vulkan` split already
  isolates the backend, so the option stays cheap without building a speculative
  abstraction now (directive 4). Revisit trigger: the first shipping target (console or
  platform deal) that cannot run this backend. Sub-item that may pull in earlier: a
  headless or null-render build if llvmpipe proves insufficient for CI.
- **macOS: out of scope.** Trigger: a shipping target that requires it (implies the
  second-RHI trigger via a Metal path or a translation layer decision).
- **`IZonePopulationStrategy`: not until a second population policy exists.**
  `WorldPartitionRuntime` ships with one concrete policy.
- **`IPoseModifier`: not until the second modifier exists.** The pose pass plus one
  procedural modifier earn the seam.
- **GI: v2.0 baked.** Trigger to accelerate: the 3rd-person target's look development
  demands bounce light.
- **Cinematics: v2.0.** Trigger: the first authored scene that cannot be expressed as
  gameplay.
- **Game-module hot reload: v2.0.** Trigger already recorded ("gameplay-iteration pain
  on a real title"); script hot reload covers most v1.0 iteration.
- **Spatial queries build on `PhysicsQueries`, not a second broadphase
  (2026-08-01).** The `QuadTree` and `Grid2d` headers the action-adventure spec
  listed as foundation for its spatial query layer were never included by
  anything and have been deleted. Jolt already answers ray, sweep, and overlap
  per registry, so the remaining work in that layer is the zone-aware contract
  over it -- cross-zone stitching, layers and masks, richer hit records. Revive
  trigger for a standalone spatial index: a query consumer that must not depend
  on physics bodies, such as a pure-authoring or non-collidable overlay index.
- **Chunk-parallel queries: profile-gated** (Track E item 6), never speculative.
- **Participation tiers: earned per tier**, never adopted wholesale from the candidate
  list in the streaming spec.
- **Widget toolkit: no longer deferred, and no longer ours to write.** The bound-primitive
  HUD and the "defer a widget toolkit" posture are both retired: RmlUi supplies layout and
  controls, and the earned work is the boundary around it (Track A item 9).

---

## 12. Relationship to other plan documents

This roadmap owns versions, gates, and sequencing. Execution detail stays in the
specialist docs. Single source of truth is structural: if a specialist doc and this one
disagree on version or priority, this one wins; if they disagree on mechanism detail,
the specialist doc wins.

| Doc | Relationship |
| --- | --- |
| `docs/action-adventure-core-runtime.md` | Execution spec for Track C; its stages map to Track C items as listed. |
| `docs/gameplay/abilitykit.md` | Execution spec for Track A items 1, 4, and 7. |
| `docs/architecture/hardening-and-consolidation.md` | Execution spec for Track D item 11 and Track F item 7. |
| `docs/plans/sencha-level-editor/*` | Shipped-branch record plus execution detail for the editor substrate Track D builds on. |
| `docs/assets/pipeline.md` | Execution record and deferral register for the asset pipeline items in Track F. |
| `docs/ui/architecture.md` | Execution spec for Track A item 9: the authored UI boundary, capability profile, colour contract, and render/input placement. |
| `docs/core-systems-map.md` | Reader's map of the current tree; not a plan. |
| `docs/plans/navigation-core.md` | Execution spec for Track A items 5 and 6: the navigation cook product, runtime queries and links, runtime tile rebuild, and the cross-zone seam. |
| `docs/plans/world-partition/11-zone-runtime-model.md`, `12-spatial-compilation.md` | The world graph contracts: runtime residency, crossing, authoring, cook, and validation. Canonical for Track C item 3. |
| `docs/plans/runtime-stable-identity.md` | The persistent entity identity scheme and in-session zone state memory. The identity substrate Track A item 8, Track C item 5, Track D item 1, and Track G all join on. |
| `docs/plans/networking.md` | Ratified execution spec for Track G: session model, module layout, protocol, replication, interest, and security posture. |
| `docs/plans/world-partition-authoring.md` | Historical design that produced the above. Superseded; portals and regions in it no longer exist. |

---

## 13. Sequencing rationale

CI comes first in absolute terms: it gates nothing functionally and everything
procedurally, it is entirely absent, and every determinism and fitness claim in this
document is unenforced prose until it exists.

The critical path to v1.0 runs through skinned rendering, because it blocks the
animation runtime, which blocks both the 3rd-person target and the AbilityKit montage
sink. Input action mapping lands early because it blocks AbilityKit intents, which block
the AI substrate. The scripting runtime lands early enough to be load-bearing in the
v1.0 gate. Everything else orders by the edges below.

Dependency edges:

- CI blocks the determinism gates, the traversal harness as a gate, and honest fitness
  enforcement.
- Skinned mesh rendering blocks the animation runtime, which blocks `IMontageSink`
  wiring, which blocks combat feel, which blocks the 3rd-person target.
- Input action mapping blocks AbilityKit intents, which block the AI substrate (one
  shared intent path).
- The level cook's collision output (exists) blocks the navmesh cook, which blocks
  navigation, which blocks AI movement.
- Partition metadata blocks participation tiers, which block stateful detach, which
  blocks the save system.
- Stateful detach also blocks the world-state half of the v1.0 gate.
- Prefab assets block the placement palette, which blocks the designer authoring loop.
- The transparency pass and Phase 1 particles have both shipped. Particles draw after
  every blended mesh, so a particle behind glass draws over it until the two blended
  streams are merged.
- The transition model blocks cinematics (v2.0).
- `ContentRiskRecord`s (runtime) block the editor validation dashboard (records first,
  UI second).
- The binary handle codec blocks binary cooked scenes, which block packaging at
  shippable size.
- The scripting runtime blocks the script-driven behavior clause of the v1.0 gate.

---

## 14. Rules for this document

- No em dashes, here or in anything this document causes to be written.
- Mechanism names, never intents or genre words, in any identifier this document
  proposes. The target games appear in prose only.
- Every item names the seam or code it builds on; an item that cannot is a design task
  and says so.
- Every gate is an objective, demonstrable condition.
- Every deferral records its revisit trigger.
- When a stance term becomes code, delete its Section 3 row.
- When a gate is met, mark the item shipped with the date. Do not delete it; this
  document is also the record.
