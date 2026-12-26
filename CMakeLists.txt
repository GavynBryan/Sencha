cmake_minimum_required(VERSION 3.21)

# Out-of-source builds only. Configuring in the source tree scatters CMakeCache,
# CMakeFiles/, generated shaders, etc. across the repo -- the exact mess this
# project's build hygiene is meant to avoid. Use: cmake -S . -B build
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR
        "In-source builds are forbidden. Run from the repo root:\n"
        "  cmake -S . -B build\n"
        "  cmake --build build\n"
        "(or use a preset: cmake --preset dev). Remove the stray CMakeCache.txt "
        "and CMakeFiles/ this attempt just created before retrying.")
endif()

# VERSION is the engine SDK version: the semantic version of the published
# binary product (engine + editor + app + headers), distinct from the per-build
# ABI fingerprint in engine/CMakeLists.txt. The fingerprint catches accidental
# binary skew between a host and a module; this version is the human-meaningful
# release a game project targets via find_package(Sencha <version>).
project(Sencha VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The engine is a shared library (game modules and tools must share ONE copy of
# its globals/registries — see docs/plans/sencha-level-editor/02-...md §2.1).
# Position-independent code everywhere so the static third-party deps (Jolt,
# imgui, …) link cleanly into the shared engine, and game modules stay PIC.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Windows searches an executable's own directory for a DLL and has no rpath
# equivalent, so a test or tool built into its own subdirectory cannot find
# sencha_engine.dll. Collect the runtime artifacts in one directory there. The
# per-target layout stays on the platforms where rpath already resolves this,
# because scripts and docs address those paths.
if(WIN32)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

# Emit compile_commands.json for clangd and other tooling. It lands in the
# build dir; symlink the chosen one to the repo root if your editor needs it.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Export compile_commands.json" FORCE)

enable_testing()

# Standard bin/lib/include destinations for the install/export of the SDK
# (engine-roadmap.md: SDK boundary, shipped). Included at the root so every subdirectory's
# install rules and the engine's INSTALL_INTERFACE include dir agree on layout.
include(GNUInstallDirs)

# Physics backend firewall: Jolt must stay behind engine/src/physics/. Same
# standalone-script form as the framework guard so it runs under ctest without
# building the engine or Jolt.
add_test(NAME physics_isolation
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckPhysicsIsolation.cmake")

# One owner for gravity: its strength is written in world/WorldGravity.h and
# nowhere else in engine, editor, template or host code.
add_test(NAME gravity_single_owner
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckGravityOwner.cmake")

# One writer for an entity's gravity: SetGravityFrame in world/GravityFrame.h.
add_test(NAME gravity_frame_single_writer
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckGravityFrameWriter.cmake")

# Transport firewall, on the same terms: platform sockets stay behind
# engine/src/net/ so the protocol, channel, and session layers can be written
# and tested without one.
add_test(NAME net_isolation
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckNetIsolation.cmake")

# Render-domain firewall, inverted: graphics/vulkan/ owns the backend, and
# engine/{include,src}/render must stay clean so render policy can be read and
# tested without a device. The one licensed exception is the closed recording
# set in render/pass/ -- the per-backend surface a second backend would twin.
add_test(NAME render_isolation
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckRenderIsolation.cmake")

# Navigation backend firewall: Recast and Detour stay behind
# engine/src/navigation/, so every public header and the cook reach them only
# through Sencha's own navigation types.
add_test(NAME navigation_isolation
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckNavigationIsolation.cmake")

# RmlUi firewall, on the same terms as the physics one: the retained authored UI
# runtime owns RmlUi behind engine/src/ui/rml/, so every other first-party file --
# the installed public headers above all -- stays free of it.
add_test(NAME ui_isolation
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckUiIsolation.cmake")

# Solid boolean firewall: Manifold stays behind the level editor's
# brush/SolidBoolean.cpp, which speaks BrushMesh, so the solver can be replaced
# behind one file.
add_test(NAME solid_boolean_isolation
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/cmake/CheckSolidBooleanIsolation.cmake")

# All SENCHA_ENABLE_* feature flags are declared here, before any subdirectory
# consumes them.
include("${CMAKE_SOURCE_DIR}/cmake/SenchaOptions.cmake")

# sencha_warnings(): the first-party diagnostic set. Included here so every
# subdirectory can call it, and after SenchaOptions.cmake because it reads
# SENCHA_WARNINGS_AS_ERRORS.
include("${CMAKE_SOURCE_DIR}/cmake/SenchaWarnings.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/SenchaCodePage.cmake")

if(SENCHA_ENABLE_TSAN AND SENCHA_ENABLE_ASAN)
    message(FATAL_ERROR "SENCHA_ENABLE_TSAN and SENCHA_ENABLE_ASAN are mutually exclusive")
endif()

if(SENCHA_ENABLE_TSAN)
    if(MSVC)
        message(FATAL_ERROR "SENCHA_ENABLE_TSAN requires GCC or Clang")
    endif()
    add_compile_options(-fsanitize=thread -g)
    add_link_options(-fsanitize=thread)
endif()

if(SENCHA_ENABLE_ASAN)
    if(MSVC)
        message(FATAL_ERROR "SENCHA_ENABLE_ASAN requires GCC or Clang")
    endif()
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address)
endif()

# The files that instantiate every component's schema exceed MSVC's default section limit.
if(MSVC)
    add_compile_options(/bigobj)
endif()

# Static link the C++ runtime so executables don't depend on MinGW DLLs at runtime.
if(MINGW)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static")
endif()

# The component metadata generator, built or taken prebuilt before the engine
# that runs it. The tool links no engine code.
add_subdirectory(tools/component-codegen)
add_subdirectory(tools/export-table)

add_subdirectory(engine)
if(SENCHA_ENABLE_COOK)
    add_subdirectory(cook)
    add_subdirectory(level)
endif()

add_subdirectory(app)
if(SENCHA_ENABLE_COOK)
    add_subdirectory(editor)
endif()
add_subdirectory(example)

# The starter templates, built in-tree against the engine so they always share
# the host's ABI fingerprint during engine development (each template's
# CMakeLists.txt detects in-tree vs standalone-SDK use).
if(SENCHA_BUILD_TEMPLATES)
    add_subdirectory(templates)
endif()

# During joint engine and game development, an external game can join this
# build so its module always uses the host's exact ABI fingerprint. The game
# remains a standalone project and can still build against an installed SDK.
if(SENCHA_GAME_PROJECT_DIR)
    get_filename_component(SENCHA_GAME_PROJECT_DIR_ABSOLUTE
        "${SENCHA_GAME_PROJECT_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    if(NOT EXISTS "${SENCHA_GAME_PROJECT_DIR_ABSOLUTE}/CMakeLists.txt")
        message(FATAL_ERROR
            "SENCHA_GAME_PROJECT_DIR does not contain CMakeLists.txt: "
            "${SENCHA_GAME_PROJECT_DIR_ABSOLUTE}")
    endif()
    add_subdirectory(
        "${SENCHA_GAME_PROJECT_DIR_ABSOLUTE}"
        "${CMAKE_BINARY_DIR}/game-project")
endif()

if(SENCHA_ENABLE_COOK)
    add_subdirectory(test)
endif()
