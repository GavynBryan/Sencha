# Building Sencha

The canonical build flow uses **CMake presets** (`CMakePresets.json` at the repo
root). All builds are out-of-source; configuring inside the source tree is
blocked by the root `CMakeLists.txt`.

## Prerequisites

- **CMake 3.23+** (for presets; 3.21+ works via the fallback flow below)
- **Ninja** (the generator all presets use)
- A **C++20** compiler (GCC, Clang, or MSVC)
- **SDL3** — discovered via `find_package(SDL3 REQUIRED CONFIG)`
- **Vulkan SDK** — currently required (see [Headless builds](#headless-builds))
- **FreeType** — `freetype-devel` (Fedora), `libfreetype-dev` (Debian) or
  `freetype:x64-windows` (vcpkg). RmlUi's font engine needs it whenever
  `SENCHA_ENABLE_UI` is on, which is the default.
- **Clang development libraries** — `clang-devel llvm-devel` (Fedora) or
  `clang libclang-dev llvm-dev` (Debian). They build
  `sencha-component-codegen`, the host tool that generates component metadata
  from the annotated headers. Only building the engine needs them; a game
  module built against an installed SDK runs the shipped binary.

FetchContent pulls the rest (stb, GoogleTest, VMA, ImGui, glslang, Recast/Detour, zstd,
and the cook encoders) automatically at configure time, gated on the relevant
feature flag.

## Quick start

```sh
cmake --preset dev
cmake --build --preset dev --parallel
ctest --preset dev
```

This produces a full Vulkan + cook debug build in `build/` and runs the test
suite.

Each test program works in a temp folder of its own, `sencha_test_<number>`, and removes it when it ends, so
several checkouts can run their tests at once. One left behind is from a run that crashed.

## Presets

| Preset    | Build type | Cook | Debug UI | Notes |
|-----------|------------|------|----------|-------|
| `dev`     | Debug      | on   | on       | Daily development. Builds in `build/`. |
| `release` | Release    | on   | on       | Optimized. Hot-reload stays off — shipping binaries carry no GLSL compiler. |
| `shipping` | Release   | off  | on       | What a player gets. `build-shipping/`. See [A shipping build](#a-shipping-build). |
| `tsan`    | Debug      | on   | on       | ThreadSanitizer for the job system. GCC/Clang only. `build-tsan/`. |
| `ci`      | Debug      | on   | on       | For CI runners with the Vulkan SDK; no GPU needed to build/run the (non-graphical) tests. `build-ci/`. |

The debug UI ships in every build, including `release`: the console is a
player-facing feature, not a development-only one. A host that does not want it
sets `EngineConfig.Console.UiEnabled = false` per process; Kyusu keeps it.

Each configure preset has a matching build preset; `dev`, `tsan`, and `ci` also
have test presets (`ctest --preset <name>`). List them with:

```sh
cmake --list-presets
```

## Feature flags

All `SENCHA_ENABLE_*` options are declared in
[`cmake/SenchaOptions.cmake`](../cmake/SenchaOptions.cmake):

| Option                     | Default | Effect |
|----------------------------|---------|--------|
| `SENCHA_ENABLE_COOK`       | ON      | Builds `sencha_cook` and what needs it: the editor, the tests, the examples that cook. OFF leaves the engine, `app` and the templates. The engine and its module ABI are the same either way. |
| `SENCHA_ENABLE_DEBUG_UI`   | ON      | ImGui debug overlay, and ImGui itself. See [the debug overlay](debug/overlay.md). |
| `SENCHA_ENABLE_HOT_RELOAD` | OFF     | glslang for live GLSL reload. Never in release. A game module fits an engine built either way. |
| `SENCHA_ENABLE_RENDER_PROFILING` | ON | The renderer's GPU timers, captures and debug views ([instrumentation.md](renderer/instrumentation.md)). A game module fits an engine built either way. |
| `SENCHA_SEPARATE_SYMBOLS`  | OFF (ON in `shipping`) | Debug information in a file beside each binary that ships. See [A shipping build](#a-shipping-build). |
| `SENCHA_BUILD_ID`          | empty   | The id every program of this build states. See [Build ids](#build-ids). |
| `SENCHA_ENABLE_TSAN`       | OFF     | ThreadSanitizer (GCC/Clang). |
| `SENCHA_WARNINGS_AS_ERRORS` | OFF (ON in `dev`) | Compiler warnings fail the build. See [Warnings](#warnings). |
| `SENCHA_COMPONENT_CODEGEN_EXECUTABLE` | empty | A prebuilt `sencha-component-codegen` to run instead of building the tool. See [The component generator on MSVC](#the-component-generator-on-msvc). |

Override any of them on a classic configure with `-DSENCHA_ENABLE_FOO=ON/OFF`.

## A shipping build

A shipped game is a small program of its own, its module, the shared engine and SDL, in one
folder with its packages:

```
loss-function          the program a player starts
game.so                the game module
libsencha_engine.so
libSDL3.so.0
engine.spak            the engine's content
shared.spak client.spak
launch.json            what the program runs
```

[launch.md](gameplay/launch.md) has the program and `launch.json`. Nothing in the folder is
found through an environment variable or a wrapper script: on Linux each file looks for what
it needs beside itself (`$ORIGIN`), and Windows looks there first.

```sh
cmake --preset shipping -DSENCHA_ENGINE_CONTENT_PACKAGE=$PWD/build/share/sencha/engine.spak
cmake --build --preset shipping --parallel
cmake --install build-shipping --component sencha-fps-template --prefix /tmp/game
```

The install component is named by the project's `id` and holds the
program, the module, the engine and SDL. On Windows it also holds the other libraries the engine
needs, such as FreeType; on Linux those are the system's. The packages come from a build with
the cook ([pipeline.md](assets/pipeline.md), "The sencha tool"). The
`ShippedGame.*` tests put each template together this way and start it from another folder.

**Symbols.** Binaries carry none. Each has its debug information in a file of its own,
`<binary>.debug` or a `.pdb`, which the component `<id>-symbols` installs. An SDK holds the engine's beside its library. Keep that file for
every build given to anybody: no later build's fits. gdb finds a `.debug` file beside its
binary.

### Build ids

A build id says which build a program is from. The program states it in the first line of its
log and in render captures, and `sencha package --build <id>` puts one in a package, which the
log states as it mounts it. Nothing compares them while the game runs.

It is the commit the program's own sources are at, with `-dirty` after it when tracked files
differ, or `SENCHA_BUILD_ID` when that is given. It is empty outside a git repository. It is
found again at each build and compiled into the game's program and `app` alone, so a commit
does not rebuild the engine. The engine states an id only when its own build was given
`SENCHA_BUILD_ID`, which a build that makes an SDK should be. Its version is always there.

## The component generator on MSVC

`sencha-component-codegen` links Clang's libraries, which no MSVC toolchain
carries. Build the tool as its own project against an LLVM release archive
(`clang+llvm-<version>-x86_64-pc-windows-msvc`), then hand the binary to the
engine configure:

```sh
cmake -S tools/component-codegen -B build-codegen -DClang_DIR=C:/llvm/lib/cmake/clang
cmake --build build-codegen --config Release
cmake --install build-codegen --config Release --prefix C:/sencha-codegen
cmake -B build -DSENCHA_COMPONENT_CODEGEN_EXECUTABLE=C:/sencha-codegen/bin/sencha-component-codegen.exe ...
```

The tool is built in Release because the archive's libraries link the release
CRT; the engine configuration is independent of it. The Windows CI job in
`.github/workflows/ci.yml` is the worked example.

A prebuilt generator must come from the same revision as the headers: the
configure asks it for `--format-version` and refuses one whose companion format
is not the one `core/metadata/ComponentDefinition.h` reads. An installed SDK
makes the same check of its shipped generator from `find_package(Sencha)`.

## The engine's exports on MSVC

GCC, Clang and MinGW export every visible symbol of the shared engine. MSVC
exports only what it is told to, and a DLL can export at most 65,535 symbols.
Exporting everything the engine's objects contain goes far past that, because
most of it is inline functions and template instantiations.

So `tools/export-table` reads the objects just before the engine links and
exports the functions defined in exactly one source file. An inline function or
a template instantiation is left out, because any code that uses one compiles
its own copy from the header.

Three rules follow for engine code:

- A template whose body is in a `.cpp` file cannot be used from outside the
  engine on MSVC. Put the body in the header, or write a full specialization.
- A global variable is not exported. Reach it through a function.
- A `static` inside an inline function, or an `inline` variable, is a separate
  variable in the engine and in each game module. Shared state belongs in a
  `.cpp` file.

Each link prints how many functions it exported. Past the limit the link fails
with `LNK1189`. The tool reads x64 objects only. Objects compiled with `/GL` have
no symbol table to read, so it refuses them too.

## Text on Windows

The engine keeps text and paths as narrow strings. Windows normally converts
those through the system code page, which loses any character the page lacks: a
user folder with a Japanese name cannot be opened on an English system.

So every program calls `sencha_utf8_code_page()` from `cmake/SenchaCodePage.cmake`,
which embeds a manifest that makes UTF-8 the program's code page. It covers the
environment, the command line and file paths, and needs Windows 10 version 1903 or
later. A game module takes the code page of the program that loads it. A new
program calls the function and joins the `programs_read_text_as_utf8` test.
`sencha_game_executable` calls it for a game's own program.

## Warnings

Every first-party target calls `sencha_warnings()` from
[`cmake/SenchaWarnings.cmake`](../cmake/SenchaWarnings.cmake), which is the one
place the warning set is defined: `-Wall -Wextra -Wshadow -Wnon-virtual-dtor -Wmismatched-tags`
on GCC and Clang, `/W4 /permissive-` on MSVC. Third-party targets never call it,
and the tree builds clean.

`SENCHA_WARNINGS_AS_ERRORS` adds `-Werror` (`/WX`). The `dev` preset sets it ON,
so `tsan` and `ci` inherit it and a new warning fails the build where
it is introduced. To get past one mid-change:

```sh
cmake --preset dev -DSENCHA_WARNINGS_AS_ERRORS=OFF
```

`release` and `profile` deliberately leave it OFF. Warnings from optimization
passes vary with the compiler version, and a toolchain upgrade must not be able
to block a shipping build.

Fix warnings at the cause; do not add `-Wno-*`. A third-party implementation body
included into a first-party translation unit is the one exception, and it is
guarded at the include site — see
`engine/src/graphics/vulkan/VulkanMemoryAllocatorImpl.cpp`.

## Joint engine and game development

An external game project can join the engine source build without moving into
the Sencha repository or installing a new SDK after each engine change:

```sh
cmake --preset dev -DSENCHA_GAME_PROJECT_DIR=../my-game
cmake --build build --target my_game_module --parallel
```

The external project must support `add_subdirectory()` and build its module
with `sencha_game_module()`. It links the in-tree `sencha::engine`, so the host
and module always receive the same ABI fingerprint. Leaving
`SENCHA_GAME_PROJECT_DIR` empty preserves the normal engine-only build.

## Starter templates and the SDK

`templates/` holds the five starter games. Each is a complete project that
refers to nothing outside its own directory, and the SDK installs them as
source under `share/sencha/templates/<name>/` (never their build trees, cook
output, or per-user state). A new game starts as a copy of one: Kyusu's
Project workspace ("New Project...") offers the installed templates, or copy a directory by hand and
build it against the SDK:

```sh
cmake --install build --prefix /path/to/sencha-sdk
cp -r /path/to/sencha-sdk/share/sencha/templates/fps ~/my-game
cmake -S ~/my-game -B ~/my-game/build -DCMAKE_PREFIX_PATH=/path/to/sencha-sdk
cmake --build ~/my-game/build
```

"Sencha's own content", below, has where the installed engine and editor find theirs.

In-tree, `SENCHA_BUILD_TEMPLATES` names the templates built with the engine
(all five by default), each writing `templates/<name>/build/game.so`. It is a
cache variable: an existing build tree keeps its list until told otherwise.

## Sencha's own content

The engine has content of its own (`engine/assets`: the pause menu, water, splashes) and so has
the editor (`editor/ui`, its themes, meshes and branding). The build cooks and packages it into
`share/sencha` of the build tree, the target `sencha_shipped_content`, and an install copies that
folder:

| Path | Holds |
|---|---|
| `share/sencha/engine.spak` | the engine's content, which every game mounts |
| `share/sencha/content/` | its sources, for a game's stylesheets to include and Kyusu to show |
| `share/sencha/editor/ui.spak`, `share/sencha/editor/ui/` | the editor's UI, the same two ways |
| `share/sencha/editor/{themes,meshes,branding}/` | what the editor reads as files |

Nothing cooked is in the repository. Editing a file under `engine/assets` or `editor/ui` and
building brings the package up to date. The engine looks for `engine.spak` beside its library,
where a shipped game has it, and then in `share/sencha` beside the folder its library is in, so `CMAKE_INSTALL_LIBDIR` has to be directly under the prefix; configuring with
another says so.

**To see an edit at once**, point the program at the source folder, which it then watches:

```sh
SENCHA_ENGINE_CONTENT=$PWD/engine/assets SENCHA_EDITOR_RESOURCES=$PWD/editor kyusu
```

Kyusu cooks a folder it mounts, after the engine has reported that one never cooked has no manifest
yet. A game does not, so run `sencha cook engine/assets` once before
starting one. Both leave a `.cooked` there, which git ignores.

**A build without the cook** (`SENCHA_ENABLE_COOK=OFF`), and a cross build, cannot make the package. Give it one from
a build that can, with `-DSENCHA_ENGINE_CONTENT_PACKAGE=<engine.spak>`; it is put in place and
installed the same way. Without that the build has no engine content, and a game reports that
when it starts.

## Third-party linkage

**ImGui is an OBJECT library.** The engine is the single ImGui provider: a game
module links only `sencha::engine` yet may call ImGui for its debug panels, so
the engine carries those symbols on its exported surface. The Windows export
table is generated from the shared library's own object files, and symbols that
arrive from a linked static library are not in it, which would leave every such
module with unresolved ImGui symbols. A consumer needs the ImGui headers (public
debug/ and serialization headers name them) but not the objects, so only the
header directories go on the public interface.

**RmlUi is STATIC and PRIVATE**, the opposite treatment for the opposite reason:
nothing outside `engine/src/ui/` calls it (`cmake/CheckConfinement.cmake`
enforces that), so it is not re-exported, not on the install interface, and the
SDK does not ship its headers. PIC comes from `CMAKE_POSITION_INDEPENDENT_CODE`
at the root, so the static library links into the shared engine cleanly. Cooking a package, parsing and laying out a document
and driving presentation models need no device, and the headless UI tests keep
that honest.

**zstd, like Recast, is an OBJECT library with hidden symbols, and PRIVATE.** Its own headers mark
every function for export, so the build defines that mark empty; a system library in the same
process may carry another zstd. `scripts/check_engine_hides_zstd.sh` looks at the built engine on
Linux. A DLL is not covered: MinGW exports everything it holds. Windows binds a name to the DLL it
came from, so two copies do not mix there.
It is built with no assembly and no threads, which gives one input one output on every machine.

**Vulkan is headers to everyone and a loader to nobody.** The engine opens the
loader through [volk](https://github.com/zeux/volk) when `VulkanInstanceService` is
constructed, so a headless host, a cook or a test starts on a machine that has none.
Without one a windowed host logs why and does not start. volk is STATIC and PRIVATE:
its functions are the engine's own, and every engine source that calls `vk*` includes
`<volk.h>`. `VK_NO_PROTOTYPES` is on the public interface, so a `vk*` call in an editor,
a game module or a public header does not compile; what they need is an engine type, such
as `BufferlessPass` or `ImmediatePipeline`. The device tests load a copy of volk for
themselves. `scripts/check_vulkan_linkage.sh` holds the built binaries to this. Building
still needs the Vulkan SDK, for its headers and `glslc`.

### Confined libraries

One folder may name each of these, and `cmake/CheckConfinement.cmake` fails when any other source
file includes its header or uses its names. A comment counts too. It has one rule for each, run by the
ctest named after it, and needs no build:

| Rule and ctest | Confined | To | Because |
|---|---|---|---|
| `physics_isolation` | Jolt | `engine/src/physics/` | physics headers speak Sencha's types, and the cook bakes shapes through `CollisionShapeBuild.h` |
| `navigation_isolation` | Recast, Detour | `engine/src/navigation/` | the cook builds tiles through `NavTileBuild.h` |
| `net_isolation` | platform sockets | `engine/src/net/`, its tests, and the editor's local socket | the protocol and sessions are written and tested without one |
| `ui_isolation` | RmlUi | `engine/src/ui/` | an installed header that named it would make the SDK ship its headers |
| `solid_boolean_isolation` | Manifold | `level/src/brush/SolidBoolean.cpp` | the solver can be replaced behind one file |
| `compression_isolation` | zstd | `engine/src/core/compression/` | as for RmlUi |

A new library that must stay in one place is a `confine()` line there, which is all its
ctest needs. A second place for one of these is a decision to review, not a formality. A rule
fails when one of its patterns finds nothing even where the library is allowed, since that pattern
must be wrong.

## Without presets (CMake < 3.23)

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Headless

`app --headless` ([launch.md](gameplay/launch.md) has the other flags) builds no window and no graphics
services, and runs the frame loop anyway: async commits drain, zone residency
resolves, the tick scheduler paces fixed ticks, and the schedule's simulation
phases run. The render phases are not registered at all. This is the
dedicated-host shape and the CI simulation-soak shape.

```sh
app --headless --game path/to/game.so --content-root path/to/assets +map levels/<name>
```

A headless host runs until something asks it to stop. `Ctrl-C` and `SIGTERM`
both shut it down through the ordinary exit path, so the world tears down and
connected peers are told rather than the process vanishing; so does typing
`quit` at its terminal, `Engine::RequestExit()`, and
`+set app.exit_after_frames <n>`. There is no window to close, so a host with
none of those runs forever — which is correct for a server.

Its terminal is its console. Anything typed there runs as a console command
(`net.max_peers 8`, `quit`), and the startup script's output is logged, so which
map loaded and which port an ephemeral bind actually took are visible without a
window. A host started with its input closed simply has no console; it is not an
error. Everything it logs is also kept in a file, whose path is one of the first lines
it prints; `--logs <dir|none>` moves or stops it (`docs/architecture/logging.md`).

The pacing default is twice the fixed tick rate, derived from
`time.fixed_tick_rate` rather than written down separately: a frame that presents
nothing is still the frame that pumps the network, and nothing else paces a loop
with no vsync. `+set r.target_fps <n>` overrides it.

The game module has to cooperate, and the bundled `templates/fps/` does: its
asset stack composes without graphics services, holding everything except the
caches that own GPU resources. A scene that references meshes or textures still
loads there — an asset of a kind this process cannot hold is declined rather
than failing the load, so a host gets the entities and collision it simulates
with and no bodies to draw. A module of your own needs the same treatment:
reach for `Engine::TryGraphics()` rather than `Engine::Graphics()`.

Nobody plays in a dedicated host. That is a separate fact from having no
graphics (`EngineRuntimeConfig::HasLocalPlayer`, set by `--headless`), because
the two come apart: a scripted client is headless *with* a player. The authority
simulates every peer's pawn; it just never provisions one of its own.

### Packaging a server and a client

```sh
scripts/package_bundle.sh --content ~/MyProject --map levels/EntranceHall --out /tmp/bundles
```

Writes two self-contained directories — a dedicated server and a client that
joins one — carrying the game's program, its module, cooked content, the engine
and SDL. They come from `--build`, a build of the engine that also built the game: a template, or the
project it was configured with (`SENCHA_GAME_PROJECT_DIR`). Both ends must be
built from the same source: a mismatch is refused at the handshake.

### From the editor

`playserver [map]` in Kyusu launches the same pair: a headless authority and a
windowed client joined to it, after saving and cooking as Play does
(`docs/editor/level-design.md`, "Play"). `editor.pie.host_port` picks the port. This is the
topology a shipped session runs, and unlike a listen server it does not make the
host's rendering compete with the client's.

## Cleaning a dirty tree

Build output is ignored by `.gitignore`, but if a tree has accumulated junk:

```sh
git clean -ndX     # dry run — review what would be deleted
git clean -fdX     # delete all ignored files (NOT just build dirs)
```

Or just remove the build trees:

```sh
rm -rf build build-* out install
```

To recover from an accidental in-source configure (the root CMakeLists blocks
it, but a stray `CMakeCache.txt`/`CMakeFiles/` can be left behind):

```sh
rm -rf CMakeCache.txt CMakeFiles
```

## compile_commands.json

Every configure writes `compile_commands.json` into its build dir. Point clangd
at it, or symlink the one you use to the repo root:

```sh
ln -sf build/compile_commands.json compile_commands.json
```
