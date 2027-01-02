# Asset Pipeline: Architecture Overview

This document explains what the asset pipeline classes are, why each exists,
and how they relate to each other. The planning rationale and design decisions
live in `pipeline.md`; this is the map you read when you sit down in front of
the code and need to know where things are and why.

---

## The problem

The engine has eleven asset kinds (static meshes, skinned meshes, textures,
materials, skeletons, animation clips, audio clips, scenes, data, UI packages,
fonts), and a game module can register more. Every one of them needs the same lifecycle:

1. Find the file (registry lookup).
2. Read bytes from disk or a package.
3. Decode into CPU data (mesh geometry, image pixels, JSON parse, etc.).
4. Upload to GPU or register in a CPU-side cache.
5. Deduplicate by path — loading the same asset twice returns the same handle.
6. Reference-count so the asset stays alive while anything uses it and frees
   when nothing does.
7. Free resources (GPU teardown, slot recycling) when the refcount hits zero.

On top of that, the engine streams zones asynchronously: steps 2-3 must run on
worker threads without touching engine state, and step 4 must happen on the
owner thread at a metered drain point.

Some assets reference other assets: a material references textures, a skinned
mesh references a skeleton, an animation clip references a skeleton. Those
cross-references create ordering constraints (you must load textures before
committing materials) and ownership chains (when a material frees, its texture
refs must release too).

The class count comes from solving this problem honestly across every kind.
There are 4 layers, and each layer fans out by kind where the logic is genuinely
kind-specific. Above them sits one registry describing the kinds themselves, so
the drivers that are *not* kind-specific — the content mount, the cook's listing, the
preloader, the hot reloader, the front door — read a record instead of branching on a type tag.

---

## Layer 1: Asset content

**Files:** `core/assets/AssetContent.h`, `core/assets/LooseFile.h`

| Name | Role |
|-------|------|
| `IAssetContent` | One asset's bytes, wherever its mount keeps them: `Read(out, error)`. |
| `LooseFile(path)` | Content that is a file of its own. |
| `ReadAssetBytes(record, out, error)` | What anything that wants the bytes calls; a loader through `AssetStaging::ReadBytes`. |
| `LooseFileOf(record)` | The file behind a record, for editors and hot reload. Empty when there is none. |

Each `AssetRecord` carries its own content, so a loader is given a record and
nothing else, and no loader sees a path into the filesystem. A task thread that
holds a copy of a record can read it whatever the registry does meanwhile, and so can one
that holds an asset of a package that has since been built again.

A read that fails says why. The load it was for reports that once, with the asset's path:
nothing below it logs.

---

## Content roots

**Files:** `assets/runtime/ContentRoot.h`, `assets/runtime/ContentMount.h`,
`assets/runtime/EngineContentRoot.h`

A content root is a folder of authored files with the cook's output in its `.cooked`, or a
package made of one (`pipeline.md`, "Packages"). A path that ends in `.spak` is a package and
any other is a folder; nothing else about a root says which, and nothing past
`ReadContentRoot` asks. That gives every asset the root lists and the content behind each, so
a mount, the packager and Kyusu's index of what uses what all see one list.

Development works on folders: Kyusu and a game it plays mount the project's folder, and Play
never makes a package. A shipped game mounts packages, and may mount a folder too.

**What a package only lists.** A package of one group (`pipeline.md`, "Package groups") lists
the assets the game's other groups hold. The catalog keeps those apart from what is mounted:
`Find`, `FindByPath` and `FindById` answer with one when no mount has the asset, and nothing that
goes through the mounted assets sees it. So a server that mounts `shared` alone knows that a
scene's texture is a texture it was not given. An asset of a kind the process cannot hold is
passed over, as it is on a server with every file. One of a kind it can hold fails to load, and the reason names the group.
A later mount that replaces such an asset takes its place and its id, as if it were mounted.

**The engine's own content** is `engine.spak` beside the engine's library, as a shipped game has
it, or else `share/sencha/engine.spak` beside the folder the library is in (`ShippedFolder`), as a
build tree and an installed SDK do. `SENCHA_ENGINE_CONTENT` names another root in place of it, a package or a folder,
and is taken as given: when nothing is there the mount says so, and the one that ships is not
used instead. `docs/building.md`, "Sencha's own content", has how the build makes it and how
to work on it.

An asset in a package has no file. `LooseFileOf` is empty for it, hot reload does not watch
it, and an editor that would change it says it is in a package.

---

## Mounts

**File:** `core/assets/AssetRegistry.h`

A mount is one content root: the engine's, a game's, a mod's. `AssetRegistry`
holds them in order and is the one place that says which of two assets is read.

- **The later mount is read.** The engine's content mounts first, then
  `RuntimeConfig::ContentRoots` in order, which the launch sets
  ([launch.md](../gameplay/launch.md)). Kyusu mounts the engine, the project,
  then its own UI.
- **A replacement goes by the id of what it replaces**, so a reference by id
  finds it. The id it states itself is not used. That holds whichever of the two
  registers first.
- **`AssetRecord::Overrides`** names the replaced asset by id. The replacement
  then stands at the path that asset has when the replacement registers, so a
  rename between one start and the next does not lose it. When no earlier mount
  has the id by then, it stands at its own path. The content manifest carries it; no
  authored file can state one yet.
- **Two paths in different mounts may not state one id.** The later registered is
  refused with an error, because ids travel in saves and over the network. Within
  one mount the second is given another id, with a warning.
- **An asset is not replaced by one of another kind.**
- **What is replaced is kept.** `Unregister(path, mount)` reads it again. When the
  asset dropped is the one whose id the path went by, the earliest holder left
  decides it, so a renamed asset keeps its own id: the state is the one a fresh
  start would reach.

There can be 256. A root past that is not mounted, with an error that names it, and the mounts
before it stand. A root whose manifest cannot be read keeps its place in the order, so it is not
moved over a later one when it is cooked and mounted again.

A file belongs to the innermost mount whose root holds it (`MountHolding`), so a
file an editor or a cook adds joins the right mount. A file outside every
root is in no mount (`kNoMount`), and every mount is read over it.

`content.mounts` and `content.which <path>` print this in the console.

---

## The content manifest

**Files:** `core/assets/ContentManifest.h`, `assets/cook/ContentManifestCook.h`,
`assets/runtime/ContentMount.h`

A folder's manifest, `.cooked/manifest.sidx`, lists every asset in the root, and a package
carries the same list. It is all `MountContentRoot` reads: no folder is walked, no file is hashed and no
asset is opened to find out what it is.

| An entry says | From |
|---|---|
| Path, kind, the id it states, content hash | the file, or the cook index for one that was imported |
| Which file of the root holds the bytes | |
| The format version, and for a `.scol` the version of Jolt that wrote it | the file's own header |
| A data asset's type, and whether it is abstract | its envelope |
| The id of an earlier mount's asset it replaces | nothing yet; mods will |

**The cook writes it.** `RefreshContentManifest` lists the root and writes the file when it
would differ. Whatever changes a root's cooked files calls it last: a level or world cook,
the import that runs when a project opens, a hot reload, and the clearing of leftovers. A
cook that cannot write it fails. In Kyusu `ContentRootListing` lists the project's roots again
after any frame that changed the asset registry, which is every save, new file, rename and
trashing. Two processes may list one root at once: each write replaces the whole file, the last
one stays, and Play lists after its cook and before the game starts.

A listing holds, in this order, and the first at a path is kept:

1. every authored file of a kind the game reads as it is (`.sdata`, `.smat`);
2. what the cook index says each source became, where the file is still there;
3. what else is in `.cooked`, such as a `.swmap`, which has no source in the index.

So a cooked file is listed under the name of the asset it was cooked from, and not a second
time under its own.

**A file added by hand is listed by the next cook.** A game does not look for files. Opening
the project in Kyusu, saving in Kyusu, pressing Play and `kyusu_batch --cook` all list it. A
root with no manifest mounts nothing, and the error says to cook it.

**It says what this build cannot read.** Each kind registers the versions its reader takes
(`AssetKindRegistration::Reads`, which a loader states as `kReads`). A mount compares each
entry with that and logs one error with the number of assets it cannot read and the first of
them. They are registered all the same, so loading one gives its own reason. A kind whose
files state no version, such as `.sogg`, is always taken as readable. A data asset's version
belongs to its own type and is checked when it loads.

The file is a hashed chunk file like the other cooked formats, sorted by path, and the same
content gives the same bytes on every machine.

---

## Layer 2: The staged-load contract

**Files:** `core/assets/AssetStager.h`, then one loader per type under
`assets/{type}/`

### The interface

| Class | Role |
|-------|------|
| `IAssetStager` | Abstract base with one method, `LoadStaged()`. |
| `AssetStaging` | The payload that flows between the two halves: an `AssetRecord`, a type-erased `std::any Payload`, the assets its commit depends on (`Dependencies`) and which of those it can go without (`OptionalDependencies`), the assets it was itself read from (`Sources`), and an error string. |

### The two halves

Every asset load splits into two steps:

- **`LoadStaged(record, catalog) -> AssetStaging`** — Pure CPU work. Reads
  the record's bytes, decodes them into a plain data struct (e.g. `MeshGeometry`, `Image`,
  `MaterialDescription`). Touches no engine state — no caches, no GPU, no
  services. Safe to run on any thread. Errors go into `AssetStaging::Error`
  rather than logging, because this half might not be on the owner thread.

- **`CommitTyped(staging) -> THandle`** — Owner-thread only. Takes the CPU
  payload from staging, uploads to GPU if needed, inserts into the cache,
  returns the handle. This is where engine state changes.

Only the staging half is virtual: it is the half the async driver runs against a
loader it resolved from a type tag, without knowing the type. A commit is always
issued against a loader the caller already names, and each `CommitTyped` returns
that loader's own handle type, so routing it through a type-erased virtual would
only lose the handle.

The synchronous path calls both back-to-back on the same thread. The async path
runs `LoadStaged` on a task thread and commits at the drain point. Same code,
two schedulings.

### When what was read changes before the commit

An asset still loading is not resident, so a hot reload has nothing to swap, and
the load would commit what it read before the edit. `AssetSystem::StageAsync`,
which submits every preload and reload, therefore checks at the drain:
`RecordToRestage` compares what the staging's own record and each of its
`Sources` named when it was asked for with what the registry names now. A
different file, a file that moved, a source registered since, or an edit the hot
reloader noted (`AssetRegistry::NoteContentChanged`) stages it again. The
preloader asks once more when the last dependency a staging waited for lands.
Each new stage needs a new change, so this ends when the changes do.

A scene streamed by `ScenePackageBuild` drives its own stage and does not ask.

### The concrete loaders

| Loader | Payload type | What Commit does |
|--------|-------------|------------------|
| `StaticMeshAssetLoader` | `StagedStaticMesh`: `MeshGeometry` and, with a cache to keep them, `MeshTriangles` | GPU buffer upload via `StaticMeshCache`, which keeps the triangles. |
| `SkinnedMeshAssetLoader` | `SkinnedMeshData` | GPU upload + resolves skeleton ref, holds owned `SkeletonHandle`. |
| `TextureAssetLoader` | `Image` or `TextureData` | GPU image upload + bindless descriptor slot via `TextureCache`. |
| `MaterialAssetLoader` | `MaterialDescription` | Resolves texture slots through `AssetSystem` (loads or cache-hits), registers `Material` with owned `TextureHandle`s. |
| `SkeletonAssetLoader` | `SkeletonData` | CPU-only registration in `SkeletonCache`. |
| `AnimationClipAssetLoader` | `AnimationClipData` | Resolves skeleton ref, registers with owned `SkeletonHandle`. |
| `AudioClipAssetLoader` | `AudioClip` | CPU-only registration in `AudioClipCache`. |
| `SceneAssetLoader` | `SmapContents` | Parses a cooked scene against the serializer registry; CPU-only. |
| `DataAssetLoader` | parsed data document | Validates against the registered schema, registers in `DataAssetCache`. |
| `FontFaceAssetLoader` | `FontFace` | CPU-only registration in `FontFaceCache`. Face bytes pass through; nothing is rasterised. |
| `UiPackageAssetLoader` | `UiPackage` | CPU-only registration in `UiPackageCache`. Declares the package's resource table as its staging dependencies. |

**Why one class per kind instead of a generic one?** Because the decode logic
(mesh binary deserialization vs JSON parsing vs image decompression vs audio
decoding) and the commit logic (GPU buffer upload vs GPU image upload vs
CPU-only cache insert vs resolving cross-asset refs) are genuinely different per
type. A single generic loader would just push type-specific code into callbacks
or template parameters — same total complexity, more indirection.

**Material is the interesting one:** its `Commit` calls back into `AssetSystem`
to load/resolve textures. On the sync path this may decode textures inline; on
the async path the preloader stages textures first (wave 1) so material commits
hit warm caches (wave 2). This dependency drives the two-wave design in the
preloader.

A cooked world, and a zone's collision, probes and navigation, are kinds with a name and
an extension and no loader: `RegisterListedAssetKind` registers them so the content
manifest lists them and a mount registers them. Each has one reader at a time and is never shared, so there is nothing
to cache. `StageSidecars` reads the last three beside the scene that names them, and
`LoadedLevel` reads the world (`docs/assets/pipeline.md`, "The cooked scene" and "The
cooked world").

A loader whose commit resolves references to other assets takes the front door
as a parameter (`CommitTyped(staged, assets)`); one with nothing to resolve does
not. That difference is the whole of the loader-to-front-door coupling, and
`RegisterAssetKind` picks the right call for each.

Most loaders also have a `CommitReload()` method for hot-reload (dev-only): it
swaps new data into an existing cache slot in place, so handles never change
and components see updated data through their existing references. A kind whose
loader has none simply registers no reload operation.

A reload that fails keeps the entry's last good value; when the kind can say why,
the reason lands in `AssetSystem::LoadFailures()` under the asset's path. A kind
whose values compose from other assets (data definitions that extend or include
others) also registers `ComposedFrom`, which names the resident assets composed
from a given path. The reloader uses it to reload those dependents when that
path changes, even when the changed asset is not resident itself, as an
abstract base never is.

---

## Layer 3: Caches

**Files:** `core/assets/AssetCache.h` (CRTP base), then one cache per type
scattered by domain — render caches under `render/`, GPU caches under
`graphics/vulkan/`, animation caches under `anim/`, audio under `audio/`.

### The CRTP base

`AssetCache<TDerived, THandle, TEntry>` provides all the shared machinery:

- **Generational slot pool:** Entries live in a flat vector. Freed slots go to a
  free list and get reused with a bumped generation counter. A handle is an
  `(index, generation)` pair — stale handles that point at a recycled slot are
  rejected because the generation won't match.

- **Path-based deduplication:** A `PathLookup` map ensures that loading the same
  path twice returns the same handle (with the refcount incremented).

- **Reference counting:** `Acquire()` increments, `Release()` decrements. When
  the count hits zero, `OnFree()` is called and the slot returns to the pool.

- **RAII handle integration:** Implements `ILifetimeOwner` so `Owned<THandle>`
  wrappers can automatically call `Release()` on destruction.

The derived class provides three hooks via CRTP (no virtual dispatch):

- `OnLoad(path, entry)` — populate the entry from a path.
- `OnFree(entry)` — release resources (GPU teardown, etc.).
- `IsEntryLive(entry)` — is this slot occupied?

### The concrete caches

| Cache | Entry holds | GPU? | Owns refs to |
|-------|------------|------|-------------|
| `StaticMeshCache` | `GpuStaticMesh` + `MeshTriangles` (`docs/renderer/decals.md`, "The triangles a mesh keeps") | Yes (vertex/index buffers) | Nothing |
| `SkinnedMeshCache` | `MeshGeometry` + `MeshSkinning` + `GpuStaticMesh` | Yes | `SkeletonHandle` |
| `TextureCache` | `TextureData` + Vulkan image + bindless index | Yes (GPU image) | Nothing |
| `MaterialCache` | `Material` + `vector<TextureCacheHandle>` | No | `TextureHandle`s |
| `SkeletonCache` | `SkeletonData` (joint hierarchy, bind poses) | No | Nothing |
| `AnimationClipCache` | `AnimationClipData` | No | `SkeletonHandle` |
| `AudioClipCache` | `AudioClip` (decoded PCM) | No | Nothing |
| `MaterialSetCache` | ordered `MaterialHandle` list, content-deduped | No | `MaterialHandle`s |
| `SceneCache` | `SmapContents` (parsed cooked scene) | No | Nothing |
| `DataAssetCache` | parsed data document | No | Nothing |
| `FontFaceCache` | `FontFace` (bytes + family/style/weight) | No | Nothing |
| `UiPackageCache` | `UiPackage` (markup, stylesheets, resource table) | No | Nothing — an open UI screen owns the leases, not the cache |

`MaterialSetCache` is the odd one: it is the Material kind's *list* form rather
than a kind of its own. A field that names several materials at once (a mesh's
per-slot materials) carries one interned token instead of a variable-length
array, which is what keeps the component trivially copyable.

### Refcount chains

When a cache entry owns handles into another cache, freeing the parent
automatically releases the child refs:

```
MaterialSetEntry frees  ->  releases its MaterialHandles
MaterialEntry frees     ->  releases its TextureHandles  ->  textures free if refcount hits 0
SkinnedMeshEntry frees  ->  releases its SkeletonHandle
AnimationClipEntry frees  ->  releases its SkeletonHandle
```

This is why `RuntimeAssets` declares caches in a specific order — C++
destructs members in reverse declaration order, so caches that hold refs into
other caches must be declared *after* the caches they reference (destroyed
first):

```cpp
// RuntimeAssets member order (destruction is bottom-to-top):
AssetRegistry Registry;
unique_ptr<TextureCache> Textures;  // destroyed last among caches (materials ref it)
MaterialCache Materials;            // destroyed before textures
MaterialSetCache MaterialSets;      // destroyed before materials
SkeletonCache Skeletons;            // destroyed after meshes and clips
unique_ptr<StaticMeshCache> StaticMeshes;
unique_ptr<SkinnedMeshCache> SkinnedMeshes;
AnimationClipCache AnimationClips;  // destroyed before skeletons
AudioClipCache AudioClips;
SceneCache Scenes;
DataAssetTypeRegistry DataTypes;    // schemas outlive the documents validated against them
DataSchemaRegistry DataSchemas;
DataAssetCache DataAssets;
/* private: the loaders */          // hold nothing; destroyed after the front door
AssetSystem Assets;                 // destroyed first: no registered commit or
                                    // reload can run against a dead loader or cache
```

The three caches that own GPU resources are held by pointer because a process
without graphics services does not have them. Which of them exist is decided
once, by which `RuntimeAssets` constructor ran.

---

## Layer 4: Orchestration

### `AssetKindRegistry` — what a kind is

**File:** `core/assets/AssetKindRegistry.h`

One record per kind: its name, the file extensions of its runtime form, the format
versions this build reads, its stager, its store (and list store, where it has one), and its commit and reload
operations. Registration-ordered and linear — a handful of entries, walked
rarely, iterated deterministically.

Commit and reload are registered operations rather than virtuals on
`IAssetStager` because the registration site already names the concrete loader:
its `CommitTyped` keeps returning that loader's own handle type, and only an
`AssetLease` crosses the type-erased boundary.

`Register` refuses a half-wired kind — a store without its commit, a store whose
type disagrees with the kind's, a list store without the single store it is made
of, a reload with nothing to reload into, an extension another kind claims —
because every driver downstream reads these records and trusts their shape.

Stager, store and commit are independently optional on purpose. Staging touches
no cache, so it is wired for every kind; the commit half exists only where this
process has a cache. That is what lets a dedicated server stage a mesh it can
never hold, and it is why "this process cannot hold a mesh" is a fact about the
composition rather than a load failure. An asset that names one loads without it: a dedicated server
has the particle effect whose texture it cannot hold. One that names what no content root has still fails.

### `AssetSystem` — the front door

**File:** `assets/runtime/AssetSystem.h`

The single entry point for asset operations, and generic over kind: it owns no
loader and no cache, and names no asset type of its own. Every operation takes
an `AssetType` and reads the kind record.

- **`LoadLease(path, type) -> AssetLease`** — The synchronous path. Resolves the
  path through the registry, checks the store for a dedup hit, otherwise stages
  and commits back-to-back. The returned lease is the caller's reference.

  A system that reads one data asset as its compiled type holds a
  `DataAssetLease<T>` (`assets/data/DataAssetLease.h`): it leases on first `Get`
  and reads through the cache, so a hot reload shows on the next call.

- **`TryAcquireLease(path, type)`** — Store-only lookup, never loads. The
  preloader dedups against residency with it before submitting async work.

- **`ReleaseLease(type, token, arity)`** — For a caller that kept the raw token
  rather than the lease, which is what a component field holds.

- **`InternList(type, members)` / `ListMembers(type, token)`** — The list form of
  a kind, for a field naming several assets at once.

- **`Commit` / `Reload`** — Owner-thread completion of async staging.

`AssetLease` is the scope-owning form: move-only, releases on destruction,
`Relinquish()` hands the token to a longer-lived owner without dropping the
reference. Callers that hold an asset for the length of a block hold a lease;
callers that store it in a component store the token and release it explicitly.

`LoaderFor(type)` and `Kinds()` serve the async path and the
content mount.

### `RuntimeAssets` — the owner

**File:** `assets/runtime/RuntimeAssets.h`

The engine's asset composition: the registry, every cache, the loader for each,
and the front door they all register with. Its constructor wires the
built-in kinds with `RegisterAssetKind` (`assets/runtime/RegisterAssetKind.h`),
which is also what a test uses to stand up a single kind and what a game module
follows to add one of its own.

Its other job is destruction order, described above: declaration order is the
contract, and the front door goes first.

### `AssetPreloader` — the async driver

**File:** `assets/runtime/AssetPreloader.h`

Drives manifest-sized batches of async loads. Given a list of paths (typically
from a zone's asset manifest):

1. For each path: check the cache (dedup hit?), check in-flight table
   (coalesce with an existing load?), or submit a new `LoadStaged` task.
2. **Wave 1:** leaf assets — textures, meshes, skeletons, audio. These have no
   cross-asset dependencies, so they can all load and commit independently.
3. **Wave 2:** materials. Their commits resolve texture refs through
   `AssetSystem`, which now hits warm caches from wave 1 instead of decoding
   inline.
4. When the last asset commits, fire the `OnComplete` callback. The zone loader
   uses this to run its finalize step (entity deserialization), where components
   take their own handle refs.
5. The zone takes the preload's refs (`zone/ZoneSceneAssets.h`), so what its scene
   names stays loaded until the zone goes. An entity's own refs are not enough: a
   verb may name an effect after the entity that asked for it has ended, and another
   machine may be told of it later still. A world's scene, which belongs to no zone,
   is kept the same way by `LoadedLevel` until the level unloads. A replicated
   prefab is held with what it names from when it is first resolved until the process lets
   its content go (`NetPrefabSpawner`): one for each distinct prefab, however many
   are spawned. Every prefab an ability names is resolved as content is mounted, so its first use loads nothing. `LoadSceneDependencies` is the same load, at once, for those two.

`AssetPreload` is the per-request tracker that holds the scaffold handles until the zone takes them, and
counts pending assets. `AssetInFlightTable` coalesces duplicate in-flight
requests so two zones that share an asset don't double-load it.

---

## Identity and resolution

**Files:** `core/assets/AssetRef.h`, `AssetId.h`, `AssetIdentity.h`, `AssetRefCodec.h`,
`AssetRecord.h`, `AssetCatalog.h`, `AssetRegistry.h`, `AssetPath.h`

| Class | Role |
|-------|------|
| `AssetRef` | A reference in authored or cooked data: a `Type`, the asset's `Id`, and the virtual path (`asset://...`) it was last known by. |
| `AssetRefCodec` | The one text form of a reference: a bare path, or `{"id", "path"}`. Archive and JSON front ends. |
| `AssetId` | 64-bit stable identity, carried by the asset (document header or `.meta` sidecar) and minted once from the path it first appeared at (`AssetIdOfPath`; parts by `AssetIdOfPart`). |
| `AssetIdentity` | Where an asset states its id: a document at its root, any other file in its `.meta` sidecar beside its import settings. |
| `AssetRecord` | Registry entry: type, path, content, id (stated, else its path's, bound when it registers), content hash, mount, and a data asset's type. |
| `AssetCatalog` | Every record, and how one is found: by path, by id, by a path it had before it moved, and what each mount holds. |
| `AssetRegistry` | Owns the one catalog that changes. Populated by mounting content roots. |

Resolution order (id-first with path fallback): if the ref has an id and the
registry knows it, use the registry record's current path (survives renames).
Otherwise fall back to the path in the ref.

The registry belongs to the owner thread, so a stage that needs other assets
(a data definition, for the references in it and the definitions it composes
from) is handed `AssetRegistry::CatalogSnapshot()`: a copy of the catalog the
owner takes when it asks for the stage (`IAssetStager::LoadStaged`, every caller).
The copy never changes, and its records carry their own bytes, so any thread may
find an asset in it and read it. It is made when asked for after the registry
changed; until the next change every stage shares the same one. Copying 5,000
records takes about 1.5 ms in a debug build (`DataCompositionBench`). Every host
compiles a data asset through `CompileDataAsset`, which hands the compiler paths only.

Before it compiles, a data definition is staged by `StageDataDefinition`
(`assets/data/DataDefinitionStaging.h`), the one path the runtime loader and
Kyusu share. It composes the definition over the definitions its envelope
`extends` and `includes`, validates the result, and names every error by an
envelope path with keyed elements named by key and inherited values by the
asset they came from. All of it happens in the stage, so nothing is read or
parsed when the definition commits. An `abstract` definition never loads as a value. The rules are in
`docs/assets/composition.md`.

---

## The cook is a library

`sencha_cook` (`cook/`, CMake `sencha::cook`) holds everything that turns authored
sources into what the engine loads: the importers, the level bakes, world topology
and link validation, hot reload, and the third-party code only they use (bc7enc,
cgltf, MikkTSpace, nanosvg). It links the engine. The engine includes none of its
headers and contains none of its code, which two ctests hold: `engine_layering_directions`
(rule O) and `engine_holds_no_cook`.

- It is a static library, linked by programs only: Kyusu, `kyusu_batch`, `app`, the
  tests, a game's own tools and tests. No game module links it, so a process holds one
  copy.
- It opens no window and creates no device. A cook runs on a machine with no GPU.
- `SENCHA_ENABLE_COOK` decides whether it is built, and is no compile definition of
  any target. The module ABI fingerprint is therefore the same with and without it: a
  module built in a development tree loads in a shipped engine of the same source.
- Where a cook needs a backend the engine keeps behind a firewall, the engine offers a
  neutral function and the cook calls it: `physics/CollisionShapeBuild.h` for Jolt,
  `navigation/NavTileBuild.h` for Recast.
- A level is authored and cooked by a library over this one, `sencha_level` (`level/`),
  which only the editor and the tools link (`editor/ARCHITECTURE.md`, "The authored
  level is a library").
- An installed SDK carries it with its headers. `sencha::testing` brings it to a game's
  unit tests; a game's own tool that cooks links `sencha::cook`.

### Cook and import (`assets/cook/`)

| Class | Role |
|-------|------|
| `IAssetImporter` | Abstract: source bytes in, cooked artifacts out. Pure — no engine state. |
| `ISourceFileReader` | How an importer reads sources its root file references (a document's stylesheets). Supplied by the driver, mirroring `ICookOutputWriter`. An importer that reads through it **must** list what it read in `ImportResult::AdditionalSources`, because that is what the freshness hash covers — reading a sibling behind the driver's back silently breaks the build cache. |
| `ContentImporterSet` | Every source importer the engine ships, owned and registered together. A level's cook, Kyusu and a game all use it, so a source cooks alike wherever it is cooked. |
| `AssetImporterRegistry` | Maps file extensions to importers. |
| `CookedCacheIndex` | Tracks source-hash -> cooked artifacts at `.cooked/index.json` for incremental re-cook. A game never reads it. |
| `ContentManifestCook` | Lists a content root for a game to mount ("The content manifest"). |

Importers exist for PNG textures, glTF meshes, Blender files (headless export
to glTF, by a Blender asked for its version once in a process), audio (WAV/OGG), fonts (TTF/OTF → `.sfont`), and authored UI
(`.rml` plus the stylesheets it imports → one `.sui`).

UI is the first multi-file source, and the reason `ISourceFileReader` and
`CookedSourceEntry::AdditionalSources` exist: a document's stylesheets are
inputs to its cook, so they have to be inputs to its freshness too. Editing a
shared theme recooks every document that imports it, checked by
`UiPackageCook.EditingASharedStylesheetRecooksEveryDocumentThatImportsIt`.

### Hot reload (`assets/hotreload/`)

| Class | Role |
|-------|------|
| `AssetSourceWatcher` | Polls source files by mtime, confirms with content hash (ignores touch-only saves). |
| `AssetHotReloader` | Given a changed file: re-cooks if needed, then calls `CommitReload()` on the loader to swap data in place, and reloads every resident asset a kind's `ComposedFrom` names for that file. Handles never change — components see new data through existing refs. |
| `SourceReloadRoots` | The whole loop over several roots of one asset stack: watch, throttle, re-cook, reload. |
| `SourceReloadSystem` | One of those over a running engine's mounted roots, for `.sdata`. |

Who reloads is the host's decision, made by what it links. `app` built with the cook is
the development host: it registers `SourceReloadSystem` on the engine's schedule before
the run. A shipped host does not link `sencha_cook`, so it has nothing to register.
Kyusu's `ProjectSession` owns its own `SourceReloadRoots`, because it watches more kinds of
file and holds back those an open document is editing. The engine keeps only the half
that must follow any reload, whoever caused it: when `AssetSystem::ReloadCount` moves,
`RuntimeContent` redefines the vocabulary that content declared and renews reflections.

---

## How to read the code

**Starting from a load call:** `AssetSystem::LoadLease()` is always the entry
point. It reads the kind record, then follows the loader's `LoadStaged`
(decode) and the kind's registered commit (cache insert + GPU upload).

**Starting from async loading:** `AssetPreloader::Begin()` fans out to task
threads. Follow `OnAssetCommitted` for the drain-point commit path.

**Adding a new asset kind:** implement `IAssetStager` plus a `CommitTyped`,
derive from `AssetCache` (three CRTP hooks), and add one `RegisterAssetKind`
call where the cache and loader are composed. Nothing else changes: no driver
branches on asset type, so a kind a game module brings costs what a built-in
one costs.

**Understanding ownership:** look at the cache entry structs. If an entry holds
an `Owned<SomeHandle>` or a `vector<SomeHandle>`, that's a refcount chain —
freeing the entry releases those refs.

**Understanding destruction order:** look at `RuntimeAssets` member declaration
order and its comment. C++ destroys in reverse order; caches that own refs into
other caches are declared after them.
