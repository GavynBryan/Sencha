# Deployment and packaging

Date: 2026-12-21. Status: approved 2026-12-21. P01 to P11 and P18 built.
Scope: shipping builds for Linux and Windows, packaged content, mod mounting, the
headless `sencha` tool and its Kyusu surface. Mobile and web are not built here but
shape the contracts. "Deployment" here ends at a finished folder on disk: uploading or
publishing one, to Steam, itch.io or a website, is not Sencha's work and no ticket adds it.

This plan was written jointly by two reviewers. Line numbers cited below were read on
`d68551a5b`; an implementer re-reads the cited code before relying on it. The section
"Claims not yet verified" lists what neither reviewer confirmed in source.

## The invariant

The runtime obtains asset bytes and its asset catalog only from an ordered table of
mounted content sources. A loose cooked directory and a package file are two
implementations of one source contract, and nothing above the table can tell them
apart. A later mount overrides an earlier one.

Everything else follows from it:

- Development mounts loose cooked directories. Release mounts packages. Nobody
  builds a package to test a map change, and Play in Kyusu never packs.
- A mod is a mount. So is engine content, and so is the game.
- A shipped game can mount a loose cooked directory, which is how a modder iterates.
- Cooking is not part of the runtime. A shipped executable contains no cook code.

## Ownership

| Piece | Owner | Layer |
| --- | --- | --- |
| One asset's bytes (`IAssetContent`) | `core/assets` | engine core |
| Ordered mounts, the merged catalog, override rules (`AssetRegistry`) | `core/assets` | engine core |
| What a mount contains (`ContentManifest`) | `core/assets`; written by the cook pipeline | cooked format |
| Mounting a loose cooked root (`ContentMount`) | `assets/runtime` | engine |
| Mounting and reading a package (`PackageReader`) | `assets/package` | engine |
| Compression (`core/compression`) | `core`, zstd behind a firewall | engine core |
| Importers, document and level cook, cook destinations (`sencha_cook`) | new library that links the engine | dev only |
| Writing packages, blob ordering, groups (`PackageWriter`) | `sencha_cook` | dev only |
| Which module, which mounts, application identity (`LaunchDescriptor`) | the host function `app` and a shipped executable share | runtime |
| Toolchain, suffixes, cook profile, package layout (`TargetDescriptor`) | data files in the SDK, read by the tool | dev only |
| Mod identity, dependencies, order (`ModManifest`, `ModLoadOrder`) | `assets/mods` | runtime |
| cook, build, package, stage, verify (`sencha` executable) | `tools/sencha` over `sencha_cook` | SDK tool |
| Deploy panel, Run Packaged, Play Mod | Kyusu, by spawning `sencha` | editor |

## Decisions

Each is settled unless the owner reverses it. The ones still awaiting an explicit
answer are repeated under "Owner decisions still open".

1. **Package unit is the mount.** One package per content root. Never split by asset
   type: every zone loads a mix of types, so a type split destroys streaming locality.
2. **One container format, `.spak`.** Self-contained single file; past a soft size cap
   it spills into `<name>.001.spak`, `<name>.002.spak`. The table of contents lives in
   the first file. Default cap 2 GiB on desktop, set by the target descriptor.
3. **Blob layout follows load order.** Boot set first, then zones breadth-first from
   the start zone, shared blobs beside the first zone that uses them. Volume breaks
   fall on zone boundaries so store delta patching stays small.
4. **Blobs are deduplicated** on XXH64 plus raw size plus a full byte comparison. One
   hash algorithm, the existing `engine/include/core/hash/ContentHash.h`.
5. **Compression is zstd per blob**, stored raw when it saves under 5%. No per-type
   allow list.
6. **Package groups are data.** The one axis that exists today is `shared` versus
   `client`: a dedicated server has no texture or mesh stores. Groups are declared in
   the project file. Locale and optional-content groups use the same mechanism when a
   consumer exists.
7. **A shipped desktop game is linked the way it is developed:** the shared engine, the
   game module, and a small executable that carries the game's name, icon and version.
   There is no second way to link the engine. Consoles, mobile and web will be build
   targets of their own and link however their platform requires; desktop does not plan
   around them.
8. **`.sdata` stays JSON at run time.** Mods compose it at mount; a compiled binary
   form would need its own patch format.
9. **Mods carry no native code.** Content and data only.
10. **Two mods change one data asset through the existing composition mechanism**, by
    writing `"extends": "super"`. No second patch format.
11. **Game updates repack.** No patch overlays and no tombstones in the first version.
12. **Mod version ranges are advisory.** A mod is refused only when something cannot
    load, and it is disabled alone. The game still boots and says why.
13. **Compatibility commitment (owner accepted 2026-12-21).** A shipped moddable game
    keeps reading the cooked format versions it launched with, and pins its Jolt and
    Recast major versions, because the engine cannot read two versions of their
    binary blobs in one executable. Before the first moddable game ships, the standing
    rule holds: remove, do not deprecate.
14. **Packages are open.** Integrity-hashed, not encrypted.
15. **Each target builds on its own operating system**, locally or in CI. No
    Linux-to-Windows cross build in the first version.
16. **One finished folder per operating system serves every store.** Steam is the main
    one, with itch.io and self-hosted downloads for first-party games. Linux builds in
    the Steam Linux Runtime image (Sniper, glibc 2.31), so the folder also runs on
    distributions of that age or newer. Steamworks calls are a game's own until one needs
    them from the engine.
17. **Client and server are one build.** A server is that build started headless with the
    `shared` packages. Nothing links the Vulkan loader, so it starts on a machine without
    one (P18). There is no build of Sencha without Vulkan, and no separate renderer
    library until something other than the engine needs one.

## Contracts

### Asset content and mounts

Built by P01; the rules are in `docs/assets/architecture.md`, "Asset content" and
"Mounts".

This is not the shape first planned, which was an `IContentSource` per mount read by
an opaque blob key, behind a `ContentMountTable`. A loose root's table from key to
file would have been read on task threads while the editor adds files to it. Each
record now carries its own `IAssetContent` instead. That leaves nothing shared to
guard, takes the source parameter out of every loader, and leaves the mount table
holding only an order, so the order lives in `AssetRegistry` beside the records it
decides between.

- Mounting is a function that adds a mount and registers records. A loose root and a
  package are two such functions, and differ only in the content they give a record.
- No operating-system path appears in `IAssetContent` or `AssetRecord`. An Android
  package, an iOS bundle and a browser fetch are each one more kind of content.
- `Read` is called from task threads. Web needs that: its main thread cannot block.

### Content manifest

A cooked binary format built on `core/serialization`. The same schema loose
(`.cooked/manifest.sidx`) and inside a package. It is the only thing a mount reads.

- Header: format version, manifest hash. A cook target id and a build id join it with
  the tickets that first have one (P05, "did not hold").
- Entry: virtual path, asset id, asset type, cooked format version, content hash,
  blob key, optional `Overrides` id, and for data assets the subtype and the abstract
  flag.
- Sorted by virtual path; byte-identical for identical inputs.

The cook's incremental cache index (`CookedCacheIndex`, with mtimes and fingerprints)
stays a development file in the cook layer. The run time never reads it.

### Package container

- Fixed header (magic, version), aligned blob region, trailing table of contents holding
  the content manifest and the blob table, fixed footer with the table's offset and size
  and a hash of the volume's blob records. The table carries its own hash.
- Blob record: volume index, offset, stored size, raw size, codec, XXH64.
- Alignment: 4096 bytes for raw blobs and for blobs of 64 KiB or more; 16 bytes
  otherwise. A chunked-zstd codec value is reserved and not implemented.
- Output is deterministic: zeroed padding, no timestamps, fixed ordering. A volume
  whose bytes are those already on disk is not rewritten.

### Limits

| Limit | Value | When exceeded | Reported |
| --- | --- | --- | --- |
| Raw size of one blob | 256 MiB | writer refuses the asset; reader refuses the blob | named asset, once |
| Volume size | target descriptor, default 2 GiB | writer opens the next volume at a zone boundary | package report |
| Mounts in one table | 256 | the mount is refused, earlier mounts stand | named mount |
| Decompressed bytes | the blob's declared raw size | the read fails | named asset |

Every offset and size in a table of contents is checked against the file length when
the package opens. Record these in `docs/assets/pipeline.md` when P08 lands.

### Launch descriptor

A JSON file beside the executable, resolved from `SDL_GetBasePath()` and never from
the working directory. It states the application id, display name, version, build
id, the game module, the base mounts in order, and whether mods
are supported. `sencha` generates it from `project.senchaproj`; nobody authors it.

### Target descriptor

A data file per target (`linux-x64`, `linux-x64-server`, `windows-x64`,
`windows-x64-server`): toolchain, executable and library suffixes, cook profile,
volume cap, package groups to include, redistributables to stage, and what the player's
machine must have: the oldest C library, and AVX2, which Jolt is compiled for. A new platform adds
a descriptor and a content source. It does not add a branch to the tool.

### Mod manifest

`mod.senchamod`: id, version, game id, advisory game version range, `requires`,
`load_after`, `load_before`, `incompatible_with`, and `BaseOverrides`, the list of
whole-asset replacements of maps, world manifests, data assets and materials with the
content hash of the base asset each was built against, keyed by cook target.

- Order is a deterministic topological sort. Ties break by the previously resolved
  order stored in the mods list, then by mod id.
- A mod that cannot mount is disabled together with every mod that requires it, in
  one pass, before the registry is built.
- Installed mods live in `<UserDataDirectory>/sencha/<id>/mods/`, beside the game's saves. The enabled set and
  order live in `mods.json` beside it, owned by the host runtime, not by a cvar.
- `--mod <dir>` mounts one loose cooked directory on top. It is the path Kyusu uses
  for Play Mod.

### Composition strictness

One setting on the existing composition, selected by where the layer came from:

- **Strict** for the base game, Kyusu, cook and `sencha mod package`. Today's behaviour.
- **Lenient** for a mod's layer at run time: an unknown field or a removal of a key
  that is already gone is a warning and is skipped. If the layer still fails to
  compile, that layer is dropped, the lower mount's asset loads, and the mod is
  reported. A stale mod never breaks a base asset.

## What survives a game update, and what does not

| Mod content | Survives | Condition |
| --- | --- | --- |
| Data overlay with `"extends": "super"` | yes | P13 lenient layers |
| New assets under `asset://mods/<id>/` | yes | none |
| Replaced texture, mesh, audio | yes | format range still read (decision 13) |
| Replaced asset the game renamed | yes | packaged with `Overrides` |
| Map using game components | yes for added and removed fields | P03 fingerprint change |
| Map collision | yes | the same Jolt version: `.scol` is Jolt's own form (P03) |
| Map navigation | yes | Recast major version pinned |
| Whole replaced map or data file | loads, but hides later base fixes | reported through `BaseOverrides` |

A whole-file replacement whose base changed loads with a warning in single-player; a
server setting may refuse it.

## Tickets

Eighteen pull requests. P18 was added after the others were numbered and is done before
P02. None stacks on an unmerged one. P01 to P06 and P08 are
largely independent; P13 is independent of P07 to P12. The first packaged template
that boots end to end is P12.

Each ticket lists the debt it removes. A ticket that cannot remove what it lists is
reported as partial.

### P01. Asset content and mounts

**Built.** Every staged asset load reads what its record carries, and one ordered set
of mounts decides which record that is. `IAssetSource`, `AssetRecord::FilePath` and
first-registration-wins are gone, and `app` and Kyusu mount in the same order. The
directory scan stayed until P05, whose manifest is the first file that carries
`Overrides`.

### P18. The Vulkan loader is opened when graphics start

**Built.** Nothing links `libvulkan`; the engine opens the loader when it creates its
graphics services (docs/building.md, "Third-party linkage"). `SENCHA_ENABLE_VULKAN`, whose
off position never compiled, is gone. Vulkan calls that lived in the editor and in a public
header moved into the engine, and the compiler now refuses one written outside it.

### P02. Data composition on the task thread

**Built.** A stage is handed a snapshot of the whole catalog
(`AssetRegistry::CatalogSnapshot`) and composes `extends` and `includes` from it on
the task thread; the snapshot of paths by id is gone, not kept beside it. What a
composed definition depends on is now declared by its stage too, so a preload loads it
before the definition commits, where the commit used to load it itself. A source that
changes while a definition loads stages it again (`docs/assets/architecture.md`, "When
what was read changes before the commit").

This ticket first claimed that no asset read happens during any commit. That holds for
loads. A reload whose file newly names an asset that is not loaded still loads it as it
commits, for every kind, as before; `docs/deferred.md` records it.

The snapshot answers what each mount holds at a path (`AssetCatalog::HoldersOf`), which
is what P13's `"extends": "super"` needs.

### P03. Zone sidecars by asset reference

**Built.** A cooked scene names its collision, probes and navigation by asset reference,
and they load through the catalog on the task thread, so the owner thread reads no file
while a zone attaches. `.smap` is version 5, `.scol` has a header with its own version and
Jolt's, and `.sprobe` gained the same hash. A scene cooked before a field was added or
removed loads with a warning; another field type or an unknown component refuses it
(`docs/assets/pipeline.md`, "The cooked scene" and "When a component changes after its
scene was cooked").

What this ticket said that did not hold:

- `IAssetContent` gains no partial read. The dependencies are at the front of a `.smap`,
  but one hash covers the whole file and was always checked, so the metadata read already
  took all of it. A scene is now read once per load where it was read twice.
- The cook did not see `kSmapVersion` change: no format version was in a document's key,
  so it called old scenes current. Every published format's version is in it now.
- A zone's collision shape was never released when the zone went. It is now.

### P04. World manifests through the mount table

**Built.** A cooked world is an asset, `asset://worlds/<name>.swmap`, found in whichever
mount holds it, and names its scenes by asset reference (`docs/assets/pipeline.md`, "The
cooked world"). A world streams with every file of it in memory and none on disk
(`test/level_cook/WorldFromMemoryTests.cpp`), from any of three mounts.

What this ticket said that did not hold:

- The authored `.sworld` already had a version, `format_version`. The cooked file had
  none of its own, and has one now. It is also no longer JSON on disk under a double
  extension, so the scan can tell it from an authored world by its extension.
- A world scene's light probes were baked and never loaded. They load now.
- A world scene's navigation was baked and never loaded, and nothing could have used it.
  It is no longer baked.

What later tickets should know:

- **P05:** a `.swmap` is in no cook index. The content manifest has to list it.
- **P14:** a world's zone scenes lie at paths that name their content. A mod that
  replaces one zone replaces the `.swmap` that names it, so two mods that each change a
  zone of one world conflict as whole worlds.
- **Web:** `LoadWorld` reads the world and its world scene on the owner thread.

### P05. Content manifest

**Built.** Mounting a content root reads one file, `.cooked/manifest.sidx`, which the cook
writes (`docs/assets/architecture.md`, "The content manifest"). The directory scan, the
hash of every file, the look into every `.sdata` and the runtime's reader of `index.json`
are gone. An asset this build cannot read is counted when its root mounts, and a `.scol`
that another version of Jolt wrote is one.

What this ticket said that did not hold:

- An authored `.sscene` is not listed. No kind the runtime registers reads one, and the
  scan never found one: a game loads its `.smap`.
- The header states no target and no build id. Nothing has a value for either yet. P11
  adds the build id, being the first to make one, and the first target that cooks
  differently adds the other; the format is regenerable, so adding a field costs a cook.

What later tickets should know:

- **P08:** `ContentManifestEntry::Blob` is a path in the root. A package gives it another
  meaning; nothing above the mount reads it.
- **P13:** `Overrides` is carried and obeyed, and no authored file can state one yet.
  A mod's manifest comes from a stranger: check that each `Blob` stays inside its root.

### P06. Cook leaves the engine library

- **Establishes:** `sencha_engine` links no cook code in any configuration, and
  `SENCHA_ENABLE_COOK` is not in its public interface.
- **Read first:** `engine/CMakeLists.txt` (source filter near line 191, cook block near
  838, ABI fingerprint near 1286), `cmake/SenchaOptions.cmake`.
- **Work:** a `sencha_cook` library holding `assets/cook`, `assets/hotreload`,
  navigation tooling, world topology cook and link validation, with bc7enc, cgltf,
  MikkTSpace and nanosvg. It links the engine; the engine never links it.
- **Removes:** cook sources and third-party code from the engine target; the
  `#ifdef SENCHA_ENABLE_COOK` in `RuntimeContent`; the module ABI changing when cook is
  toggled.
- **Gate:** module ABI, layout and isolation tests; a check that `sencha_engine`
  exports no cook symbol; CI builds the engine with no cook library present.
- **Guidance:** `sencha_cook` must not start graphics or need a Vulkan driver. A
  modder and a CI runner cook with no GPU. `app` loses `.sdata` hot reload unless a
  development host links `sencha_cook`; decide that host shape here and say which way
  it went.
- **Built:** `cook/`, a static library only programs link
  (`docs/assets/architecture.md`, "The cook is a library").
  - Host shape: `app` is the development host. Built with the cook it links
    `sencha_cook` and registers `SourceReloadSystem` before the run; the engine names no
    reloader and has no hook for one beyond its schedule. P11's executable does not
    link the library.
  - Navigation tooling stayed in the engine, as `navigation/NavMeshSnapshot.h`. Reading
    the mesh names Detour's types, which stay behind `engine/src/navigation/`.
  - The Jolt half of the collision cook became `physics/CollisionShapeBuild.h`, so the
    physics firewall has no exception.
  - `ContentImporterSet` still has no audio importer; P07 registers the full set once.

### P07. Headless document and level cook

`kyusu_batch` cooks a whole project with its game module since #321
(`editor/level_editor/src/project/ProjectCook.cpp`). It drives the editor's `CookSession`, so
what this ticket still owes is the library boundary, not a headless entry point.

- **Establishes:** cook transforms return artifacts; the pipeline owns destinations,
  names and atomic writes.
- **Read first:** `docs/plans/document-cook-pipeline-refactor.md`,
  `editor/level_editor/src/document/DocumentCook.cpp`,
  `editor/level_editor/src/project/CookSession.cpp`, and the cookers that build
  `assetsRoot / ".cooked" / rel` themselves (`CookedSceneAssembly.cpp`,
  `DocumentCollisionCook.cpp`, `DocumentNavigationCook.cpp`, `DocumentProbeBake.cpp`,
  `DocumentLightmapBake.cpp`).
- **Work:** move the GUI-free cook into `sencha_cook`; bake settings come from
  `CookProfile` data; the full importer set is registered once and used by every cook.
- **Removes:** cook living in `editor/level_editor`; `editor.cook.*` cvars as cook
  policy; the document cook registering only `PngTextureImporter`; hardcoded output
  paths in five cookers.
- **Gate:** document and world cook tests with no SDL, Vulkan or editor linked; Kyusu's
  `CookSession` calls the library and its tests still pass.
- **Guidance:** lightmap and probe bakes may need a GPU today. If one does, name it,
  keep it behind an explicit capability the pipeline asks for, and record what a
  headless run does without it. Do not hide a device start inside the library.
- **Built:** `level/`, the library `sencha_level`
  (`editor/ARCHITECTURE.md`, "The authored level is a library").
  - It is not in `sencha_cook`, as this ticket said. The document cook reads the authored
    model through and the model calls the cook, so both had to move, with the brush
    kernel and Manifold: an SDK would install them all for a game's tools, which cook
    assets and no levels. A program that cooks levels links `sencha::level`.
  - No bake needs a GPU. Lightmaps, occlusion, probes, acoustics and navigation are all
    computed on the CPU, and `level_opens_no_window` holds it.
  - Bake settings are in the project's cook profiles, and a project names its default
    one. Ambient light and diffuse wrap are among them: they had been read from the
    renderer's console variables, so a level cooked in Kyusu and one cooked by
    `kyusu_batch` could differ.
  - `CookSession` stays in the editor: it cooks what is open and unsaved. What a project
    has to cook is listed beside it (`ProjectCook.cpp`); P12's tool needs that
    list and moves it out.
  - `EditorDocument` and its neighbours kept their names in the move; `docs/deferred.md`
    has the rename, due with P12.

### P08. Compression and the package container

- **Establishes:** one deterministic, bounds-checked container.
- **Read first:** `engine/include/core/serialization/` (`BinaryFormat`,
  `HashedChunkFile`), the Jolt and RmlUi isolation rules in the root `CMakeLists.txt`.
- **Work:** zstd behind `core/compression` with hidden symbols and an isolation test;
  `PackageWriter` and `PackageReader` over in-memory byte ranges; the limits table.
- **Removes:** nothing; fulfils Decision I in `docs/assets/pipeline.md`.
- **Gate:** identical inputs give identical bytes; unchanged volumes are not rewritten;
  an `asan` run over corrupt tables of contents, out-of-range offsets and a blob whose
  decompressed size exceeds its declared size.
- **Guidance:** the reader takes a random-access byte range, not a file path, so the
  same reader serves a file, a memory buffer and a later platform store. The writer
  writes into a destination the caller supplies.

**Built.** The files are described in `docs/assets/pipeline.md`, "Packages", with the limits.

What this ticket and the container contract said that did not hold:

- The header has no cook target id and no flags, for the reason P05 gave: nothing has a value for
  either. P11 has the first build id and P12 the first target.
- The footer does not repeat the table's hash, which a hashed chunk file already ends in. It
  has a hash of the volume's own blob records instead, which is what tells a volume of another build.
- "Planned blob order and hashes" would keep an old volume compressed by an older zstd. The
  volume's bytes are compared instead, so a kept volume is always what a new build would give. The cost is
  that every build compresses everything.
- A volume passes its size by the run that fills it. Where a run would end is not known until
  it is compressed.

What later tickets should know:

- **P09:** give `WritePackage` one `PackagedRun` for the boot set and one for each zone. A
  record's content holds the `shared_ptr` from `PackageReader::OpenFiles` and the
  `PackageBlobOf` its entry. `PackageReader::Read` says why it failed and
  `IAssetContent::Read` can only say that it did, so decide there where the reason goes; the ticket's limits
  ask for it once, with the asset's name.
- **P12:** packages are compressed at zstd level 9. On 52 MB of Loss Function's cooked files the
  command-line zstd of the same version took them to 11.3 MB in about a second at levels 3 to 9, and to 7.9 MB
  in 17 seconds at level 19. A release build may want the second, so the level is for the
  target descriptor to state once there is one.

### P09. Package source, layout, groups, engine content

- **Establishes:** the run time and Kyusu mount a package exactly as they mount a
  loose root.
- **Read first:** `engine/src/assets/runtime/EngineContentRoot.cpp`,
  `engine/CMakeLists.txt` install rules, `test/level_cook/CookContentRootGen.cpp`.
- **Work:** package content; zone-order layout from `.sworld` and scene
  dependencies; `shared` and `client` groups from project data; a build step that
  cooks `engine/assets` and `editor/ui` into the build directory for in-tree work and
  packs `engine.spak` at SDK install.
- **Removes:** the committed `engine/assets/.cooked` and `editor/ui/.cooked`; the
  directory hunt and compiled-in source path in `EngineContentRoot`; the
  `CookEngineContent` test-as-generator.
- **Since P07:** take the layout from the cooked `.swmap` and `.smap`. The packer is in
  `sencha_cook`, which cannot read an authored `.sworld`.
- **Gate:** the run-time and zone streaming suites pass from packages with no loose
  files; a server mounts `shared` only and loads a level.
- **Guidance:** reads of one package happen from several task threads at once. Use
  positional reads with no shared cursor; do not add a mutex around a seek.

**Built.** `docs/assets/architecture.md`, "Content roots", has the mount; `docs/assets/pipeline.md`
has the groups, the layout and the `sencha` tool; `docs/building.md`, "Sencha's own content", has
the build step.

What this ticket said that did not hold:

- A server that mounts `shared` alone cannot tell a texture it was not given from one that does
  not exist, because a cooked scene names what it needs without a kind. So the shared package lists what
  the other groups hold, and the table of contents is at version 2.
- `engine.spak` is made by the build and only copied by the install, so what is tested in the tree
  is what ships. The editor's UI is packaged the same way.
- `sencha_cook` alone decides the layout, but not the groups: those are in the project file, which
  `sencha_level` reads. The tool that packages links that library.
- `sencha cook` and `sencha package` exist now, because the build step needs a program to run. They take
  folders, not a project's target; that is P12.

What later tickets should know:

- **P14:** `ReadContentRoot` opens a loose root's files where its manifest says, without asking whether
  they are inside the root. A mod's folder did not come from this machine's cook, so that is asked first.
- **P11:** the engine finds `engine.spak` at `../share/sencha` from the folder its library is in.
  A shipped folder that puts the library beside the program has no such place, so either keep the
  library in a folder of its own or have the launch descriptor name the package.
- **P12:** packaging asks each asset's stager what it uses, and the tool knows only the
  engine's data types. A data asset of a type the game module declares is placed with the boot
  set, so load the module as `kyusu_batch` does before laying out a game. The release's
  `engine.spak` is the SDK's.

### P10. Launch descriptor and the shared host function

- **Establishes:** a host resolves its identity and mounts from a descriptor beside
  the executable.
- **Read first:** `app/main.cpp`, `app/HostArguments.cpp`,
  `engine/include/core/config/RuntimeConfig.h`, `editor/level_editor/src/project/PieSession.cpp`.
- **Work:** the descriptor; `app/main.cpp` split so that what a development host and a
  shipped game's executable both do is one function, which P11 calls. Both load a game
  module, so it takes the module's path and not a `Game&`. Kyusu Play passes the
  project's mounts explicitly.
- **Removes:** the working-directory `assets` default; module discovery by guessing
  file names.
- **Gate:** a host started from an unrelated directory mounts and runs.

**Built.** `docs/gameplay/launch.md` has the descriptor, the flags and the order of configuration.

What this ticket said that did not hold:

- The command line was not alone in being undone by the game. `OnConfigure` ran after the host had set
  everything, so a game could mount another folder or open a window in a headless process. The launch now
  comes after it.
- A game's name did not title its window, though the templates said it did. Every game was "Sencha".
- `sencha` does not write the descriptor yet, since staging is P12. `scripts/package_bundle.sh`, which P12
  removes, writes one until then.

What later tickets should know:

- **P11:** a shipped executable is `ReadLaunchDescriptor(LaunchDescriptorFile(), error)` and `RunGameHost`.
  Both say what is wrong on standard error, which a Windows program without a console does not show. The build
  id goes in `app.build`, and is already on the log's second line.
- **P12:** a game that has players keeps the folder it has: its `id` has to be what `ApplicationFolderName` made of its
  `App.Name`.
- **P14:** `app.id` is the game id a mod names, and `app.version` what its range is checked against. `LaunchDescriptor::Mods`
  is read and nothing acts on it. Saves and logs go in `<UserDataDirectory>/sencha/<id>/`, so a mods folder
  belongs beside them there.

### P11. Shipping configuration

- **Establishes:** a game's own executable over the shared engine, with a build id and
  separate symbols.
- **Read first:** `CMakePresets.json`, `cmake/SenchaGameModule.cmake`,
  `cmake/HashModuleAbi.cmake`, `scripts/check_render_profiling_off.sh`.
- **Work:** a `shipping` preset (no cook, no shader hot reload, no render profiling,
  no editor); a helper that builds the game's executable from P10's host function with
  the name, icon and Windows version resource in project data; libraries found beside the
  executable (`$ORIGIN` on Linux) with no wrapper script; debug symbols split into their
  own files; one build id stamped into the executable, the launch descriptor, the
  manifests and the log header.
- **Removes:** the ad-hoc `SENCHA_BUILD_SHA`; the `LD_LIBRARY_PATH` launchers;
  `SENCHA_ENABLE_RENDER_PROFILING` changing what `Engine` looks like to a module, which
  today makes a shipping module and a release Kyusu refuse each other.
- **Gate:** every template builds as a shipping game on Linux and Windows and boots from
  packages. CI builds the preset.
- **Guidance:** the engine compiles once per configuration, as it does now. Do not add a
  static engine target.

**Built.** `docs/building.md`, "A shipping build", has the folder a player gets, build ids and symbols;
`docs/gameplay/launch.md`, "A game's own executable", has the program.

What this ticket said that did not hold:

- **The build id is in packages and not in loose manifests.** A folder is cooked a file at a time and belongs to no
  build, and an id in its manifest would rewrite it at every commit. `launch.json` need not repeat the id either: the
  program carries it, and `app.build` replaces it only when a launch states one.
- Render profiling was not the only option that changed what a module sees. Shader hot reload did too. Neither does now.
- A game's name was in its C++, so every game made from a template shared the template's saves. `project.senchaproj`
  states `id`, `name`, `version` and `icon`, and the templates no longer name themselves.
- "No editor" needed no option of its own: the editor is only built with the cook.

What later tickets should know:

- **P12:** `cmake --install <build> --component <target>` already makes the folder of programs and libraries: the
  game's program, its module, the engine and SDL, and on Windows everything else the engine needs that Windows does
  not have. What is left is the packages, `engine.spak` beside the engine, `launch.json`, FreeType on Linux, the
  compiler's runtime, and licences. `<target>-symbols` has the symbols. `test/cmake/CheckShippedGame.cmake` puts a whole game together
  by hand and is what `stage` and `verify` replace. `verify` is where build ids are compared; nothing does at run time.
- **P14:** `app.id` and `app.version` come from the project file.
- **P17:** the symbols of a shipped build have to be kept with it, or its crashes cannot be read.

### P12. The `sencha` tool and target descriptors

The cook subcommand takes over what `kyusu_batch` does for a project; do not leave two.

- **Establishes:** one headless tool owns cook, build, package, stage and verify.
- **Read first:** `scripts/package_bundle.sh`, `docs/building.md`,
  `editor/kyusu_batch/src/main.cpp`, `.github/workflows/ci.yml`.
- **Work:** subcommands `cook`, `build`, `package`, `stage`, `verify`; the four target
  descriptors; staging of SDL, Freetype and the compiler runtime per descriptor;
  third-party licence files declared per CMake target and gathered into the output;
  progress as JSON lines on standard output.
- **Removes:** `scripts/package_bundle.sh`.
- **Gate:** a template becomes a client bundle and a server bundle that boot with no
  source tree present. This is the first end-to-end milestone.
- **Do first:** the rename in `docs/deferred.md`, "The authored level's types are still
  named for the editor".
- **Guidance:** `sencha` is a product name for an executable, which the naming rule
  allows; its internal types are named for what they do. `build` drives CMake with the
  descriptor's toolchain; it does not reimplement a build system. Linux shipping
  builds happen in the image the descriptor names (decision 16). The output is a folder;
  no subcommand uploads one.

### P13. Data layers across mounts

- **Establishes:** stacked mounts compose one data asset through the one composition
  mechanism, and a stale layer cannot break the asset under it.
- **Read first:** `docs/assets/composition.md`,
  `engine/include/core/composition/Composition.h`,
  `engine/include/core/composition/CompositionChain.h`,
  `engine/src/assets/data/DataDefinitionStaging.cpp`,
  `engine/src/core/metadata/DataSchema.cpp`.
- **Work:** `"extends": "super"` meaning the same asset in the highest mount below this
  one; the chain keyed by mount and path so a three-deep stack is not reported as a
  cycle; the strictness setting; merge keys on `AnimSlotMapData` rows.
- **Removes:** whole-replace as the only way to change that table.
- **Gate:** base plus two mods composing one asset with provenance; a mod layer naming
  a removed field loads with a warning; a mod layer that cannot compile is dropped and
  the base loads; strict mode still fails all three.
- **Guidance:** today every composition diagnostic becomes a load error
  (`DataDefinitionStaging.cpp` near line 119). Strictness is chosen per layer from its
  mount, not globally.

### P14. Mods

- **Establishes:** mods mount in a deterministic order with named reasons for every
  refusal.
- **Read first:** `engine/include/platform/UserPaths.h`,
  `engine/src/assets/runtime/ContentVocabulary.cpp`.
- **Work:** `ModManifest`, `ModLoadOrder`, the mods directory and list, `--mod`,
  cascading disable, the `BaseOverrides` check, vocabulary declared in mount order then
  path order so a base definition claims its network key before a mod's.
- **Removes:** `--content-root` ordering as the only way to layer content.
- **Gate:** table tests for order, cycles, a missing dependency, cascading disable, an
  id collision, a changed base under a whole replacement, and an overlay that is not
  flagged.

### P15. Content fingerprint and untrusted input

- **Establishes:** peers and saves detect a different mounted set before anything
  spawns; a crafted mod blob cannot crash a decoder.
- **Read first:** `docs/plans/networking.md` (handshake), the saved game header,
  `engine/src/zone/ZonePackageImporter.cpp`, `engine/src/navigation/NavigationFile.cpp`.
- **Work:** a fingerprint over the ordered mounts; the handshake reports which mods
  differ and why one was disabled; a save records its mods, and loading it without
  them asks first and keeps a backup; bounds and hash checks ahead of the Jolt and
  Detour decoders.
- **Gate:** a mismatched handshake is refused with the difference named; an `asan` run
  over malformed `.scol` and `.snav`.

### P16. Modding in Kyusu

- **Establishes:** a modder authors and plays against an installed game without
  packing.
- **Work:** a mod project mounts the installed game's packages read-only beneath it;
  `sencha mod package`, which warns on a whole replacement where an overlay would do
  and on a new asset outside the mod's namespace; Play Mod cooks the mod and starts the
  installed executable with `--mod`.
- **Gate:** an end-to-end test: change a data asset and a texture, cook, launch with
  the overlay.
- **Guidance:** Kyusu loads the game module for component serializers, data compilers,
  vocabulary and material shaders. A game with custom C++ types needs a mod kit module
  built from the studio's own module target. A pure-data game needs none. Mod sources
  never go inside a `.spak`.

### P17. Deploy in Kyusu and the CI gate

- **Establishes:** Kyusu and the tool cannot drift, and a clean machine can run what
  ships.
- **Read first:** `editor/common/src/project/ProcessLaunch.cpp`,
  `editor/level_editor/src/project/PieSession.cpp`, `docs/editor/`.
- **Work:** a deploy surface that spawns `sencha`, reads its progress, picks targets,
  and offers Run Packaged; cancel ends the process. CI packages a template on both
  operating systems, removes the source tree, and boots the client and the server.
- **Guidance:** the surface holds no deploy logic of its own. Settings are shown on the
  target they belong to, in designer terms; no pile of actions in a sheet.
  `PieSession::Stop` and `IsRunning` are POSIX-only today; fix the shared process
  owner rather than adding a second one.

## Rules for the implementer

- One ticket per session and per pull request. Open it against `main`, never on top of
  an unmerged branch. `git fetch origin` before choosing a base.
- Read `CLAUDE.md`, `docs/deferred.md` and the ticket's "Read first" list before
  editing. Search for an existing mechanism by what it does before writing one.
- One build at a time, eight jobs, through the shared build script. Focused headless tests only; never the full suite or
  a window-opening test unless asked. Confirm new tests are registered with
  `ctest -N -R <name>`.
- A ticket that changes a cooked format recooks templates and fixtures in the same
  change, and never commits `.cooked/index.json` churn. Never delete cooked artifacts
  by hand.
- A ticket that touches installed headers or interface definitions bumps the module
  ABI fingerprint and runs the module ABI and layout tests.
- When a cited line or claim turns out to be wrong, say so in the pull request and
  correct this document in the same change.
- Before merge: the scripts in `docs/code-checks.md` and a cold read by a reviewer
  with no context.

## Entries to add to `docs/deferred.md`

Each is added by the ticket that creates the gap.

| Deferred | Added by | Trigger |
| --- | --- | --- |
| Patch overlays and tombstones | P09 | a distribution channel with no binary delta, or a mod that must delete a non-data base asset |
| Map overlays (entity-level changes to a base map) | P13 | the first mod that needs to change a base map without replacing it |
| Module-free schema export for Kyusu | P16 | a moddable game with custom C++ types that will not ship a mod kit |
| Native-code mods | P14 | a game that wants them and accepts running unreviewed native code. Logic graphs are data and need nothing here |
| Chunked zstd for streamed blobs | P08 | streamed audio or mip streaming |
| Locale and optional-content groups | P09 | the first localised or optional content |
| Cross-compiling Linux to Windows | P12 | a studio with no Windows build machine |
| `.sdata` compiled at cook time | P05 | cold data parse and compile over 50 ms on a real game |
| A main loop that yields to a browser | P10 | the web target |
| Steamworks calls from the engine | P12 | the first game that needs one it cannot make from its own module |

## Owner decisions still open

The plan proceeds on the stated default until the owner says otherwise. The linking,
distribution and dedicated server questions were answered on 2026-12-21: decisions 7, 16
and 17.

1. A mod kit module for games with custom C++ types. Default: yes, optional.
2. No native-code mods in the first version. Default: yes.
3. Updates repack; no patch overlays. Default: yes.
4. Debug overlay in shipping. Default: the console stays; the overlay stays on.
5. Unencrypted packages and per-OS builds. Default: yes.

## Claims not yet verified

Confirm each in source before the ticket that leans on it.

- Kyusu needs the module for exactly four things (P16).
- Merge keys are unset on `AnimSlotMapData` rows, and ability definitions already use stable keys (P13).
- The version check style of each cooked format other than `.smap` and `.scol` (P05).
- Vocabulary path order lets a mod take a network key from a later base definition
  (P14). The sort by path is confirmed; the key assignment is not traced.
- Sencha compiles in the Steam Linux Runtime image (P12). The engine built on a current
  desktop needs glibc 2.38, so it has to be built there.
- Whether recooking unchanged sources is byte-identical for every importer (P08's
  determinism covers the container, not the cookers).
