# Sencha Documentation

Sencha is a C++20 3D game engine built on an Entity Component System (ECS),
aimed at action/adventure games — specifically 3D Metroidvanias, survival
horror, and soulslikes. The architecture favors explicit systems, explicit
ownership, and a flat domain tree: dependencies are traced by hand, ownership is
visible at construction, and backends (Vulkan, SDL3) live behind opt-in
interfaces rather than leaking upward through the engine.

This directory is meant to be useful to both humans and AI agents working in the
repo. Start with the current architecture notes, then use the decision records
when you need the "why" behind a rule.

## Repository Layout

```
app/        Minimal application target.
docs/       Architecture notes, subsystem guides, and decision records.
engine/     Shared engine library: core, math, ecs, world, zone, render, graphics,
            audio, input, anim, assets, jobs, time, runtime, platform, debug.
example/    Small executable examples.
test/       GoogleTest-based engine tests.
```

## Roadmap and Plans

- `docs/plans/engine-roadmap.md` is the standing master roadmap: the v1.0
  through v3.0 version arc, gates, tracks, and sequencing for the whole
  engine. It owns versions and priorities; the specialist docs below own
  execution detail. It supersedes the former `real-engine-roadmap.md`.
- `docs/action-adventure-core-runtime.md` is the execution spec for the
  streaming and traversal track (roadmap Track C).
- `docs/gameplay/abilitykit.md` is the execution spec for the gameplay
  framework items in roadmap Track A.
- `docs/architecture/hardening-and-consolidation.md` is the execution spec
  for the editor hardening and module ABI items (roadmap Tracks D and F).
- `docs/plans/sencha-level-editor/` is the shipped-branch record and the
  execution detail for the editor substrate roadmap Track D builds on.

## Editor Docs

- `editor/ARCHITECTURE.md` maps the Kyusu editor as it exists: one
  application of workspaces over the shared `editor_common` shell.
- `docs/editor/interaction-grammar.md` is the design of record for how Kyusu
  is operated (instruments, depth, actions, properties, motion) and how the
  code keeps that grammar replaceable.
- `docs/editor/level-design.md` applies it to the Level Design workspace.
- `docs/editor/particle-workspace.md` is the particle workspace (Hoshi): emitter
  editing, curves over life and the preview on the real runtime;
  `docs/editor/curve-editing.md` is the shared key-curve math and lanes, and
  `docs/editor/boxes-and-arrows.md` the shared map of boxes joined by arrows.
- `docs/editor/kairo-workspace.md` is the workspace for logic graphs (Kairo).

## Code Checks

- `docs/code-checks.md` covers the layering, complexity, special-case and
  function catalogue checks: what each catches, how to run it, and how the
  catalogue was proved against duplicates found by hand.

## Core Architecture Map

- `docs/core-systems-map.md` is the first broad map of the engine: core
  systems, ownership, dependency directions, frame flow, and constraints.

## World Partition Docs

- `docs/zone/links.md` covers world links: the aperture component, the frame
  convention, the geometry kernel, the cook and its validation rules, and the
  per-frame resolution consumers read.

## Renderer Docs

`docs/renderer/` is the reference for the render layer as it exists in the
tree: `render/`, `graphics/vulkan/`, `profiling/`, and `engine/shaders/`.

- `docs/renderer/readme.md` is the index and the fast-orientation table.
- `docs/renderer/architecture.md` and `frame.md` cover topology, ownership,
  dependency graphs, and the frame from extraction to present.
- `docs/renderer/vulkan-backend.md` covers the Vulkan setup: bootstrap policy,
  device floor, memory, descriptors, caches, scratch, and barriers.
- `docs/renderer/depth.md` covers the depth convention and what it resolves.
- `docs/renderer/lighting.md`, `shadows.md`, and `baked-lighting.md` cover the
  shading model, shadow residency, and the baked products.
- `docs/renderer/constraints.md` is the limits, invariants, and traps list;
  `extending.md` is the recipe book; `open-work.md` tracks the gaps.
- `docs/renderer/particles.md` covers particle extraction and culling, the
  facing modes, the billboard pass, the instance budget and the
  transparency-ordering limitation.

## Particle Docs

- `docs/particles/runtime.md` is the particle runtime: ownership, the clock and
  its clamp, the level of detail (pausing what cannot be seen, far emission),
  wind and turbulence, cosmetic collision with its ray budget and contact
  effects, block storage and its complexity, limits, and hot reload.

## ECS Docs

The ECS docs describe the implementation currently in the tree:

- `docs/ecs/overview.md` is the first read for entities, archetypes, chunks,
  queries, resources, systems, and registration.
- `docs/ecs/queries.md` is the cookbook for `Read<T>`, `Write<T>`, `With<T>`,
  `Without<T>`, `Changed<T>`, entity access, and change detection.
- `docs/ecs/command-buffers.md` explains deferred structural mutation and flush
  semantics.
- `docs/ecs/component-traits.md` explains lifecycle hooks and when to avoid
  them.
- `docs/ecs/parallelization.md` describes the landed job/async lanes, current
  runtime knobs, and the deferred chunk-query design.
- `docs/ecs/MigrationPlan.md` is now a migration record: what replaced the old
  sparse-set ECS, what remains for compatibility, and where to look in code.
- `docs/ecs/decisions.md` is the historical decision log and benchmark record.

For new ECS code, prefer the overview and cookbooks. Use the migration and
decision records when you are changing core storage, scheduling, or lifecycle
behavior.

## Network Docs

- `docs/architecture/lasting-facts.md` says how other machines learn what is so
  until it changes: what content holds, and how far each logic graph has got.

## Asset Docs

- `docs/assets/pipeline.md` is the working plan for the asset pipeline: the
  current-state inventory, the decisions deferred from the parallelization
  work, and the staged rollout for async asset streaming.

## Audio Docs

- `docs/audio/runtime.md` says how sounds play today: voices, buses, clips and scene sources.
- `docs/audio/acoustic-bake.md` says how a zone's rooms, doorways and walls are worked out for sound.
- `docs/audio/acoustic-query.md` says how sound gets from one place to another, round corners and through walls.
- `docs/audio/doors-and-curtains.md` says how to have a door muffle what is behind it.
- `docs/audio/acoustic-volumes.md` says how a designer overrules how a place rings and what muffles it.
- `docs/audio/footsteps-and-impacts.md` says how to give steps, landings and impacts a sound for each surface.
- `docs/audio/captions-and-dialogue.md` is the working plan for subtitles,
  closed captions, semantic audio cues, and dialogue-line routing.

## Gameplay Docs

- `docs/gameplay/abilitykit.md` is the working plan for **AbilityKit**, Sencha's
  data-driven gameplay framework: tags, attributes, effects, and abilities as POD
  components + data + uniform systems — no per-entity behavior object, tags for
  mutual exclusion, events as data. Public entry point:
  `engine/include/abilities/AbilityKit.h`.
- Gameplay features live as flat peer directories under `engine/`
  (`gameplay_tags/`, `attributes/`, `effects/`, `abilities/`, `camera/`,
  `movement/`), one system per file, each owning its `Register*` functions.
- `docs/gameplay/movement.md` documents the character movement runtime as it
  exists in the tree — facts vs. modes vs. the composed motor request, the
  locomotion mode registry, authored movement profiles — and the recipes for
  extending it with new modes, actions, coefficients, and detection systems.
- `docs/gameplay/animation.md` documents the animation runtime as it exists in
  the tree: facts, requests, selectors, behaviors and slot maps; the content
  types and how their names are declared; tiers and footprints; how content
  time agrees across machines; and the decision log, traces and risk measures.
- `docs/gameplay/game-module.md` is the contract a game module is written
  against: the hook sequence `Engine::Run` calls, what `RuntimeContent` and
  `LoadedLevel` own, the things the engine will not decide for a game, and the
  five starter templates under `templates/`.
- `docs/gameplay/launch.md` is how a game process is started: the descriptor beside
  a shipped game, the flags every game takes, what the development host adds, and
  which of the launch and the game decides what.
- `docs/gameplay/relocation.md` is the one operation that moves an entity
  discontinuously through a rigid mapping: the per-component relocation rules,
  `RelocationSerial`, the frame's relocation record, and how transform history
  draws a crossing.
- `docs/gameplay/camera.md` is the engine's camera vocabulary, its shake and
  field-of-view presentation effects, and the three template camera policies as
  worked examples of why the rest is game code.
- `docs/gameplay/particles.md` is the `particle.effect` data subtype and the
  `vfx.emit` verb that plays one, from a cue or any authored binding.
- `docs/gameplay/pause.md` is the application shell: the engine-owned `ui.*`
  action vocabulary, Back routing with pause as the fallback, what a pause does
  to input, the pointer and the simulation clock, and how a game changes the
  menu without writing any of it.
- `docs/gameplay/options.md` is the options menu: the catalog of settings and their
  sections, and how a document lays them out as tabs, pages or headings.

## Requirements

- CMake 3.21+ (3.23+ to use the presets below)
- C++20 compiler
- Ninja (used by the presets)
- SDL3 (via `find_package(SDL3 REQUIRED CONFIG)`)
- Vulkan SDK (required — the engine does not currently build without it)

Optional: `SENCHA_ENABLE_HOT_RELOAD` (glslang), `SENCHA_ENABLE_DEBUG_UI` (ImGui).

## Build

Presets are the canonical workflow (see [building.md](building.md) for the full
list and a from-scratch / dirty-tree recovery guide):

```sh
cmake --preset dev
cmake --build --preset dev --parallel
ctest --preset dev
```

Without presets (CMake < 3.23):

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

> Building needs the Vulkan SDK; running does not need Vulkan until graphics start.
> `app --headless` is the dedicated-server shape and starts none. See
> [building.md](building.md#headless).

## Examples

The `example/` directory holds small executables that exercise the engine.
`CubeDemo` is the main graphical sample (requires Vulkan); the rest —
`AudioTest`, `EcsBenchmark`, `JobSystemBenchmark`, and
`TransformHierarchyStressTest` — are non-graphical.

After building, run the CubeDemo:

```sh
./build/example/CubeDemo/CubeDemo
```

## Design Notes

- Services are named members owned directly by the `Engine` (grouped into
  `PlatformServices` / `GraphicsServices` where they share a backend) — no
  service locator, no global singletons.
- Systems declare dependencies through construction, not through runtime lookup.
- Backends live behind interfaces rather than leaking upward through the engine.
- Load-time formats compile into runtime tables before hot-path use.
- ECS component data lives in archetype chunks. Structural changes are explicit
  and either direct outside query scope or deferred through `CommandBuffer`.
- Cross-frame work uses `AsyncTaskQueue`; in-frame fork/join work uses
  `JobSystem`.

That makes setup slightly more explicit but keeps ownership, dependency direction, and update order easy to inspect.
