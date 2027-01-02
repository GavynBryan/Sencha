# Sencha Asset Pipeline: Plan

Status: **working plan** (branch `asset-pipelines`, started 2026-06-11). This is
the document where the decisions deferred from `docs/ecs/parallelization.md`
land. Decisions below are tagged:

- **Settled** — inherited from landed work or already proven in the tree.
- **Proposed** — a concrete recommendation, written to be disagreed with.
- **Open** — genuinely undecided; needs a product call before any code.

The product frame, restated from the parallelization doc because it grades
everything here: Sencha targets Metroidvania/Zelda-likes, survival horror, and
tentatively open world. Room-sized zones, 2–4 live, streamed with constant
backtracking churn. The asset pipeline's flagship job is therefore **feeding
`AsyncZoneLoader` without hitching the frame** — not maximizing cold-load
throughput, not editor asset databases. Everything else is in service of that,
plus the standing engine values: legible to humans, extensible without
ceremony, and a developer experience that does not fight the game team.

---

## What exists today (inventory, 2026-06-11)

The asset layer is real but narrow. An honest map:

| Piece | State |
|-------|-------|
| `AssetRef` (`core/assets/AssetRef.h`) | Type tag + `asset://` path string. Path **is** the identity ("until AssetId is introduced", per its own comment). |
| `AssetRegistry` | Path → `AssetRecord` map. `ScanAssetsDirectory` walks a root by extension (`.smesh`, `.smat`, `.stex`, `.smap`). `ContentHash` and `Version` fields exist but nothing computes them. |
| `AssetCache<TDerived, THandle, TEntry>` | CRTP base: generational slots, path dedup, refcounts, `LifetimeHandle` RAII. **Single-threaded by contract** — no locks, owner-thread-only. |
| `AssetSystem` | The front door. Covers StaticMesh (File + Procedural) and Material (**Procedural only** — `.smat` file loading is an error stub, as are Generated and Embedded for both types). |
| `StaticMeshCache` | Decode and GPU upload are **coupled**: `CreateFromData` uploads via `VulkanBufferService` inline, main thread. |
| `TextureCache` (`graphics/vulkan`) | Exists, works, has `CreateFromImage` — but is **not wired** into `AssetSystem` or `RuntimeAssets`. `AssetType::Texture`/`.stex` are recognized by the scanner and then go nowhere. |
| `ImageLoader` | stb_image → RGBA8/RGBA8_SRGB CPU `Image`. Free function, no ambient state — already async-lane-safe. |
| `Material` | CPU descriptor; references its texture as a raw `BaseColorTextureIndex` (`UINT32_MAX` = none), not an `AssetRef` or `TextureHandle`. |
| `AudioClipCache` / `AudioClipLoader` | Parallel universe: own handle type, own loader, not registered with `AssetSystem`. `AssetType::Audio` exists in the enum only. |
| Shaders (`VulkanShaderCache`) | Own pipeline with dev-only hot reload (glslang behind `SENCHA_ENABLE_HOT_RELOAD`). Deliberately outside the asset registry. |
| Scenes | JSON via `SceneSerializer`; `SceneSerializationContext` resolves `AssetRef`s through `AssetSystem` — which **acquires from caches**, hence main-thread-only, hence the `finalize` callback on `AsyncZoneLoader::BeginLoad`. |
| Lifetime | Component traits retain/release through World resources (at the time, one bridge resource per component; now the World's `AssetStoreTable`); refcount-zero frees immediately; runtime Vulkan destruction goes through the deletion queue. |
| First consumer | CubeDemo loads its zone async but **pre-registers procedural assets on the main thread before submitting** — the exact gap this plan closes. |

## The inherited ledger

What `docs/ecs/parallelization.md` decided *about* assets and deferred *to*
this plan. These are constraints, not options:

1. **Work/commit split.** Async work stages read + decode to CPU-side staging
   data and touch no ambient state; commits insert into caches and do GPU
   uploads on the main thread at the drain point. Caches and Vulkan services
   stay single-threaded in v1.
2. **Budget-metered commits.** The drain budget (`AsyncCommitBudgetMs`, 2 ms
   default) cannot split a commit. Large asset payloads must be shaped as
   **multiple chunked tasks** so the budget can meter between them.
3. **Main-thread upload is v1; a transfer queue is a profile-gated later.**
   Decode is the expensive part; upload is the cheap remainder.
4. **Handles resolve on the owner thread.** Build callbacks capture handles by
   value; cache acquisition lives in `finalize`/commit.
5. **Unload follows the deletion queue**, and the expected unload-side design
   is `DetachZone` + sole-ownership handoff to an async task (when a save
   system exists).
6. **No genre-profile blobs.** Genre enters as default values on shape-neutral
   mechanism, never as named strategies.

## Goals

- A zone load streams **all** of its assets — meshes, textures, materials —
  through the async lane with zero missed fixed ticks. This is the gate that
  Stage B of the jobs plan defined and could not yet test honestly.
- One coherent front door: every asset type a scene can reference resolves
  through the same identity, registry, and load path. No more parallel
  universes per type.
- Adding an asset type is a bounded, documented exercise (the `AssetCache`
  CRTP already proves the cache half; the load half needs the same treatment).
- Dev-loop UX: edit a source file, see it in the running game without a
  restart (dev builds), without hand-maintaining manifests.

## Non-goals

- **No editor asset database.** No import GUIs, no thumbnail caches, no
  dependency graphs beyond what scene → asset references require.
- **No streaming virtual texturing / LOD systems.** Room-scale art does not
  need them; nothing below forecloses them.
- **No general dependency-graph build system.** Cook steps are per-asset-type
  functions, not a DAG engine.
- **No thread-safe caches.** Publish-by-handoff is the engine's concurrency
  model; we keep it. A lock in `AssetCache` is a design smell here.

---

## Decisions

### A. Asset identity — the id travels with the asset

**Accepted 2026-10-07, superseding the June design** (below, kept as history).

An asset's identity is a 64-bit `AssetId` carried by the asset itself, and a
reference names the id first and the path second.

- **Where an id lives.** Our own documents (`.smat`, `.sscene`, `.sdata`,
  `.sworld`, `.sanimscenario`) carry an `"id"` member at their root. Every
  other asset (`.png`, `.blend`, `.glb`, `.ttf`, `.rml`, a cooked `.smesh` ...)
  keeps its id in its `.meta` sidecar, the file that already holds import
  settings. What is not an asset -- a stylesheet a document imports, a licence
  -- has no id: an asset is a kind the runtime loads, a source an importer
  cooks, or one of the documents above (`IsAssetFile`).
- **How an id is born.** Once, from the path the asset first appears at:
  `AssetIdOfPath` (XXH64 of the path, nonzero). Two branches adding the same
  file mint the same id, and a file whose id was never written down still has
  one — the hash of where it is — so content written before ids loads
  unchanged. A part of a file (`hero.blend#anim:Walk`) is `AssetIdOfPart` of
  the file's id and the part's name, so it follows the file.
- **How a reference is written.** `AssetRefCodec`: `{"id": "<16 hex>",
  "path": "asset://..."}`. The id decides; the path is what people read and
  the fallback when the id is unknown. A bare `"asset://..."` string is still a
  reference — hand-written content and C++ code name assets that way, and they
  resolve by path — and an editor writes the id form when it saves.
- **How it resolves.** Id first, path second (`AssetSystem::ResolveRefPath`).
  The registry learns ids from the content manifest, which records every id an
  asset states.
- **What a move costs.** Nothing outside the moved file and its sidecar.
  References keep their id; their path hints go stale and an editor refreshes
  them when it next saves the referring document.
- **Who keeps it honest.** Kyusu, when it opens a project, before it scans
  (`project/AssetAdoption`): a file stating no id is given its path's; of files
  stating one id, the one born with it -- the id is its path's -- keeps it,
  else the earliest modified, and each other is a copy and is given its own; a
  sidecar left behind by a move outside Kyusu goes back beside the one file of
  its name that states nothing. An id is written as one line inserted after the
  opening brace, so nothing a person wrote moves. A sidecar it cannot pair is a
  problem, not a silent fallback.
- **What it replaces.** The central `asset_ids.json` (`AssetIdMap`), whose
  ids lived beside the content rather than in it, guessed renames from content
  hashes, existed only for assets a cooked scene named, and was committed only
  for CubeDemo; and the cook's `StampAssetRefIds`, which authored references
  no longer need.
- **Moving a file in Kyusu** (`project/ProjectFileSteps`). Moving, copying
  and trashing a project file are steps in the one journal, so Ctrl+Z puts the
  file and every byte the step wrote back. A move takes the file's sidecar,
  states the id where the file was if it stated none, and rewrites every
  document that names the old path to name the id and the new path, comments
  and all else as written; a part (`#anim:Walk`) and a scene's cooked form
  (`.smap`) follow their file. A copy is a new asset with its new path's id.
  Trash is `<root>/.trash/<step>/`, a hidden folder no cook, import or watcher
  enters. A document open in a moved file follows it, its unsaved changes and
  its undo steps with it (`DocumentSource::FileMoved`, `DocumentSourceSet::
  Rekey`), and so does a world's per-user state beside it. A file an editor
  holds is not trashed (`DocumentSource::HoldsFile`). The registry still
  answers a path an asset left by the id it went by (`AssetRegistry::
  Unregister`), so what an open level read before a move keeps resolving, and
  its save names the asset where it is now; it takes the step's rewrite of
  its own file as read. A material or data document writes back the names it
  read, so a file one of them names is not moved while it is open
  (`DocumentSource::KeepsNamesAsRead`). Materials' and Data's own rename,
  duplicate and delete are these steps. A file imported from outside is a
  copy too: it states its new path's id, never one it came with. The asset stack follows each step as a fresh mount would
  have found the files (`MountProjectFileChange`): a file gone loses its record
  and its cooked index entry (`ForgetImportedSource`), and the files only that
  entry named; a file appeared is registered, and imported when
  an importer claims it.
- **The known limit.** An asset named by C++ code resolves by path; moving it
  needs the code changed.
- **What is not a reference.** A world document's zone scenes, named by paths
  relative to the world: the world creates, names and saves them as its own
  parts, and they move with it; Kyusu refuses to move or trash one alone, and
  renames a world only in its own folder. And a cooked artifact's paths to its siblings
  (a mesh's skeleton, a clip's skeleton, a UI package's resources): the cook
  writes them afresh from the source every time, so they are never stale.

Built in stages on the Kyusu branch: I1 the reference type and codec
(`AssetRef::Id`, `AssetRefCodec`, `AssetIdOfPath`/`AssetIdOfPart`); I2 ids on
assets and in the scans and cooked index; I3 every reference writer and reader
on the codec; I4 Kyusu's adoption pass and a reference index keyed by id; I5
every project's files stating their ids (references inside them stay bare
paths until an editor saves them) and the central map deleted.

#### The June design (superseded)

**Proposed; revised after product input (2026-06-11).**

`AssetRef.Path` stays the primary identity. The repo already serializes paths
in scenes, dedups caches by path, and keys the registry by path; the cost of
GUIDs (an indirection table, an authoring story for generating and never
colliding them, migration of every scene file) buys rename-safety we do not
need until an editor exists that renames things.

What we take now, because it is cheap and the fields already exist:
`ScanAssetsDirectory` computes `ContentHash` (xxhash-style, over file bytes)
and fills `Version`. That gives cooked-data invalidation (Decision B) and
hot-reload change detection (Decision H) one shared mechanism, and it makes
`RegisterOrVerify` mean something.

**Revision (2026-06-11):** the revisit trigger is already live — editor
Phase 1 is in development on a separate branch, and an editor that renames or
moves assets is no longer hypothetical. The `AssetId` groundwork therefore
moves from "deferred" to **scheduled in Stage 4**, while the scene corpus is
still one demo file: the cook step assigns stable ids and stamps them into
cooked scenes and manifests; paths remain the human-facing alias and the
dev-build fallback resolver. The id scheme must be coordinated with the
editor branch before Stage 4 starts — two branches inventing identity
independently is the one way this gets expensive.

Coordination check (read `editor-phase-1` directly, 2026-06-11): the editor
has **no identity scheme of its own** — it reuses the engine's scene JSON
wholesale (`SaveSceneJson`/`LoadSceneJson` on its own document `Registry`),
adds one editor-only component serializer (`BrushComponent`, FourCC `BRSH`),
and lists asset browser / material assignment / prefabs as explicit Phase 1
non-goals. So `AssetId` design is currently unconstrained, and the contact
surface is exactly one thing: the **authored scene JSON format**, which the
editor writes and the cook step (Decision B) consumes. Whatever Stage 4 does
to scene refs must keep the editor's save → load round trip intact, including
editor-only component chunks it knows nothing about. Two forward notes: the
editor branch forked from the `ecs-overhaul` merge and predates the jobs
work, so it will rebase over this plan's changes, not vice versa; and brush
geometry compiled to meshes registers as `File` like any other cooked
artifact, with its level ownership recorded by the cooked index that drives
the prune pass.

### B. Import boundary — runtime formats in the repo, import-on-demand in dev

**Proposed**, with an **Open** sub-question.

Three candidate shapes:

1. **Offline importer tool** (gltf/png/wav → `.smesh`/`.stex`/… committed to
   the assets dir). Maximum shipping hygiene, worst dev loop — every art
   change is a tool invocation the developer must remember.
2. **Runtime import of source formats** (engine loads gltf directly, forever).
   Best first-contact UX, but it drags assimp-class dependencies into the
   runtime, makes load cost author-format-dependent, and violates the existing
   design note "load-time formats compile into runtime tables before hot-path
   use."
3. **Import-on-demand with a cooked cache**: dev builds resolve an asset by
   checking a `.cooked/` cache keyed by source `ContentHash`; on miss or stale,
   they run the per-type import function and write the cooked artifact.
   Shipping builds load only cooked artifacts. The importer is engine-side
   code but compiled into dev/tool targets only (the `SENCHA_ENABLE_HOT_RELOAD`
   precedent — glslang never ships).

Take 3. It is the one that satisfies "UX that doesn't fight the developers"
and "runtime loads runtime formats" simultaneously, and the per-type import
functions are exactly the code an offline cook tool would call anyway — so
option 1's batch tool falls out for free later (`sencha-cook <assets-root>`),
rather than being the thing the dev loop is built on.

Source formats (**Settled**, product input 2026-06-11): mesh sources are
**glTF 2.0 and `.blend`**; the runtime format remains our own `.smesh` (the
format, loader, and serializer already exist — import means glTF →
`StaticMeshData` → `StaticMeshSerializer::WriteToFile`). `.blend` is handled
by shelling out to headless Blender (`blender --background` + export script)
to produce glTF, so **everything funnels through one glTF import path**.
Blender is a dev-machine dependency of the cook step only — same never-ships
rule as glslang. Textures are PNG, audio WAV/OGG. The glTF parser choice is
an implementation detail, not a product call: cgltf (single-header, stb
precedent) is the proposed pick.

One consequence worth stating now: a single glTF/.blend source can yield
**multiple cooked artifacts** (several meshes; later skeletons and clips, see
Decision J). The cooked-cache keying is therefore source-hash → *set of
outputs*, not one-to-one, from day one.

#### The glTF import contract (current)

What `ImportGltfScene` and `GltfMeshImporter` (`assets/cook/MeshCook.h`)
guarantee today. The stage notes below record how it got here; where they
disagree, this is the contract.

- **Sources.** A `.glb`, or a `.gltf` whose buffers are data: URIs or files
  named relative to it (the usual `.gltf` + `.bin`, or one `.bin` per
  purpose). Buffer files are read through the driver's source reader and
  recorded as the source's additional inputs, so editing a `.bin` recooks
  the `.gltf` that names it. An absolute or scheme URI, a missing file, or a
  file shorter than the buffer it backs is a located error. Image URIs are
  never read: materials are authored `.smat`, textures `.png`.
- **Engine frame.** glTF faces +Z and the engine faces -Z. The importer
  turns everything by one half turn about +Y (`assets/cook/GltfFrame.h`),
  through its geometry bake and its skeleton fold and nowhere else. Cooked
  data is in the engine frame, and nothing downstream knows a source was
  glTF. Kyusu's `.glb` exporter writes the inverse turn on its node, so a
  round trip is exact.
- **Placement.** The cook imports what the scene places, node by node in
  glTF order. A static mesh is baked through its node's world transform
  (parents included; a mirroring transform flips winding and tangent
  handedness with it). Two nodes placing one mesh are two artifacts. A mesh
  no node places is an error.
- **Skeleton model space.** A skin's inverse binds and skinned vertices are
  in scene space, which includes every non-joint node above the root joints
  (an exported armature object, for one). The cook folds those nodes into
  the root joints' bind transforms, so at rest every palette entry is the
  identity (`anim/Skeleton.h`). In clips, a static chain composes key by
  key; an animated one is resampled at the union of every contributing key
  time, and a root the source never keyed gets tracks of its own, so
  object-level motion arrives as root-joint motion. Located errors: a
  non-uniform, sheared or mirrored chain; a non-joint node between joints;
  inverse binds that disagree with the rest pose ("Apply Pose as Rest Pose").
  Every joint has a name and no two share one: a joint's name is its stable
  key, what a bone mask names it by, so the skeleton format needs no second
  identity; an unnamed or shared name is a located error.
- **One model per skeleton.** Everything a skeleton draws is one
  `.skmesh`: every mesh placed with its skin, and every mesh parented beneath
  one of its joints as a rigid part bound wholly to that joint (joints
  `{J,0,0,0}`, weights `{255,0,0,0}`), baked through the transforms from
  beneath the joint down to the mesh. Every piece is baked into the
  skeleton's model space before it joins. Sections are one per material in
  first-appearance order, at most `kMaxMeshSections`. The one duplicate the
  cook folds is a mesh placed twice with the same skin, which is the same
  geometry twice. A mesh placed with two skins is part of both models. A
  node between a rigid part and its joint may not be animated.
- **Names.** Artifacts are named by the source's names, sanitized to
  `[A-Za-z0-9_-]`, with the glTF index for an unnamed element (`node12`,
  `skin0`, `animation3`):

  | Artifact | Path |
  |---|---|
  | skeleton | `asset://<source>#skel:<skin>` |
  | its model | `asset://<source>#model:<skin>` |
  | static mesh | `asset://<source>#<node>`, or `asset://<source>` when the source is one static mesh with no skins |
  | clip | `asset://<source>#anim:<animation>` |

  Two elements landing on one name fail the import with both named. A name
  never depends on discovery order.
- **Poses.** An animation whose every key is at time 0 cooks as a pose:
  a clip of duration 0 that samples its keys wherever it plays, and is
  complete as soon as it starts. Root motion is refused on one.
- **Clip events.** A source's clips take their events from its import
  sidecar (`<source>.meta`, `assets/cook/MeshImportSettings.h`), keyed by the
  name after `#anim:`, because the cooked clip is rebuilt on every import.
  The cook sorts them by time and writes them into `.sanim` version 2;
  version 1 clips load with no events. A sidecar naming a clip the source no
  longer exports fails the import rather than dropping its events. An event
  names an authored binding key and supplies only constants and tags as
  inputs; references belong on the binding.
- **Root motion.** A clip whose sidecar entry says `"root_motion": true` has
  its skeleton root's planar travel and yaw, measured from its first frame,
  moved out of the pose tracks and into a root curve
  (`assets/cook/AnimationRootExtraction.h`). The cook writes the curve as
  `.sanim` version 3's root block; versions 1 and 2 load with none. Opt-in,
  because extraction changes how the clip poses when played without root
  motion. A skeleton with more than one root joint is refused.
- **Freshness.** The importer's cook identity (its version, and for
  `.blend` the Blender and glTF exporter versions) is part of every cooked
  entry, so changing the importer or the toolchain recooks its artifacts.

#### Import sidecar

A mesh source (`.glb`, `.gltf`, `.blend`) may have a JSON sidecar beside it
(`hero.blend` + `hero.blend.meta`), parsed by `ParseMeshImportSettings`
(`assets/cook/MeshImportSettings.h`). The import driver hands its bytes to
the importer and folds them into the cooked-cache freshness hash, so editing
it recooks. A missing sidecar means the defaults. Clip events live here
rather than in the cooked clip because the clip is rebuilt from the source on
every import, and an event authored only into it would be lost.

Every field is optional. Unknown fields and invalid events fail the import,
so a typo cannot cook a clip that silently lost its events.

```jsonc
{
  "version": 1,
  "clips": {
    "<clip>": {              // the name after "#anim:" in the clip's path
      "root_motion": true,   // extract the root's travel into a root curve
      "events": [
        { "key": 3, "name": "Left foot", "time": 0.25,
          "binding": "anim.footstep",
          "scope": "cosmetic",          // or "gameplay"
          "min_weight": 0.5,
          "inputs": { "surface": { "tag": "Surface.Grass" },
                      "volume": { "const": 0.8 } } }
      ]
    }
  }
}
```

#### Cooked cache index versions

`kCookedCacheIndexVersion` (`cook/include/assets/cook/CookedCache.h`) is the
blunt invalidation knob: an index of another version is a cold cache, and every
source recooks.

| Version | Why it moved |
| --- | --- |
| 2 | Texture cook output went from RGBA8 to BC-compressed (Decision L). |
| 3 | `.smesh` moved to v3 (skinning stream), and the glTF cook began emitting `.sskel` and `.sanim` (Decisions J, M, N). |
| 5 | `.smesh` moved to v5: lightmap UVs replaced the baked-direct vertex channel, with per-zone atlas artifacts. |
| 6 | Lightmap atlases moved from RGBM RGBA8 to RGB9E5; the shader no longer applies a multiplier, so older atlases would render wrong. |
| 8 | Entries record the additional sources a cook read, so a multi-file source recooks when one of its inputs changes. |
| 9 | Entries record the importer's cook identity, so an importer change recooks what it produced. |
| 10 | Entries record their source's id and every artifact's (Decision A), so a cooked-only registry goes by the ids the sources state. |
| 11 | A source has an entry for each target it is cooked for, and a document's entry lists its `.smap`. |

#### Cook targets

A target is where a cook of a source publishes, without the generation hash:
`levels/room_2` for a level cooked by itself, `levels/_world-generations/<world>/<zone>`
for the same level as a world's zone. The index and the document receipt go by
source and target, so a cook finds, keeps and withdraws only what it published
itself. An importer publishes in one place and leaves the target empty. A source
moved or trashed in Kyusu takes every target's entry with it
(`ForgetImportedSource`). One moved outside Kyusu keeps its id, so its next cook
drops the entry of where it was cooked by itself.

What a bake made is kept apart from that, in
`.cooked/.cook-state/<source hash>/<step>/<fingerprint>/` with a `step.json` that
describes it; `source.txt` in the source's folder says whose it is. The
fingerprint covers all the step read, so any target that needs the same bake
copies it instead of baking again. The four used last of each step are kept
(`kMaxKeptBakes`); a level that needs an older one bakes it again.

A saved prefab recooks the scenes composed from it that are cooked by themselves, each
with the profile it was last cooked with, or the project's default when that is gone. An
output the profile preserves is remade too, since it was made from what the save replaced.
A scene cooked only as a world's zone waits for the world's next cook.

#### What is deleted, and when

`.cooked` belongs to the cook: it holds what its index names, and the cook's own
files and folders. When a project is opened, anything else in it goes: what a gone
source published, a file its source no longer makes, an older cooker's layout. Content
made by hand goes beside the sources, never in `.cooked`. The index is saved without an
entry before the entry's files go. A cooked world has an entry like a cooked scene's:
its source is the `.sworld`, and its file the `.swmap`. The cook's own folders,
`.cook-state`, `.staging` and `_world-generations`, hold nothing else, and what is not
needed in them goes whether an entry named it or not.

A world cook publishes a changed zone beside its last copy, so a game that is running
can still load the one its world names. What a world needs is what its `.swmap` loads: the scenes it
names, and all that those name (`FilesAPublishedWorldLoads`). The other copies go when
the project is next opened (`ClearOldWorldCopies`). A zone that was cooked but that no
finished world cook took up goes too, and is cooked again. A world whose `.swmap`, or
one of its scenes, cannot be read keeps every copy, and the log says so.

A source is gone when none of the project's content roots holds it. A root that
cannot be read answers for none of its sources, and a cooked folder with no source
at all beside it is left as it is.

Every cook knows a scene by its path in the content root that holds it, and finds the
scenes it is composed from in all of them.

| When | What goes |
| --- | --- |
| A document is cooked by itself | What its last cook published and this one does not: the mesh of a cell that is now empty, a lightmap the profile withdraws. In the cook's own transaction, and unregistered from the running editor. |
| A source is moved or trashed in Kyusu | What it published by itself; of a world, its `.swmap`. |
| A bake is kept | All but the four used last of that step. |
| A project is opened, in Kyusu or by the command-line cook | Every file in `.cooked` that no index entry names, the files of sources that are gone among them; what is kept for scenes that are gone; every unfinished cook in `.staging`; copies of zones that no cooked world loads. |
| A command-line cook ends well | The same, so a game packaged after it holds none of what it replaced. Not while Kyusu has the project open. |

Opening a project clears only when no other Kyusu or command-line cook has it
open, which `.cooked/.lock` tells (`ClearAndHoldCookedFolders`). A game started by hand
does not hold it, so one started from an older cook of a world can miss a zone it had
not loaded yet. An index of another version names nothing, so nothing published
is cleared by it. A branch without a level counts as the level being gone: going
back to it cooks the level again. So does a level opened from outside the project's
content; a world from outside has no entry, so its files go and its next Play cooks it again. A prefab brought back from the trash is cooked by the next Play.

A packaged game leaves out `.cook-state`, `.staging`, `.lock`, `.trash` and per-user state.

#### The cooked scene

A level or prefab cooks to one `.smap` (`engine/include/world/scene/SmapFormat.h`):
a versioned container of sections, with one hash over them and their directory.

| Section | Holds |
| --- | --- |
| `STRS` | Every string, once. |
| `DEPS` | Each asset the scene needs resident: its id and its path. |
| `SIDE` | The files cooked beside the scene, each named by an asset reference. |
| `SCMA` | How each component in the scene is stored, field by field. |
| `ENTS` | The entities, and each component's value as named fields. |
| `PRES` | Presentation settings, when the scene authors any. |

`ReadSmap` reads all of it and needs the component serializers.
`ReadSmapMetadata` reads the dependencies and the sidecars only and needs none, for a
caller that asks what a scene uses without loading it. Both take bytes: where they
came from is the caller's business. Both check the hash first, which covers the
whole file, so neither can work from only the front of it.

**Sidecars.** A zone's collision (`.scol`), light probes (`.sprobe`), navigation
(`.snav`) and acoustics (`.sacoustic`) are assets of their own, listed in the content manifest like any other. The
scene names the ones it was cooked with, by id and path. Nothing looks for a file by
where the scene lies, so:

- a scene that names none has none, and that is not an error;
- one it names that is missing, damaged or of another version is an error in the log
  with the reason, and the zone loads without it;
- a later mount replaces one by registering an asset at the same path or id, without
  replacing the scene.

All four are hashed chunk files (`core/serialization/HashedChunkFile.h`): a magic, a
format version, chunks, and a hash checked before any chunk is read. A `.scol` also
states the version of Jolt that wrote it, because its shape is in Jolt's own binary form,
which another version may read as nonsense. Any difference is refused with "recook the
zone".

They have no cache, because each belongs to one zone or world scene. `StageSidecars`
(`engine/include/app/StagedSidecars.h`) reads and decodes them on the task thread that
parses the scene. The owner thread only attaches the result while the zone is hidden,
and reads no file. A world scene's are read with it, on the owner thread, as the world
starts. An engine with no graphics does not read light probes at all.

A cook that leaves a step out keeps the file that step made before. A step that runs and
makes nothing, and one the profile withdraws, removes the file and the scene stops naming
it. Kept probes, navigation or acoustics that cannot be read are dropped with a warning, and kept
collision that cannot be read is baked again. A kept lightmap that is missing fails the
cook, because the scene would render wrong without it.

**A format version is part of the cook's key.** `CookedFormatVersions`
(`DocumentCookFingerprints.h`) folds the version of every format a document publishes,
and of Jolt, into the document's key. So raising one recooks the documents that hold it,
with no index edited by hand. The lightmap and probe steps fold in the version of what
they write as well, since a cook otherwise reuses their files.

#### The cooked world

A world cooks to `asset://worlds/<name>.swmap` (`engine/include/zone/CookedWorldFile.h`),
an asset of kind `World`, listed in the content manifest like a scene. It is a hashed
chunk file around the world's manifest in its JSON form. The authored `.sworld` has the
same members and its own `format_version`; the cooked file is versioned apart from it
(`kCookedWorldFormatVersion`), because it can be cooked again and an authored one cannot.

Each zone, and the world scene, is named by an asset reference to its `.smap`
(`cooked_scene`, `cooked_world_scene`). A reference is resolved by its id first when it
states one. So:

- any mount can hold a world, and `LoadedLevel` asks the catalog for it by name;
- a mod adds a world by shipping its `.swmap` and scenes, and replaces one by shipping a
  `.swmap` at the same path;
- a world the catalog does not have is refused with "cook the world first", and one of
  another version with "cook the world again".

A level is named to `LoadedLevel` by a `LevelReference`; `CookedAssetOf`
(`world/LevelReference.h`) is the one place that turns the name into an asset path.

A world scene is loaded once, when the world starts, and is always there. Its collision
and light probes load with it. It has no navigation and no acoustics: a route belongs to
a zone, and so does the way a sound takes, so the world cook leaves both steps out for it
and warns when it holds a navigation link (`docs/navigation/runtime.md`, "What a world
scene does not have").

#### When a component changes after its scene was cooked

`SCMA` records what is written, not how the component lies in memory: the
component's id and key, and for each field its name, the form of its value, how many
values there are, and for an asset field its kind and arity
(`world/serialization/StoredComponentSchema.h`). Values are stored under their field
names and never as the component's bytes, so moving a member changes nothing.

| Since the cook, a field was | The scene |
| --- | --- |
| moved within the component | loads |
| added | loads; the field takes its default; a warning names it |
| removed | loads; the stored value is dropped; a warning names it |
| given another type, another number of values, or another kind of asset | is refused, naming the component and the field |

A component this build does not have refuses the scene and is named. An added field needs
a declared default: one without fails the import, as it does in an authored scene.
A renamed field is one removed and one added, so its value is lost until the level is
cooked again.

The same description hashed is `ComponentSchemaFingerprint`, which the cook folds into
the document's key. A warning therefore lasts only until the next cook, and Play cooks
first.

### C. The staged-load contract — `IAssetStager` work/commit split

**Proposed.** This is the centerpiece; everything else feeds it.

Each asset type provides a loader with two halves, mirroring the
`AsyncZoneLoader` build/finalize split exactly:

```cpp
// Sketch — names to taste. One per asset type.
class IAssetStager
{
public:
    // Task thread. File IO + decode into plain CPU data. No caches, no
    // services, no Vulkan, no logging beyond the thread-safe provider.
    // Returns staging data by value (type-erased payload, same pattern as
    // AsyncTaskQueue::Submit<TPayload>).
    AssetStaging LoadStaged(const AssetRecord& record, const AssetCatalog& catalog);

};

// The commit half is not virtual: it is always issued against a loader the
// caller already names, and it returns that loader's own handle type.
class SomeAssetLoader final : public IAssetStager
{
public:
    AssetStaging LoadStaged(const AssetRecord& record,
                            const AssetCatalog& catalog) override;

    // Owner thread, inside a drain commit. Insert into the cache, perform
    // the GPU upload, return the handle. Must respect chunking (below).
    SomeHandle CommitTyped(AssetStaging&& staged);
};
```

**One staging door.** `LoadStaged` always receives `catalog`, every asset there
is: a snapshot (`AssetRegistry::CatalogSnapshot`) the owner thread takes when it
asks for the stage. A reference by id compiles at its asset's present path, and a
definition finds the ones it composes from, however the stage is scheduled -- a
load, a preload, a hot reload, a stand-in retry. A loader whose content names no
other asset ignores it.

**A commit says why it refused.** A commit that resolves other assets through
the front door returns `AssetCommitResult<Handle>`; when one of them did not
load it names that dependency, and the kind's registered commit carries it as
`AssetCommitOutcome`, so the recorded failure reads "'a' depends on 'b', which
did not load" without the front door inferring it from the failure table.

**Without a dependency.** A stage may list some of its `Dependencies` in
`OptionalDependencies` too, as a data asset's compile does in
`DataAssetCompileResult`: what its value is of use without. One that does not
load is still logged and in the failure table, and `AssetStaging::GoWithout`
takes it off the list so that the commit goes on. Its path joins `Sources`, and so
does what its failed attempt read (`AssetSystem::WhatCouldMend`), so a change to
that file, or to one it `extends` or `includes`, loads the dependent again. An `animation.rig` goes without
its `anatomy`. A cycle is refused whether or not the dependency is optional.

Notes that are contractual, not stylistic:

- **`LoadStaged` is pure with respect to engine state.** `ImageLoader` and
  `LoadMeshFromBytes` meet this bar, returning why they failed rather than
  logging it.
- **The synchronous path is `LoadStaged` + `Commit` called back-to-back on the
  owner thread.** `AssetSystem::LoadStaticMesh` becomes exactly that
  composition. One code path, two schedulings — the same trick as
  `JobSystem(0)` and `PumpWork`, and it makes every loader testable
  deterministically with zero threads.
- **Chunking is the loader's duty.** A texture atlas or fat mesh that would
  blow the 2 ms drain budget must be submitted as multiple tasks whose commits
  are individually small (e.g. staging buffer per N mip levels / per vertex
  range). v1 rule of thumb: one commit per asset, and we measure; the chunked
  shape only gets built when a profile shows a single commit exceeding the
  budget (same discipline as the Stage D gate).
- **Dedup happens before work is submitted.** The owner thread checks the
  cache (`Find`) and the in-flight table first; two zones requesting the same
  texture must coalesce on one load, with the second requester ref-counting
  the same pending entry. The in-flight table is owner-thread state — no
  locks, by the usual argument.

### D. Zone asset manifests — the scene's asset list as derived data

**Proposed.**

Today the only way to learn what assets a zone needs is to parse its scene
JSON — which happens on the task thread, while cache acquisition must happen
on the owner thread. CubeDemo squares this circle by pre-registering
everything by hand. The general fix:

- The cook step (Decision B) emits, next to each cooked scene, a **manifest**:
  the flat list of `AssetRef`s the scene references, derived by walking the
  serialized component fields (the `SceneFieldCodec` machinery already knows
  which fields are asset refs — that is how deserialization resolves them).
- `AsyncZoneLoader` gains an asset-aware load recipe: read the manifest on
  the owner thread (it is tiny), submit `LoadStaged` tasks for every asset not
  already live, submit the scene-build task, and let the existing drain
  ordering commit assets before the zone's finalize runs `LoadSceneJson` —
  which then finds every cache already populated.
- The manifest is **derived data, never authored**. Hand-maintained manifests
  rot; that is the "fights the developers" failure mode. In dev builds, a
  stale/missing manifest falls back to parse-then-load (slower, correct);
  shipping builds treat it as required.

This is also the preload primitive the genre wants: preloading the next room
is `BeginLoad` with a dormant attach, and the manifest is what makes the
asset half of that preload knowable without touching the scene file off-line.

### E. Texture and material pipeline — close the loop end to end

**Proposed**, mostly mechanical, and the right **Stage 1** because every piece
exists and merely is not connected:

- Wire `TextureCache` into `RuntimeAssets` and `AssetSystem`
  (`LoadTexture(path)`, plus the procedural register used by tests/demos).
- Implement `.smat` as a small JSON format (the enum says binary-shaped
  formats, but materials are ~5 fields of authored data; JSON matches scenes
  and keeps them hand-editable — `.smesh` stays binary because vertex data is
  bulk). An `.smat` references its texture by `AssetRef` path. The field set
  is the **Decision L PBR schema from the first commit** — Stage 1 authors
  only base color and leaves everything else defaulted, but there is never a
  pre-PBR `.smat` to migrate.
- `Material` keeps `BaseColorTextureIndex` as the **runtime** field (the
  shader-visible index), but material *load* resolves the texture ref →
  `TextureHandle` → descriptor index, and material *release* releases the
  texture. The cache-entry refcount machinery already supports this; it is
  the same retain/release pattern component traits use.
- CubeDemo's red/green/blue procedural materials become three `.smat` files
  and one PNG, exercising the whole chain.

On the `.stex` container (**Settled** direction, product input 2026-06-11:
plan for compression from day 1 without hardcoding or breaking anything):
the container is **format-tagged from its first version** — an explicit
pixel-format enum (RGBA8, RGBA8_SRGB, BC7, …) and a mip table with per-level
offsets and byte sizes. No consumer may assume bytes-per-pixel or an
uncompressed layout: the runtime upload path takes (format, extent, byte
span), and the `Image` → `TextureCache::CreateFromImage` seam widens to carry
the format tag rather than implying RGBA8. The cook step may *emit* RGBA8 +
mips first, but a BC-compressed fixture rides the test suite from the first
`.stex` commit so the compressed path can never rot into a de-facto
hardcoded assumption. The BC7 encoder (bc7enc-class, single-purpose) lands
with or shortly after the cook step.

### F. One front door — fold audio in, leave shaders out

**Proposed.**

- `AudioClipCache` migrates onto the `AssetCache` CRTP base and registers with
  `AssetSystem` (`LoadAudioClip(path)`); `AudioClipLoader` already has the
  pure-decode shape `LoadStaged` needs. The migration is the proof that
  Decision C's "adding a type is bounded" claim is true — if it is painful,
  the contract is wrong, and we find out on the cheapest possible type.
- One boundary to draw while migrating: this covers **clips** — fully
  resident, decode-once SFX. Streamed music is a different contract entirely
  (a long-lived decode source feeding a voice across frames, not a
  `LoadStaged`/`Commit` pair) and belongs to a future audio plan. The only
  act of discipline now is to not shape the type as if every audio asset is
  a resident clip — the cache is honestly named `AudioClipCache`; keep it
  that way, and let `AssetType` grow a distinct streaming-source tag when
  that plan exists rather than overloading `Audio`.
  *As built 2026-12-22:* `AssetType::CompressedAudio`. Music turned out to need no file streaming, so it is a
  `LoadStaged`/`Commit` pair like the rest: the compressed bytes are loaded whole and decoded as they play
  (`docs/audio/music.md`). An `.ogg` is no longer decoded at cook, for clips either.
- **Shaders stay out.** `VulkanShaderCache` is keyed by pipeline state, has
  its own hot-reload path, and its consumers are render-internal. Forcing it
  through `AssetSystem` buys uniformity nobody asked for. Revisit only if
  gameplay-authored shaders (material graphs) ever become a product goal.
- `AssetType` number 7 was a scripting language's, cancelled before it had any
  machinery. Cooked UI packages and network messages carry the numbers, so 7 is
  not given to another kind.

### G. Lifetime under streaming churn — refcounts now, measure before caching

**Proposed.**

The shape of the worry: backtracking means room A unloads, room B loads, room
A reloads thirty seconds later — naive refcounting re-decodes and re-uploads
everything A and B share-nothing on every crossing.

The existing mechanism already blunts most of it: *shared* assets stay alive
because the neighboring preloaded zone holds refs. The churn cost is only the
assets unique to the evicted room. Room-scale uniqueness is small by
construction.

So: **keep refcount-zero-frees-immediately for now**, and make the unload path
correct (zone detach releases through component traits; GPU teardown rides the
deletion queue — both already the rule). Add an LRU "graveyard" (freed-but-
retained entries with a byte budget) **only when a profile of real
room-ping-pong shows re-decode cost that matters** — it is a contained,
per-cache feature, and building it before measuring would be the commit-count
mistake again. The doc records the design so it isn't re-derived: on
refcount-zero, move the entry to a budget-bounded tombstone list instead of
freeing; `Acquire` resurrects from it; eviction frees oldest-first.

### H. Hot reload — extend the shader pattern to content, dev-only

**Proposed**, staged late deliberately.

The mechanism is already proven twice over: a file watcher (dev-only, like
glslang) detects a source change, the import function re-cooks (Decision B
gives us this for free), an async task `LoadStaged`s the new bytes, and the
commit **swaps the cache entry in place** — same slot, same generation-checked
handle, new contents — so every live component handle picks up the new data
with zero invalidation protocol. GPU teardown of the replaced resource goes
through the deletion queue, which exists precisely for this.

The slot-swap trick is why hot reload is cheap here and agonizing elsewhere:
our handles are already indirection. What it cannot cover (archetype-changing
scene edits) is out of scope — that is editor territory.

### I. Packages

First decided as "design the seam now, build nothing". The seam became `IAssetContent`
(`docs/assets/architecture.md`, "Asset content"), and
`docs/plans/deployment-packaging.md` decides the rest. A package is mounted like the folder it
was made of (`docs/assets/architecture.md`, "Content roots").

A package holds one content root. It is a file, `game.spak`, and once that is large enough
`game.001.spak`, `game.002.spak` and so on. Each file is a volume:

| Part | Holds |
|---|---|
| Header | `SPAK` and the format version |
| Blobs | each asset's bytes, in the order they are loaded |
| Table of contents, in volume 0 only | the root's content manifest, what each of its other groups holds, and a record of every blob: volume, offset, stored size, raw size, codec, XXH64 of the raw bytes |
| Footer | a hash of the table's records for this volume, where the table lies, then the header's two values again |

- **The table is the last thing written**, so a package is written in one pass with one asset
  in memory. It is a hashed chunk file, which checks its own hash.
- **A manifest entry's `Blob` is the number of its record**, where a loose root's is a file.
- **Assets with the same bytes share a blob.** The hash and the size find the candidate, and
  the bytes decide.
- **zstd, one frame to a blob**, or the bytes as they are where that saves under 5%. No list of
  kinds says which.
- **A blob starts on a 4096-byte boundary** when it is stored raw or takes 64 KiB or more, and on
  a 16-byte one otherwise. What lies between is zero.
- **The same content gives the same bytes**, with the zstd the engine pins. Nothing in a package
  says when or where it was made.
- **A volume ends only where a run of assets does**, such as a zone's. The run that takes it past
  its size stays whole in it.

`WritePackage` (`assets/package/PackageWriter.h`, in the cook) gives its bytes to an
`IPackageOutput` and knows no file. `PackageFileOutput` is the one that writes files: it compares
each volume with the one already there while the bytes arrive, and touches the file only if they
come to differ. The files change only once the package is whole, volume 0 last. A build stopped before that leaves later volumes the old
table does not know, and the footers' hashes refuse them.

`PackageReader` (`assets/package/PackageReader.h`, in the engine) reads from `IByteRange`, bytes
read by position with no cursor, so a file, a buffer and a platform's own store are the same to
it and any number of threads read one package at once. Opening checks every offset and size against the
files. Reading a blob checks its size and its hash.

A package that is built again is a new file under the old name. A game that has the old one open
reads on from it, and mounting the root again takes up the new one.

#### Package groups

A game's content root may be split into several packages by the kinds of asset in them, so
that a dedicated server is not given pictures and sound. The project file says how:

```json
"packageGroups": [
  { "name": "client", "kinds": ["StaticMesh", "SkinnedMesh", "Texture", "Audio", "CompressedAudio", "ProbeVolume"] }
]
```

- That one is what a project gets that has no `packageGroups`. An empty array keeps everything
  together.
- Every kind no group claims is in the group `shared`, which no project declares. A server
  mounts `shared` alone, and a client mounts it with the others, in any order.
- A kind is in one group. A project file that claims one twice, names a kind there is none of
  or gives two groups one name does not open.
- `shared` lists what the other groups hold: path, kind and id, with no hash or format, so new
  bytes in a picture leave the server's package as it was.

#### Package layout

`LayOutPackage` (`assets/package/PackageLayout.h`, in the cook) decides the order of the blobs
from the cooked files. The runs it gives are where a volume may end:

1. What no level needs: menus, the player, data read by name. All of it is loaded at the start.
2. For each world, its world scene, then its zones. The first is the start zone, then every
   zone a door or a link leads to from it, breadth first, then any that nothing leads to.
3. Each scene that no world has and no other scene places.

A level's run has the level, its sidecars and all they use, down to a material's textures. An
asset that two levels use is in the first one's run. Each asset is asked what it uses as a
load would ask it, by its own stager. One that cannot answer is still packaged; the tool warns
with how many there were and the first. A data asset of a type only the game module declares is
one of these.

#### The sencha tool

```sh
sencha cook <folder>                                     # imports what changed and writes the manifest
sencha package <folder> <file.spak>                      # the whole root as one package
sencha package <folder> <file.spak> --project <file.senchaproj> --group shared
sencha package <folder> <file.spak> --build 9f3c21a      # any of them: which build it is for
```

`cook` imports a folder's own sources. Levels are cooked by `kyusu_batch --cook`, which has the
game module they need. `package` reads what a cook wrote and imports nothing. It fails, and
leaves any package that was there, when an asset the manifest lists cannot be read. It exits with 1 for that and with 2 for
arguments it does not understand.

A package given a build id holds it in its table of contents, and the log states it at each mount
([building.md](../building.md), "Build ids"). The manifest of a folder has none: a folder is cooked a
file at a time and belongs to no build.

| Limit | Value | Past it | Reported |
|---|---|---|---|
| One asset's bytes in a package (`kMaxPackagedAssetBytes`) | 256 MiB: a load holds them all | `WritePackage` makes no package; `PackageReader::Read` refuses that blob alone | by the asset's path when writing; by whoever asked for it when reading |
| A volume's size (`WritePackage`'s `volumeBytes`) | 2 GiB by default (`kDefaultPackageVolumeBytes`), so a store's patch replaces a file of that size and no more | the next run begins the next volume | each volume's size, in `PackageReport` |
| What a blob decompresses to | the raw size its record states | the read fails, and nothing is written past that size | as a failed read |
| Content roots mounted at once (`kMaxContentMounts`) | 256 | the root is not mounted; those before it stand | an error naming the root |

### J. Skeletal meshes and animation — asset-side in scope (added 2026-06-11)

Scope **Settled** (product call); shape **Proposed**.

Animated characters are not a later plan — the target genres live on them,
and the asset pipeline must carry them. The boundary that keeps this tractable:
**this plan owns formats, import, and caches; pose evaluation and skinning
runtime are a separate future plan.** Assets land first, and the format work
must not pre-decide runtime questions it cannot see yet.

Proposed shape:

- Three asset types, all imported from the same glTF source (skins +
  animations channels):
  - **Skeleton** (`.sskel`): joint hierarchy, joint names, bind and
    inverse-bind transforms. A shared, separately cached asset — many meshes
    and many clips reference one skeleton, by `AssetRef`, with the same
    refcount composition materials→textures use (Decision E).
  - **Skinned mesh** (`.skmesh`): a distinct asset type from a static mesh,
    not a static mesh with an optional skinning field — see the revision
    below. Geometry is the shared `MeshGeometry` core; the skinning stream
    (joint indices + weights, a separate stream per Decision M) and the
    skeleton ref are what `SkinnedMeshData` adds on top.
  - **Animation clip** (`.sanim`): per-joint tracks referencing their
    skeleton by `AssetRef`.
- `AssetType` grows `Skeleton`, `AnimationClip`, **and `SkinnedMesh`**; the
  scanner learns `.sskel`/`.sanim`/`.skmesh`.
- Caches: skeleton and clip caches are CPU-side (`MaterialCache` pattern —
  the CRTP base does the work); the skinned mesh gets its **own**
  `SkinnedMeshCache` (it holds the skeleton ref and the CPU skinning stream,
  and will own per-instance posed buffers when Decision N lands), sharing
  only the geometry GPU upload with `StaticMeshCache`.

**Revision (2026-06-13, made during Stage 5 implementation; supersedes the
original "extend `.smesh`, skinned meshes stay StaticMesh-adjacent").** The
first cut bolted an optional skinning chunk onto `StaticMeshData` and let one
`AssetType::StaticMesh` cover both. Product review rejected it on
modularity grounds, and the rejection was right: the runtime of a skinned
mesh diverges hard from a static one (bone palette, pose evaluation, a
skinning pass, per-instance posed buffers — Decision N) and *will* split at
the component and render-pipeline layer the way every serious engine splits
it (Unreal's `UStaticMesh`/`USkeletalMesh`, Unity/Godot's
`MeshRenderer`/`SkinnedMeshRenderer`). Conflating them at the asset layer
also left the type system unable to distinguish the two without cracking
open the binary — which directly produced a refcount bug in the first
preloader wiring (a skinned mesh's commit could inline-load a skeleton that
was also a pending async task, double-releasing the shared reference). The
landed shape: a shared `MeshGeometry` value type (the geometry core both
static and skinned meshes embed); `StaticMeshData`/`SkinnedMeshData` as
distinct types; `AssetType::SkinnedMesh` with its own `.skmesh` extension so
the kind is known from the path, never the payload; distinct caches and
loaders. The binary *container* stays one format (SMSH magic, a skinned-flag
bit and an optional trailing chunk — sharing the geometry encoding is the
glTF/Unity precedent and the one place unification is correct); the loader's
typed entry points enforce the split (the static load rejects a skinned
file and vice versa). The component and render-pipeline split is left to the
animation-runtime plan, where it is co-designed with pose evaluation —
Stage 5 is asset-side, and it now hands that plan two clean, distinct types
instead of one conflated one. Decision M's "skinning is a separate stream"
is unchanged and orthogonal to this.
- Deliberately **not decided here**: clip storage (sampled vs. keyframed)
  and clip compression — those belong to the animation runtime plan;
  `.sanim`'s version field is the room they get to move in. Committing to
  track layouts before a single pose has been evaluated would be designing
  blind. How skinning reaches the GPU was originally deferred wholesale the
  same way; it is now **sketched but not chosen** in Decision N, because the
  asset formats need to know what either choice demands of them.

#### `.sanim` layout

`WriteAnimationClip` and `ReadAnimationClip`
(`engine/include/assets/animation/AnimationClipSerializer.h`) are pure. The
container stores keyframes as the cook extracted them. Version 3, little-endian:

```text
magic 'SANM', u32 version, u32 trackCount, f32 durationSeconds,
u32 skeletonPathLength, u32 reserved(0), skeleton path bytes
per track:  u32 jointIndex, u32 channelPath, u32 interpolation,
            u32 keyCount, f32 times[keyCount], f32 values[keyCount * components]
u32 eventCount, then per event:
            u32 key, f32 time, u8 scope, u8 hasMinWeight, u16 inputCount,
            f32 minWeight, string name, string binding,
            per input: string name, u8 source (0 constant, 1 tag),
                       string value (a constant as JSON text, a tag's name)
u8 hasRoot, then when set: u32 keyCount, f32 times[keyCount],
            f32 values[keyCount * 3] (x, z, yaw)
where a string is u32 length + bytes
```

Version 2 lacks the root block, and version 1 also the event block; both load.

### L. Texture sets and the PBR material model (added 2026-06-11)

**Settled** scope (product call: plan the full PBR set now); shape
**Proposed**.

The current material is one base-color texture and the current shader is a
single hardcoded lambert light. The render feature ladder (shadows, punctual
lights, PBR shading) is a separate plan — but the *formats* are this plan's
problem, and authoring content twice is the failure mode to kill: assets
authored during Stage 1 must light up unchanged when the PBR shader lands.

**Texture usage classes.** `.stex` carries a **usage tag** alongside the
pixel-format tag from v1 (extending Decision E's format-tagged container).
Usage determines colorspace and the cook step's BC format choice; no
consumer ever guesses either:

| Usage | Colorspace | Cooked format (default) |
|-------|-----------|------------------------|
| BaseColor | sRGB | BC7_SRGB |
| Normal | linear | BC5 (two-channel, Z reconstructed in-shader) |
| ORM (occlusion-roughness-metallic) | linear | BC7 |
| Emissive | sRGB | BC7_SRGB |
| LinearData (masks, misc.) | linear | BC4/BC7 by channel count |

**Channel packing.** The cook step normalizes to **one packed ORM texture**
(R = occlusion, G = roughness, B = metallic — glTF's own layout). glTF
sources with a separate occlusion texture get merged at cook; the runtime
never sees unpacked variants.

**Mip policy.** The cook step generates full mip chains; the runtime never
generates mips. Downsampling is colorspace-correct (linearize → filter →
re-encode for sRGB usages) and normal maps are renormalized per level. The
mip table with per-level offsets is already in the `.stex` design (Decision
E); this decision just states who fills it and how.

**The `.smat` schema** is the glTF metallic-roughness model, our names:
`BaseColorFactor` + `BaseColorTexture`, `NormalTexture` + `NormalScale`,
`OrmTexture` + `RoughnessFactor` + `MetallicFactor`, `EmissiveFactor` +
`EmissiveTexture`, and `AlphaMode` (`Opaque` | `Mask` + cutoff | `Blend` | `Decal`, `docs/renderer/decals.md`).
An optional `shader` names a registered material shader, and `shader_params`
holds up to two four-number arrays for it (`docs/renderer/material-shaders.md`).
An optional `surface` is the gameplay tag of what it is made of (`docs/physics/rigid-bodies.md`).
Every texture slot is optional with a defined **neutral default** (white for
base color, flat +Z for normal, black for emissive, and 1 in every channel for
ORM, so that the factors count alone; metallic is 0 unless a material sets it) — a material with no textures is still a complete
PBR material. `AlphaMode::Blend` maps to the reserved Transparent phase,
which has no pipeline yet: the cook accepts it, and the runtime **warns and
renders opaque** until that phase exists — content keeps authoring,
nothing crashes, the warning is the to-do list.

**Runtime `Material`** grows one descriptor index per slot (same
`UINT32_MAX` = neutral convention as today); the bindless array already has
the headroom. The current lambert shader consumes the base-color factor and
texture only; normal/ORM/emissive slots ride the asset and are ignored by
the shader, which is precisely the point: the data outlives the toy shading.

**Not decided here:** the PBR shading implementation, light culling, and
everything else on the render ladder — only what the bytes look like.

### M. Vertex format expansion — decided now (added 2026-06-11)

**Settled** (product call to decide now rather than reserve).

The current `StaticMeshVertex` is Position/Normal/UV0 (32 bytes, float).
Two expansions, decided here because the glTF importer (Stage 4/5) must
know what to emit:

- **Tangents join the base vertex**: `Vec4` — xyz tangent, w handedness
  sign, the glTF convention — bringing the base vertex to 48 bytes. Normal
  mapping (Decision L) is dead on arrival without them. Sources without
  tangents get them generated at cook (MikkTSpace — the de-facto standard,
  and a dev-only cook dependency under the same never-ships rule as glslang
  and Blender). This is a `.smesh` `Version` bump, taken once, in Stage 4,
  alongside the importer that needs it.
- **Skinning attributes are a separate stream, not interleaved**: joint
  indices (`u16 × 4`) + weights (`unorm8 × 4`, normalized at cook) — 12
  bytes per vertex, present only when the header's skinned flag is set (the
  flag-bit upgrade path Decision J reserved). A separate stream keeps the
  static path byte-identical and — decisively — serves **both** of Decision
  N's skinning options without re-cooking: vertex-shader skinning binds it
  as input attributes; compute pre-skin reads it as a storage buffer.
- **Deliberately not added**: vertex color and UV1. No consumer exists or
  is planned (no vertex-paint workflow, no lightmaps); each remains a
  reserved flag bit, addable later exactly the way skinning is being added
  now. Reserving differs from deciding: tangents have a customer in this
  plan, color/UV1 do not.

### N. How skinning reaches the GPU — the seam, sketched, not chosen (added 2026-06-11)

**Open by choice** (product call: record the options honestly, decide on the
animation runtime plan's schedule). This decision exists because "defer it
entirely" was quietly forcing format decisions anyway — the formats need to
know what either path demands.

The two real candidates:

1. **Vertex-shader skinning.** A skinned variant of each geometry pass
   reads the skinning stream as vertex attributes and a per-draw bone
   palette, poses in the vertex stage. One pass, no extra VRAM, the
   classical shape. Cost: every *future* geometry pass (shadow/depth,
   when the render ladder adds them) needs the skinned variant too, and
   pose math re-runs per pass.
2. **Compute pre-skin.** A compute pass poses each skinned instance into a
   per-instance posed-vertex buffer once per frame; everything downstream —
   extraction, sorting, the existing static-mesh draw path, every future
   pass — consumes it as if it were static geometry. Cost: VRAM per live
   skinned instance, one more dispatch phase, and a sync point.

The deciding inputs, named so the future decision is mechanical: **how many
geometry passes exist when the animation runtime lands** (each pass after
the first strengthens pre-skin), and **live skinned-instance counts at room
scale** (low by genre construction, so the VRAM cost is probably noise).
If shadows land before skinning does, pre-skin is likely winning — but that
is a forecast, not a decision.

**RESOLVED (owner, 2026-08-23): compute pre-skin.** The forecast fired --
`ShadowDepthPass` shipped as a live second geometry pass before skinning
did, so vertex-shader skinning owed it a variant immediately. Measured
against the tree at decision time, that branch would have forked
`MakeMeshPipelineBase`, doubled the forward families from 20 pipelines to
40 (shadow 3 -> 6 whenever skinned casters land), widened the mesh push
range to the vertex stage against the drift warning recorded there, and
contradicted the renderer's own no-parallel-pipelines invariant. Pre-skin
touches none of that: `SkinnedPoseRenderFeature` dispatches
`skin_pose.comp` in the Offscreen phase and every geometry pass draws the
posed buffer as ordinary static vertices, so nothing downstream of
`GpuStaticMesh` changed. The reserved seam landed as predicted -- the
per-item field is `RenderQueueItem::PoseSlot`, indexing the frame's
`SkinnedPoseFrameData`, rather than a palette reference. The cost is the
one this section priced: one posed vertex buffer per instance per frame in
flight, and one dispatch plus one barrier per frame.

What the **asset side guarantees regardless** — this is why Stage 5 can
ship formats before the choice is made:

- `.sskel` stores inverse-bind matrices; joint indices in the skinned
  stream are skeleton-local, resolved at cook.
- Weights are normalized at cook; the runtime never fixes data.
- Per-skin joint count is capped and recorded in the `.smesh` header, so
  either runtime can size palettes/buffers from the header alone.

What the **render side reserves regardless**, cheap today: the extraction
architecture already copies per-item data into `RenderQueueItem` — a bone
palette reference joins it as one more field; and the pipeline cache key
grows a vertex-input-variant dimension (needed for *any* second vertex
layout, skinned or not).

### O. Forecast asset types — name them now, build nothing (added 2026-06-11)

**Proposed-to-defer.** A genre gap analysis (action-adventure: animation
runtime, physics, navigation, save games, game UI) produced a list of asset
types this pipeline will eventually carry. None get machinery in this plan;
they are recorded so Stages 1–4 don't accidentally foreclose them, and
because each is a future test of the Decision C/F claim that adding a type
is bounded:

- **Entity templates (prefabs).** Component lists + values through the
  existing `TypeSchema` machinery, instantiated with per-instance overrides.
  The first asset type whose payload contains *both* asset refs and entity
  refs — manifest derivation (Decision D) must walk it like a scene
  fragment, not treat it as leaf data.
- **Data tables.** Rows of a `TypeSchema`-described struct keyed by stable
  id (damage tables, item definitions, tuning params). Trivial cache;
  hot reload (Decision H) is most of the point.
- **Collision shapes.** Cooked from the same glTF/`.blend` sources as render
  meshes — a second output of one source, which is exactly why Decision B
  keys the cooked cache source-hash → *set of outputs* from day one.
- **Navmesh.** Baked per zone by the document cook's `navigation` step as
  `<scene stem>/navigation.snav`, named by the cooked scene like its probe
  volumes, and streamed with the zone (`docs/navigation/runtime.md`).
- **Acoustics.** Baked per zone by the `acoustics` step as `<scene stem>/acoustics.sacoustic`,
  and streamed the same way (`docs/audio/acoustic-bake.md`).
- **String tables (localization).** Wanted before any game UI ships,
  because retrofitting localization is the canonical expensive mistake.
- **VFX emitter descriptors.** Data-authored particle definitions.

The discipline these buy today is nearly free: keep `AssetType` cheap to
extend, keep manifest derivation schema-driven rather than hardcoded to the
component types we happen to have, and never let the loader contract assume
a payload is leaf data with no refs of its own — materials → textures
already broke that assumption; templates and tables break it harder.

### P. Stand-ins — a reference that cannot load still names something (added 2026-10-11)

**Landed.** A reference to an asset that cannot be loaded — no record, bytes
that do not decode, a commit that fails — resolves to the kind's *stand-in*: an
ordinary resident entry in the kind's store under the path that was asked for.

- **Seen, not vanished.** The material stand-in is unlit and two-sided with a
  point-sampled pink and black checker (`AssetStandIns.h`); the texture stand-in
  is that checker. No light, facing or distance hides one. A material slot whose
  texture is missing samples the checker too.
- **Identity kept.** The entry is keyed by the reference's path, so a scene,
  brush or field holding it saves back the reference it was read with, and a
  scene with a missing material loads instead of rolling back.
- **Said once.** The front door records why (`AssetSystem::LoadFailures`, which
  the editor shows as problems); asking for the path again returns the same
  stand-in without a new failure. `Resolve` is a quiet lookup for that reason.
- **Replaced in place.** Only a reload replaces a stand-in, keeping its handle,
  so every holder sees the asset the moment it loads: the hot reload of the file
  when its bytes change, and `AssetSystem::RetryStandIns`, run once a frame,
  when the registry changes (a file the editor creates, imports, moves or renames
  into the path). Both stage through `AssetSystem::StageReload` -- decode on the
  async lane, swap at the drain -- so a retry never reads a file on the owner
  thread. A commit of the same path yields the stand-in rather than
  displacing it. A reload whose staging fails keeps what is resident — the last
  good version, or the stand-in — and records the reason.
- **One door, two schedulings.** Every failure goes through
  `AssetSystem::FailLoad`, the async preloader's included, so a zone whose
  material names a missing texture streams in with the checker exactly as the
  synchronous load would.
- **Which kinds.** A kind opts in with `AssetKindRegistration::StandIn`, which
  requires `Reload`; `RegisterAssetKind` takes a stand-in only for a loader that
  can reload, and refuses one at compile time otherwise. Materials and textures do. Meshes do not yet
  (`docs/deferred.md`, Mesh stand-ins). A procedural record never stands in: its
  builder puts it in the store under that path, and a stand-in there would take
  its place.

---

## Rollout

Ordered, like the jobs plan, by return-on-complexity, each stage gated:

- **Stage 1 — close the texture/material loop (Decision E).**
  `TextureCache` wired, `.smat` JSON loading (the Decision L schema, base
  color authored, the rest defaulted), material→texture refcounts,
  CubeDemo on file-based assets end to end (synchronous path is fine here).
  *Gate: CubeDemo renders from `.smesh` + `.smat` + PNG with zero procedural
  registration; release of a zone releases the whole chain (asserted in a
  cache-state test).*
- **Stage 2 — the staged-load contract (Decisions C, I).**
  `IAssetStager` split for mesh/texture/material, `AssetSystem` sync path
  recomposed on top of it, in-flight dedup table, byte-source seam.
  *Gate: every loader passes the zero-thread determinism suite; sync behavior
  bit-identical to Stage 1.*
- **Stage 3 — async zone loads carry their assets (Decision D).**
  Manifest emission, manifest-driven preload in `AsyncZoneLoader`, drain
  ordering verified. This closes the headline deferral from the jobs plan.
  *Gate: loading a textured, multi-mesh room over a running game produces
  zero missed fixed ticks and no drain-budget overruns; dormant preload of a
  neighbor room is invisible to frame spans.*
- **Stage 4 — import-on-demand, AssetId, audio unification (Decisions A, B,
  F, L, M).** Cooked cache keyed by content hash (source → set of outputs),
  glTF importer with the headless-Blender front end for `.blend` — emitting
  the Decision M base vertex (tangents generated via MikkTSpace where the
  source lacks them, `.smesh` version bump), PNG → `.stex` with usage tags,
  cook-side mip generation, and ORM channel packing per Decision L, WAV/OGG
  importers, `AudioClipCache` migration as the extensibility proof, and the
  `AssetId` groundwork — cook assigns stable ids into cooked scenes and
  manifests, scheme coordinated with the editor branch.
  *Gate: clean checkout + dev build + run = correct render with no manual
  cook step; second run hits the cooked cache (measured); a cooked scene
  resolves every ref by id with path as fallback; normal-map (BC5) and
  packed-ORM fixtures cook to their tagged formats and round-trip the
  texture path.*
- **Stage 5 — skeletal assets (Decisions J, M, N).** glTF skin/animation
  import → `.sskel` + `.skmesh` (the new `SkinnedMesh` type over the shared
  `MeshGeometry` core, with the Decision M skinning stream) + `.sanim`,
  skeleton / clip / skinned-mesh caches, refcount chain (mesh→skeleton,
  clip→skeleton), and the Decision N asset-side guarantees (cook-resolved
  joint indices, normalized weights, joint count in the header).
  *Gate: an animated character source imports clean to all three artifact
  kinds; caches round-trip them; releasing the last reference frees the
  whole chain. Runtime playback is explicitly not gated here — that is the
  animation runtime plan's first gate.*
- **Stage 6 — hot reload (Decision H).** Watcher + recook + slot-swap for
  textures, meshes, materials. *Gate: edit a PNG while CubeDemo runs, see it
  next frame-ish, zero handle invalidation, deletion queue clean.*
- **Deferred, with their triggers:** LRU graveyard (room-ping-pong profile,
  Decision G), pack files (shipping target, Decision I), transfer-queue
  uploads (drain-budget profile, inherited ledger #3), chunked commits
  (single commit > budget, Decision C), clip storage/compression (animation
  runtime plan, Decision J), the skinning GPU path choice (animation
  runtime plan, criteria named in Decision N), PBR shading itself (render
  ladder plan — Decision L ships the data, not the lighting), streamed
  audio sources (audio plan, Decision F), and the forecast asset types
  (Decision O — each triggered by the runtime plan that owns it:
  templates/data tables by the gameplay-data plan, collision shapes by the
  physics plan, navmesh by the navigation plan, string tables by the UI
  plan).

## Stage 1 status (2026-06-11)

Landed, test-verified (707 tests green; 13 new in
`test/core/MaterialAssetTests.cpp`):

- `render/Material.h` — the runtime material is the full Decision L PBR
  model: four descriptor-index slots (`UINT32_MAX` = neutral), factor
  fields, `MaterialAlphaMode` + cutoff. The forward shader consumes the
  base-color factor and texture only, as Decision L specifies.
- `assets/material/MaterialFormat.h` + `MaterialLoader.{h,cpp}` — the
  `.smat` JSON parser: pure functions (no logging, no engine state),
  full Decision L schema, **unknown keys are errors** (a typo that silently
  falls back to a neutral default is the failure mode that fights the
  developer).
- Material→texture refcounts ride `LifetimeHandle`'s type-erased
  `ILifetimeOwner`: `MaterialEntry` owns `TextureCacheHandle`s (the alias
  moved to `render/TextureHandle.h` so it is backend-free), `OnFree`
  releases them, and the release chain is tested headlessly with a counting
  fake — no GPU in the test.
- `AssetSystem` gained `LoadTexture` (with an `srgb` parameter that exists
  only until usage-tagged `.stex` replaces it) and the File branch of
  `LoadMaterial`: parse, resolve slots to bindless indices, register with
  owned references. `alpha_mode: blend` warns and renders opaque, per
  Decision L. A missing `TextureCache` (headless tests) degrades to neutral
  slots instead of failing.
- `RuntimeAssets` owns a `TextureCache`, declared before `Materials`
  because destruction order is the release chain's correctness condition.
- Scanner maps `.png` → Texture as an explicitly-commented Stage 1 dev
  convenience (replaced by cooked `.stex` in Stage 4).
- CubeDemo: zero procedural registration. `ScanAssetsDirectory` at startup;
  three committed `.smat` files (red references a checker PNG, exercising
  the texture chain); `cube.smesh` is generated at build time by a
  `GenerateCubeDemoAssets` tool target — the seed of the Stage 4 cook step,
  and regeneration keeps the bytes in sync when the vertex format moves
  (Decision M). Verified end to end: scan registers 5 records, the scene
  loads through `.smesh` + `.smat` + PNG with zero errors under llvmpipe.

Deliberately not done, with reasons: no `.stex` yet (Stage 4); no
normal/ORM/emissive shader use or PBR lighting (the render ladder owns
those). The zone-level release-chain assertion is covered at cache level
(component-trait release was already tested; the new link — material frees
texture — is what the new tests pin).

## Stage 2 status (2026-06-11)

Landed, test-verified (719 tests green; 12 new in
`test/core/AssetLoaderTests.cpp`; CubeDemo verified unchanged on the
recomposed path):

- `core/assets/AssetSource.h` — the Decision I byte seam: `IAssetSource`,
  `FileAssetSource` (the v1 open-file implementation), and
  `ReadAssetBytes(record)` resolving `FilePath` with virtual-path fallback.
  Tests drive loaders through a `MemoryAssetSource` — no filesystem, no
  threads.
- `core/assets/AssetStager.h` — the Decision C contract: `AssetStaging`
  (record + type-erased `std::any` payload + error string), `IAssetStager`
  with the `LoadStaged` (task-thread, pure, errors-not-logs) / `Commit`
  (owner-thread, logs) split. Each loader also exposes a typed
  `CommitTyped` returning its handle; the virtual `Commit` wraps it for
  the heterogeneous driver Stage 3 needs.
- Three implementations: `StaticMeshAssetLoader` (payload `StaticMeshData`),
  `TextureAssetLoader` (payload `Image`; the srgb parameter lives on a typed
  overload, and the generic driver-facing overload assumes sRGB until
  `.stex` usage tags), and `MaterialAssetLoader` (payload
  `MaterialDescription`; slot resolution and the Blend warning moved here
  from `AssetSystem`). Materials are the first payload that references other
  assets — its commit loads textures through the front door, which the
  manifest path will have pre-staged (Decision O said this shape recurs).
- `AssetSystem` File branches are now literally dedup-check + `LoadStaged` +
  `CommitTyped` back-to-back — the sync path *is* the async path's two
  halves on one thread. `StaticMeshFileLoader` left `AssetSystem`; it lives
  inside the mesh loader now.
- `core/assets/AssetInFlightTable.h` — owner-thread coalescing bookkeeping
  (`Begin` → Started/Joined, `Finish` → requester count for retains).
  Built and tested standalone; deliberately not wired into `AssetSystem`,
  because the synchronous path has no in-flight window — Stage 3's
  manifest-driven loads are its first consumer.
- Gate honesty: mesh and texture *commit* halves need a GPU, so the
  zero-thread suite covers their stage halves (including malformed-bytes
  failures and a payload-type-mismatch contract test) plus clean null-cache
  commit failure; the material loader round-trips fully headless. Sync
  behavior is pinned by the Stage 1 tests passing unchanged.

## Stage 3 status (2026-06-11)

Landed, test-verified (731 tests green; 12 new across
`test/runtime/AssetPreloadTests.cpp` and the reshaped in-flight-table tests;
new tests TSan-clean including the threaded smoke). This closes the headline
deferral from the jobs plan: a zone's assets stream through the async lane,
and the zone attaches only when they are resident.

- `core/assets/AssetManifest.{h,cpp}` — `CollectAssetPaths` walks any JSON
  document for `asset://` strings, deliberately schema-agnostic: a future
  component that serializes an asset ref as a path string is covered
  without this code knowing it exists (the Decision O discipline). Manifest
  entries are paths only; the type always comes from the registry record,
  so the manifest can never contradict the registry.
- `assets/runtime/AssetPreloader.{h,cpp}` — the manifest driver: dedup against
  caches (through the kind's `IAssetStore`), coalescing against loads already
  in flight (the Stage 2 table, reshaped to carry waiters — its first consumer
  revealed that counting alone was the wrong API), `LoadStaged` on task
  threads, commit at the drain point, where every commit is individually
  metered by the existing `AsyncCommitBudgetMs`. **Commit order follows
  `AssetStaging::Dependencies`**: a staged payload whose declared dependencies
  are not resident waits, its dependencies are requested through the same
  path, and it commits once they land. A material therefore resolves its
  texture refs against warm caches because it *said* it needed them, not
  because the driver knows what a material is. Edges are cycle-checked before
  they are recorded, so a mutually-referencing pair fails both loads instead
  of deadlocking.
- `AssetPreload` — the per-request tracker. Its handles keep assets alive
  (and deduplicated) between commit and the moment the zone is attached,
  which then takes them for as long as it stays. Failures are advisory and count toward
  completion — preload is an optimization; correctness always rests on the
  synchronous fallback.
- `AsyncZoneLoader::BeginLoadScene` attaches a zone once the assets its scene
  names have landed: still at the drain point, still owner-thread, fired by
  the preload's last asset commit. An asset that fails counts as landed, so a
  preload can never wedge a zone. `CancelLoad` works at any point before the
  zone attaches.
- Manifest emission lives in `GenerateCubeDemoAssets` (the proto-cook):
  scene refs plus one level of `.smat` indirection, the same
  `CollectAssetPaths` walk for both. CubeDemo loads its zone with
  `BeginLoadScene` — verified end to end with
  zero errors and zero fallback warnings; all five assets (mesh, three
  materials, the texture pulled in transitively through `red.smat`) stream
  through the async lane before the zone attaches.
- Gate honesty: the ordering, coalescing, refcount-exactness (entries free
  when the last holder releases), deferral, and cancellation properties are
  pinned by zero-thread deterministic tests. The wall-clock half of the gate
  (zero missed fixed ticks while streaming a textured multi-mesh room over a
  *running* game, dormant preload invisible to frame spans) needs a second
  room and frame instrumentation — CubeDemo has one zone loaded at startup.
  The mechanism for that measurement exists (FrameTrace, the Stage B missed-
  tick criterion); the measurement itself is owed when multi-room content
  exists, and the doc will record it then.

## Stage 4 status (2026-06-11 — 2026-06-12, complete)

Stage 4 is the widest stage and lands as five gated sub-stages:
**4a** foundations (content hashing, cooked cache, import-on-demand), **4b** `.stex` + texture cook (Decisions E, L),
**4c** mesh (tangents, glTF/cgltf, MikkTSpace, headless Blender —
Decisions B, M), **4d** audio (WAV/OGG importers, `AssetSystem`
registration — Decision F), **4e** AssetId groundwork (Decision A; scheme:
a persisted id map maintained by the cook — new assets get an id at first
sight, renames keep theirs via the map).

One inventory correction discovered entering the stage: `AudioClipCache`
already sits on the `AssetCache` CRTP base, so 4d is registration plus an
`IAssetStager` and OGG support — the "migration" half of the Decision F
proof is already done.

### Stage 4a — foundations (landed)

Test-verified (753 tests green; 22 new across
`test/core/ContentHashTests.cpp` and `test/core/AssetImportTests.cpp`):

- `core/hash/ContentHash.h` — `HashBytes64` (XXH64, implemented in-tree,
  ~130 lines; pinned against published reference vectors) and
  `HashFileContents`. Explicitly non-cryptographic; little-endian assumed
  (the cooked cache is per-checkout, not distributed).
- `ScanAssetsDirectory` now fills `AssetRecord::ContentHash` — the one
  shared mechanism Decisions B and H both key off — and skips the
  `.cooked/` directory (`kCookedCacheDirName`): cooked artifacts register
  under cook-assigned virtual paths, never by extension discovery.
- `assets/cook/CookedCache.{h,cpp}` — the cooked-cache index at
  `<assets-root>/.cooked/index.json`, keyed source-relative-path →
  (source hash, **set of artifacts**) per Decision B. Hashes serialize as
  hex strings (JSON numbers are doubles); serialization is sorted for
  deterministic diffs; a corrupt index is a cold cache, never an error.
- `assets/cook/AssetImporter.h` — the importer contract, mirroring
  Decision C's stage half: pure (bytes in via `ImportInput`, artifacts out
  via the `ICookOutputWriter` seam — tests run importers against memory),
  errors-not-logs, one source → many artifacts. Plus
  `AssetImporterRegistry` (extension → importer, owner-thread, duplicate
  claims rejected).
- `assets/cook/ImportOnDemand.{h,cpp}` — the Decision B dev-build driver:
  walk sources by importer extension, hash, serve fresh entries from the
  cooked cache (artifact files verified on disk), re-import on miss/stale,
  register every artifact with the registry. Artifacts must land under
  `.cooked/` — the driver rejects escapes. Per-source failures are logged
  and isolated; the return value stays strict for tools and tests.
- The cook and its third-party code (cgltf, MikkTSpace, bc7enc) are now a library of
  their own, `sencha_cook`: `docs/assets/architecture.md`, "The cook is a library".
- Gate: cold cache imports and registers; warm cache provably skips the
  importer (invocation-counted); changed source bytes and deleted artifacts
  both recook; corrupt index recooks everything; escape and failure paths
  pinned. No consumer is wired yet — CubeDemo still scans runtime formats
  directly; the first real importer (4b) flips it.

### Stage 4b — `.stex` + texture cook (landed)

Test-verified (764 tests green; 11 new in `test/core/TextureAssetTests.cpp`,
TSan-clean), Decisions E and L made real:

- `assets/texture/TextureData.{h,cpp}` — the widened upload seam: format-tagged,
  usage-tagged, mip-tabled CPU texture, backend-free. BC4/BC5/BC7(/sRGB)
  are first-class alongside RGBA8 from v1, and `ValidateTextureData` pins
  the structural invariants (contiguous mips, halving extents, exact blob
  coverage) so a malformed container is rejected, never patched.
- `assets/texture/TextureFormat.h` + `TextureLoader` + `TextureSerializer`
  — the `.stex` container and its pure read/write halves. The BC fixture
  rides the suite from this first commit: hand-built BC7_SRGB and BC5
  chains round-trip the serializer, so the compressed path can never rot
  into a de-facto RGBA8 assumption.
- `assets/cook/TextureCook.{h,cpp}` — the cook
  owns mip generation and BC compression; the runtime never generates mips
  for cooked content. Downsampling is colorspace-correct (the test pins
  linear-space averaging: a black/white checker mips to ~188, not the naive
  128) and normal maps renormalize per level (pinned: averaged tilted
  normals snap back to unit length). Usage comes from the
  authoring-convention stem suffix (`_n`, `_orm`, `_emissive`, `_mask`), and
  maps to the Decision L format table: BaseColor/Emissive -> BC7_SRGB,
  Normal -> BC5, ORM/LinearData -> BC7. `PngTextureImporter` emits the
  artifact under the **source's virtual path** — authored references never
  churn when the cooked format evolves.
  `SvgTextureImporter` cooks `.svg` vector art the same way: `RasterizeSvg`
  (nanosvg, the one SVG rasterizer, cook-only) draws it 64 px tall, and it is
  kept uncompressed with a full mip chain, because block encoding smears the
  edges icons are made of. White art stays white; a document tints it.
- Runtime consumption: `VulkanImageService::UploadMips` (one staging pass,
  per-level copy regions, explicit chains only — it rejects GenerateMips
  images), `TextureCache::CreateFromTextureData` with the BC VkFormat
  mapping, and `TextureAssetLoader` now **sniffs container magic instead of
  trusting extensions** — a cooked artifact keeps its `.png` path while
  serving `.stex` bytes. The `srgb` parameter now applies only to loose
  image bytes; cooked textures carry their own tags.
- The scanner's Stage 1 `.png → Texture` mapping retired on schedule:
  source formats reach the registry only through import-on-demand. CubeDemo
  runs `ImportAssetsOnDemand` (PNG importer registered) before the scan.
- Verified end to end under llvmpipe: cold run cooks the checker PNG into
  `.cooked/textures/dev/checker.png.stex` and streams the 5-mip chain
  through the async lane and `UploadMips` with zero errors; warm run serves
  from the cooked cache without invoking the importer.
- Known limits, recorded: LinearData currently cooks to BC7 because PNG
  decode always yields RGBA; the "BC4 by channel count" branch waits for a
  source format or metadata that preserves channel count. The renderer's
  4b validation slice samples base color only; normal/ORM/emissive sampling
  and PBR lighting remain render-ladder work.

### Stage 4c — mesh cook (landed)

Test-verified (782 tests green; 14 new in `test/core/MeshCookTests.cpp`, all
zero-thread except the one that deliberately shells out to real Blender and
skips where it isn't installed). Decisions B and M made real:

- **The Decision M vertex bump, taken once:** `StaticMeshVertex` grew
  `Vec4 Tangent` (xyz + handedness sign, the glTF convention; 32 → 48
  bytes), `.smesh` moved to version 2 (`kSmeshFormatVersion`), and the
  loader rejects any other version — there was no v1 content to migrate:
  the dev cube regenerates at build time, cooked meshes recook. Validation
  now pins the invariant every producer must meet: finite tangent, w
  exactly ±1 (`MeshCook.LoaderRejectsVersionOneSmesh` pins the version
  gate). The forward pipeline carries tangents via the binding stride but
  declares no attribute until a shader consumes them — the validation
  layer warns on attributes shaders ignore, and normal mapping is
  render-ladder work.
- `assets/cook/MeshCook.{h,cpp}` — the one glTF
  import path: cgltf (v1.15, single-header, the stb precedent) parses
  `.glb`/`.gltf`; each glTF mesh becomes a `StaticMeshData` with
  primitives as sections (`MaterialSlot` = primitive ordinal), geometry in
  mesh-local space. Sources were self-contained (.glb or data: URI
  buffers) until a `.gltf` could name its `.bin` files: they are now read
  through the driver and kept in the cooked entry's additional sources, so
  a sibling that changes without the source still recooks it.
- **Tangents, three ways, every cooked vertex covered:** authored TANGENT
  streams pass through (w snapped to ±1 — normalization is the cook's
  job), sources with UVs get MikkTSpace (pinned commit, cook-only dep;
  de-index → generate → re-weld exact duplicates so flat geometry doesn't
  triple its vertex count; a skinned vertex's influence rides with it and
  is part of what a duplicate must match), and UV-less sources get a deterministic
  normal-derived basis. The MikkTSpace handedness is pinned by test: a +Z
  quad with U along +X must yield T = +X, w = +1.
- **Artifact naming** (superseded by the import contract under Decision B:
  names now come from nodes and skins): a single-mesh source keeps the source's virtual
  path (`asset://meshes/torus.glb` serves `.smesh` bytes — the texture-
  cook precedent; the loader already sniffs bytes, not extensions). A
  multi-mesh source emits `asset://<source>#<mesh-name>` per mesh — `#`
  cannot appear in scanned file paths, so cooked names never collide with
  real files. Caveat recorded: splitting a one-mesh file into several
  renames its artifact from `<source>` to `<source>#<name>`.
- `assets/cook/BlendCook.{h,cpp}` — the `.blend` front end: headless
  Blender (`--background --factory-startup --python-expr`, executable
  overridable via `SENCHA_BLENDER`) exports a temp `.glb`, which funnels
  through the glTF path under the `.blend` source's own virtual path.
  Blender is a dev-machine dependency of this importer only (the
  glslang/MikkTSpace never-ships rule); a machine without it fails just
  the `.blend` sources, isolated per source by the driver. This is the
  one importer that cannot be pure (temp file + subprocess by nature);
  everything after the export is the shared pure path. Verified against
  real Blender 5.1: factory default scene → one welded cube artifact.
- CubeDemo exercises the chain end to end: a committed `torus.glb`
  (UV'd, no authored tangents — the MikkTSpace path) joined the scene
  with the red material. Verified under llvmpipe: cold run cooks PNG +
  glb and streams all six manifest assets through the async lane with
  zero errors and zero fallback warnings; warm run serves both from the
  cooked cache without invoking an importer.
- Deliberately not done, with reasons: no node-transform baking (since
  reversed: the cook now bakes node placement, see the import contract under
  Decision B), no
  material/skin/animation extraction from glTF (materials are authored
  `.smat`; skins/clips are Stage 5, where the multi-artifact keying
  built in 4a starts paying), and glTF primitives without NORMAL are
  rejected rather than computed — re-export is cheap, silent normal
  generation is a data-quality lie.

### Stage 4d — audio (landed)

Test-verified (799 tests green; 17 new across `test/core/AudioAssetTests.cpp`
and the preload suite, TSan-clean). Decision F made real — and the
extensibility proof came in cheap: the whole type is one container, one
loader, one importer, and switch-case additions; no contract needed bending.

- `assets/audio_clip/AudioClipFormat.h` + `AudioClipSerializer.{h,cpp}` —
  the `.sclip` container: fixed header (magic, version, rate, channels,
  sample count) + interleaved Sint16 PCM. Decode happens at cook; the
  runtime parse is a validated copy, which is what makes the audio stage
  half pure. Read/write halves are pure functions; bounds checks compare
  counts, not byte products, so a crafted header can't overflow past them.
  The container carries *clips* only — the Decision F streamed-music
  boundary is restated in the header so it doesn't erode silently.
- `AudioClipAssetLoader` — the staged contract, and the first loader whose
  round trip is fully headless (no GPU half): stage sniffs container magic
  (cooked artifacts keep their `.wav` virtual paths, the 4b precedent) and
  falls back to in-memory WAV decode for loose bytes; commit registers
  with `AudioClipCache`.
- `AudioClipCache` lost its file IO (Decision I): `OnLoad` no longer
  touches the filesystem — `Acquire` resolves registered entries only, so
  it doubles as the never-loads `TryAcquire`. `Register`/`Find`/`GetName`
  joined the surface; `LoadAudioClipFromFile` became
  `LoadAudioClipFromWavBytes` (bytes in, clip out — shared by the runtime
  fallback and the WAV importer).
- `AssetSystem` gained `LoadAudioClip`/`TryAcquireAudioClip`/
  `ReleaseAudioClip` and routes `AssetType::Audio` through `LoaderFor`;
  `RuntimeAssets` owns an `AudioClipCache`; a clip declares no staging
  dependencies (audio is leaf data — nothing resolves refs against it at
  commit), so it commits in the round it stages; the `.sclip` extension is
  registered on the Audio kind.
- `assets/cook/AudioCook.{h,cpp}` — one
  `AudioClipImporter` for `.wav` and `.ogg`, emitting `.sclip` under the
  source's virtual path. OGG decode is stb_vorbis (single-TU inclusion
  from the already-pinned stb checkout — no new dependency); WAV decode is
  the shared SDL path. No resampling: clips keep the source rate and
  `AudioService` resamples on playback, as before.
- AudioTest is the end-to-end proof, migrated to the front door: cook
  `assets/sampleSound.wav` → scan → `AssetSystem::LoadAudioClip` →
  playback through the existing cache `Get`. Verified headless (dummy SDL
  drivers): cold run cooks one artifact; warm run serves from the cooked
  cache without invoking the importer.
- Gate honesty: the OGG fixture is a committed 1024-frame sine encoded
  once with libvorbis (`test/core/AudioOggFixture.h`) — vorbis is lossy,
  so its tests pin rate/channels/duration and waveform amplitude, never
  exact samples; the WAV path *is* byte-exact and tested as such. No
  scene component references audio yet, so manifest-driven audio preload
  is exercised by direct preloader tests rather than a demo scene, pinned
  headless alongside the existing suite.

### Stage 4e — AssetId groundwork (landed, 2026-06-12)

Test-verified (826 tests green; 19 new across `test/core/AssetIdTests.cpp`,
the manifest suite, and `test/runtime/SceneSerializerTests.cpp`, all
zero-thread deterministic). Decision A made real; Stage 4 closes with it.

- `core/assets/AssetId.h` — the stable identity: 64-bit, zero invalid,
  16-digit lowercase hex in text formats (the cooked-index rule: JSON
  numbers cannot carry 64 bits). The strict parse rejects anything a
  re-format would not reproduce.
- `core/assets/AssetIdMap.{h,cpp}` — the persisted id map, at
  `<assets-root>/asset_ids.json`, **meant to be committed**: path →
  (id, last-seen content hash). First sight mints the id from the path
  hash — deterministic, so two branches adding the same asset agree and
  committed maps merge cleanly — probing past collisions with a salt;
  renames inherit: an unmapped path whose content hash matches a dead
  entry takes that entry's id and retires it. The cook is the only
  writer; a corrupt map **fails the cook** rather than silently
  re-minting (a lost map costs rename history, not correctness).
  Serialization sorts by path for deterministic diffs.
- Registry and front door: `AssetRecord` carries an `Id` (never part of
  registration or equivalence — `ApplyAssetIds` binds ids after import +
  scan, with conflicts rejected loudly), `FindById` joins `FindByPath`,
  and `AssetSystem::ResolveRefPath(id, fallbackPath, type)` is the one
  resolution rule: a known id yields the record's *current* path — which
  is what makes a stamped ref survive a rename its path predates — and
  anything else falls back to the stamped path. Type mismatches log and
  fall back rather than mis-load.
- Scene refs grew a third accepted form: `{"id": "<hex>", "path": ...}`,
  alongside bare path strings (authored) and the legacy `{type, path}`
  object. **Authored scenes are untouched** — saves still write bare
  paths, so the editor's save → load round trip is exactly as before;
  the stamped form is cook output only. The cook stamps refs via a
  schema-agnostic walk (`StampAssetRefIds` — unmapped refs stay plain
  strings) before compiling the scene into its binary `.smap`, whose
  dependency table replaces the old manifest sidecar.
- Manifest version 2: entries are `{id, path}` objects (id optional),
  version-1 path-string manifests still parse, and `ResolveManifestPaths`
  feeds the preloader id-first. CubeDemo loads the cooked scene with
  authored fallback, applies the id map after the scan, and resolves its
  manifest through ids — verified end to end under llvmpipe with zero
  errors and zero fallback warnings; the demo's `asset_ids.json` is
  committed and the cook is provably idempotent over it (re-running
  writes nothing).
- One collision surfaced and resolved: `core/identity/Id.h` had a
  pre-existing 32-bit `AssetId` used by the audio runtime as a voice
  diagnostic token (it wrapped a *cache-handle index*, not an asset
  identity). It is now `AudioClipKey` in `audio/AudioVoice.h`; the
  identity header keeps `TypeId`/`PersistentEntityId` and points at the
  real `AssetId`. The same sweep fixed a latent ODR hazard in
  `SerializationTests.cpp`, whose file-scope stand-in id types now live
  in an anonymous namespace.
- Gate honesty: "resolves by id with path as fallback" is pinned at all
  three levels headlessly — codec (stamped ref loads through a rename,
  unknown id falls back, malformed id fails loudly), manifest
  (`ResolvePathsPrefersIdOverStalePath`), and front door
  (`ResolveRefPathPrefersIdAndFallsBackToPath`). Two recorded limits:
  ids exist only for assets a cooked scene/manifest references — cooked
  artifacts nobody references yet get theirs at first reference, and
  moving id assignment into the real cook driver is `sencha-cook`'s job
  when it materializes; and the demo regenerates its map in the build
  tree, so rename inheritance across a *clean* checkout rests on the
  committed map (the real-game workflow), not on build-dir state.

## Stage 5 status (2026-06-13, landed)

Test-verified (840 tests green; 14 new across
`test/core/SkeletalAssetTests.cpp` and `test/core/SkeletalCookTests.cpp`,
TSan-clean; CubeDemo verified unchanged on the refactored type system).
Decisions J, M, N made real on the asset side — and the static/skinned
mesh type split (the Decision J revision above) was taken here.

- **Formats.** `anim/Skeleton.h` (`SkeletonData`: topologically ordered
  joints, bind TRS, inverse-bind matrices, `kMaxSkeletonJoints` cap) and
  `anim/AnimationClip.h` (`AnimationClipData`: per-joint keyframed tracks,
  linear/step interpolation, skeleton ref). Both have pure validators that
  the runtime enforces rather than fixes. `.sskel` and `.sanim` are pure
  read/write container pairs (the `.sclip` precedent), each re-validating on
  load so a malformed container is rejected, never patched.
- **The mesh type split.** `MeshGeometry` is the shared geometry core;
  `StaticMeshData` is renamed to it, `SkinnedMeshData` embeds it plus a
  `MeshSkinning` stream (joint indices `u16×4` + weights `unorm8×4`
  normalized to sum 255, the Decision M separate stream) and a skeleton
  ref. `AssetType::SkinnedMesh` and the `.skmesh` extension make the kind
  path-level. One binary container (SMSH) still serves both via a
  skinned-flag bit and an optional trailing chunk; `MeshSerializer`
  and `MeshLoader.h` own it, and the typed load functions reject a
  cross-kind read (a skinned file through the static path or vice versa).
  Geometry GPU upload is the shared `UploadMeshGeometryToGpu`; the
  `.smesh`-version-3 bump (skinning-capable header) and the cooked-cache
  index bump to 3 force a clean recook of existing content.
- **Caches and the refcount chains.** `SkeletonCache` and
  `AnimationClipCache` are CPU-side (the `MaterialCache` CRTP pattern);
  `SkinnedMeshCache` is distinct from `StaticMeshCache` and holds the
  skeleton ref + CPU skinning stream. Both the clip→skeleton and
  mesh→skeleton chains use the `MaterialEntry`→`OwnedTextures` RAII
  composition: releasing the last clip or skinned mesh frees the whole
  chain, and a skeleton shared by several holders survives until the last
  releases (pinned headless in `AnimationClipCache.*` tests).
- **The cook, one glTF path.** `ImportGltfScene` parses once and emits
  skeletons (one per skin, joints topologically reordered with a
  skin-local→skeleton-local remap), skinned meshes (influences remapped to
  skeleton-local, weights normalized, joint count recorded — Decision N's
  asset-side guarantees), and animations (node targets resolved to skeleton
  joints, cubic-spline rejected). `GltfMeshImporter` emits `.sskel` +
  `.skmesh` + `.sanim` artifacts under the source's `#`-suffixed family,
  with the skinned mesh and clips referencing the skeleton artifact by path;
  `.blend` inherits all of it through the existing headless-Blender front
  end.
- **No silent partial cooking.** Where one glTF asset is ambiguous about
  which single skeleton an artifact should bind to, the cook rejects with a
  pointed error rather than honoring the first match and dropping the rest:
  an animation whose channels target joints across more than one skin is
  refused (split per skeleton or re-export). A mesh instanced with more than
  one skin was refused too; each skin now has its own model, so such a mesh
  joins both. Skinned primitives must likewise carry authored
  tangents (or be UV-less): MikkTSpace's de-index/reweld would desync the
  influence stream, so the cook asks for a tangent re-export rather than
  corrupt it. All three are in the spirit of the existing "reject missing
  NORMAL / external buffers / cubic spline" stance — fail loud, never
  half-right.
- **Gate honesty.** "An animated character source imports clean to all
  three artifact kinds; caches round-trip them; releasing the last
  reference frees the whole chain" is pinned: the cook fixture (a
  hand-built skinned, animated glTF) extracts and emits all three kinds and
  round-trips each back through the runtime loaders, and the chain tests
  pin the refcount freeing. Runtime playback is explicitly **not** gated
  here — the animation-runtime plan owns pose evaluation, the GPU skinning
  path choice (Decision N), and the `SkinnedMeshComponent` + render
  pipeline. Skeletal assets are async-preloaded: a clip and a skinned mesh
  each declare their skeleton in `AssetStaging::Dependencies`, so the driver
  commits the skeleton first and the dependent never inline-loads one that is
  also pending in the same drain (the double-release that previously kept
  them off the async lane). One recorded gap remains: the mesh→skeleton
  chain's GPU-commit half is exercised by the cook + future demo rather than
  headless (the `StaticMeshCache`/4c precedent: GPU-commit halves are not
  headless-testable).
- **Dependency hygiene.** `IsValidAssetPath` moved to a dependency-neutral
  `core/assets/AssetPath.h`, so the low-level mesh and animation data
  validators check skeleton/texture path well-formedness without reaching
  up into `AssetRegistry`'s shape. `AssetRegistry.h` re-exports it for its
  own callers.
- **Two scaling considerations recorded, deliberately not acted on yet**
  (both reviewed and judged premature — acting now trades real legibility
  for speculative structure):
  - *`AssetSystem` per-type plumbing.* Each asset type adds a cache
    pointer, a loader member, `Load*`/`TryAcquire*`/`Release*`/`GetPathFor*`
    forwards, and `LoaderFor` switch arms. Still explicit and readable, but
    the repetition is visible. Before many more types (or skeletal async
    preload) land, an `AssetTypeOps` traits/table layer could centralize
    the plumbing — deferred until the repetition outweighs the indirection
    a table would add.
  - *Shared mesh infrastructure folder home.* `MeshGeometry`,
    `MeshSerializer`, `MeshLoader`, `MeshValidation`, and `GpuStaticMesh`
    are shared by static and skinned meshes but still sit under
    `*/static_mesh/`, which under-states their shared ownership. The honest
    end state is `render/mesh/` + `assets/mesh/` for the shared core
    (with `GpuStaticMesh` → `GpuMesh`, and the vertex/section types renamed
    off the `Static` prefix), leaving truly static-only pieces behind. That
    is a focused rename pass worth its own change, not a rider on this one.

## Stage 6 status (2026-06-13 — 2026-06-14, complete)

Hot reload (Decision H) landed as three gated sub-stages, all in
the cook library. The execution
plan is `docs/assets/stage6-hot-reload-plan.md`; this is the rollup. The
non-negotiable invariant held throughout: **a reload never changes a
handle** — it swaps the *contents* of an existing cache slot (same index,
generation, refcount, bindless descriptor index) and retires the old GPU
resource through `VulkanDeletionQueueService`, so every live component handle
is valid across the swap. The feature is purely additive: with the watcher
off, behavior is byte-identical.

The split, proven once and reused: a **detection half**
(`AssetSourceWatcher` — polls watched source files by mtime, confirms with a
content hash so touch-only saves are ignored, throttled ~300 ms) and a
**reaction half** (`AssetHotReloader` — re-cooks the changed source, stages
an async decode through the type's existing `LoadStaged`, and swaps the
resident slot at the drain point via a new per-type `CommitReload` →
`ReloadInPlace`). Each cache's `ReloadInPlace` and each loader's
`CommitReload` are small and symmetric with the create/register path they
mirror; the old resource is enqueued (never destroyed inline) inside
`ReloadInPlace`.

- **6a — textures** (2026-06-13, with the handle-unification commit).
  `VulkanDescriptorCache::UpdateSampledImage` rewrites the bindless slot in
  place (the set was already `UPDATE_AFTER_BIND`), so the texture's descriptor
  index — and therefore every material pointing at it — is unaffected by the
  swap. `TextureCache::ReloadInPlace`, `TextureAssetLoader::CommitReload`,
  `ReimportOneSource`. *Gate: overwriting `checker.png` while CubeDemo runs
  swaps the cube's texture in place, red material untouched, validation layer
  clean.*
- **6b — static meshes** (2026-06-14). `StaticMeshCache::ReloadInPlace`
  (upload new geometry, retire old buffers through the deletion queue via the
  already-deferred `DestroyGpuMesh`, adopt the new `GpuStaticMesh`),
  `StaticMeshAssetLoader::CommitReload`, watcher learns `.glb/.gltf/.blend`,
  the `StaticMesh` arm of `StageReload`. *Gate met under the validation layer:
  overwriting `torus.glb` with another valid glTF re-imports through cgltf to
  fresh `.smesh` geometry and swaps the live buffers — same handle, old
  buffers deferred, zero validation output.*
- **6c — materials** (2026-06-14). `MaterialCache::ReloadInPlace` (replace
  value + owned texture refs; the old `OwnedTextures` vector releasing on
  assignment *is* the texture-ref handoff — no GPU resource of its own), the
  description→`Material` resolution factored into
  `MaterialAssetLoader::ResolveDescription` so create and reload share it, and
  `MaterialAssetLoader::CommitReload`. Materials are an **authored runtime
  format with no importer**, so `AssetHotReloader::ReloadSource` branches:
  any source whose extension no importer claims (`.smat`) skips the cook step
  and resolves directly by virtual path, swapping only the resident entry.
  *Gate met under the validation layer: editing `red.smat`'s base color
  updates the cube live, re-resolving texture slots and releasing prior refs;
  zero validation output.* The texture-ref handoff (a `.smat` repointed at a
  different texture) is pinned headless in
  `test/core/MaterialAssetTests.cpp`.

- **Gate honesty.** The GPU swap halves (texture/mesh) need a device, so they
  are covered by the live CubeDemo gate under the Vulkan validation layer (the
  4b/4c precedent), not headless; the material refcount handoff, the watcher's
  content-confirmed change detection, and `ReimportOneSource` are pinned by
  zero-thread headless tests (852 tests green). Both 6b and 6c live gates were
  driven by overwriting a source on disk while the demo ran — the poll fires
  the reload with no user input — and both produced their `reloaded …` log
  line with no validation-layer output (clean deletion queue, legal
  descriptor/buffer handling).
- **Deferred, recorded not built** (same machinery, add when a consumer
  needs it): skinned-mesh and audio-clip reload, scene/`.json` reload,
  file create/delete (topology) handling, and OS-native file watching (the
  throttled poll is sufficient at room scale).

The original open questions were answered the day the plan was written:

1. **Mesh sources: glTF 2.0 and `.blend`** — `.blend` via headless Blender in
   the cook step (dev-only dependency); runtime format stays our own
   `.smesh`. Folded into Decision B.
2. **Editor: Phase 1 is in development on a separate branch.** `AssetId`
   groundwork moved into Stage 4; id scheme to be coordinated with that
   branch. Folded into Decision A.
3. **Animation: in scope now**, asset-side (formats, import, caches); the
   animation *runtime* remains a separate future plan. New Decision J,
   new Stage 5.
4. **`.stex`: plan for compression from day 1 without hardcoding anything** —
   format-tagged container, no consumer may assume uncompressed layout, BC
   fixture in tests from the first commit. Folded into Decision E.

Still open, neither blocking Stages 1–3: the glTF parser library (cgltf
proposed — implementation detail), and everything Decision J explicitly
defers to the animation runtime plan.

## Product input record, second pass (2026-06-11)

A follow-up review asked for more depth on the texture and skeletal-asset
story. Four calls:

1. **Scope: cross into runtime where the formats force it.** The doc now
   sketches the GPU skinning seam (Decision N) and the material/shader
   implications (Decision L) — sketches, not commitments; the render ladder
   and animation runtime remain separate plans.
2. **Textures: plan the full PBR set now.** Usage-tagged `.stex`, cook-side
   mips, BC5 normals, packed ORM, and the PBR `.smat` schema — Decision L.
   Stage 1 still ships base-color-only but writes the L schema, so no
   content is ever authored twice.
3. **Vertex formats: decided now, not reserved.** Tangents in the base
   vertex (Stage 4), skinning as a separate stream (Stage 5) — Decision M.
   Vertex color and UV1 stay reserved — they have no customer.
4. **Skinning direction: kept genuinely open.** Decision N records both
   candidates, the deciding inputs, and the asset-side guarantees that hold
   under either — so the choice can be made late without re-cooking
   anything.
