file(GLOB_RECURSE LEVEL_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE LEVEL_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

# The editor splits into an authoring library and the shell that hosts it. The
# authoring half (document, brush kernel, mesh edit, workspace, edit modes,
# viewport math, cook) touches neither the UI runtime nor Vulkan, so the
# headless test targets link it instead of each re-listing its sources; the
# shell half (app entry, panels, render passes, SDL and window plumbing) is what
# needs a GPU and a window. Anything under these paths is shell.
set(LEVEL_SHELL_PATTERNS
    "/src/app/"
    "/src/ui/"
    "/src/render/"
    "/src/viewport/EditorViewportCameraSystem\\.cpp$"
    "/src/document/DocumentFileActions\\.cpp$"
    "/src/project/PieDriver\\.cpp$"
)

set(LEVEL_AUTHORING_SOURCES ${LEVEL_SOURCES})
foreach(_pattern IN LISTS LEVEL_SHELL_PATTERNS)
    list(FILTER LEVEL_AUTHORING_SOURCES EXCLUDE REGEX "${_pattern}")
endforeach()

# These render sources carry no GPU dependency and the authoring layer uses
# them: the light gather feeds the cook, the preview buffer backs tool
# previews, and the brush bake cache and draw set (residency and retention
# rules) are tested headlessly through injected GPU callbacks. The document and
# scene stages, the placement ghost (a placement staged exactly as a level
# places it) and the draft preview build their queues on the CPU through the
# queue builder, and are tested headlessly without an asset environment.
list(APPEND LEVEL_AUTHORING_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/EditorLightGather.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/PreviewBuffer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/BrushBakeCache.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/BrushDrawSet.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/FluidSurfaceDraws.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/BrushFaceHighlight.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/SceneRenderQueueBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/DocumentStage.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/DraftPreview.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/SceneSourceStage.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render/PlacementGhost.cpp"
)

# An authored workflow's controller is not shell. It presents through a document
# rather than drawing one, so it has no GPU or window dependency and is
# testable headlessly.
list(APPEND LEVEL_AUTHORING_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/CookProfilesModal.cpp"
)

set(LEVEL_SHELL_SOURCES ${LEVEL_SOURCES})
list(REMOVE_ITEM LEVEL_SHELL_SOURCES ${LEVEL_AUTHORING_SOURCES})

# Viewport shader pipeline: each entry is source|stage|embedded-variable. The
# generated headers land in ${CMAKE_CURRENT_BINARY_DIR}/generated/shaders/.
set(LEVEL_SHADERS
    "grid.vert.glsl|vert|kGridVertSpv"
    "grid.frag.glsl|frag|kGridFragSpv"
    "viewport_backdrop.vert.glsl|vert|kViewportBackdropVertSpv"
    "viewport_backdrop.frag.glsl|frag|kViewportBackdropFragSpv"
    "editor_solid.vert.glsl|vert|kEditorSolidVertSpv"
    "editor_solid.frag.glsl|frag|kEditorSolidFragSpv"
)

set(LEVEL_GENERATED_HEADERS "")
foreach(_entry IN LISTS LEVEL_SHADERS)
    string(REPLACE "|" ";" _entry "${_entry}")
    list(GET _entry 0 _file)
    list(GET _entry 1 _stage)
    list(GET _entry 2 _var)
    sencha_compile_shader(
        SOURCE     "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_file}"
        STAGE      "${_stage}"
        INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/engine/shaders"
        OUTPUT_SPV _spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_spv}"
        VAR_NAME   "${_var}"
        OUT_HEADER _header
    )
    list(APPEND LEVEL_GENERATED_HEADERS "${_header}")
endforeach()

add_library(level_authoring STATIC
    ${LEVEL_AUTHORING_SOURCES}
    ${LEVEL_HEADERS}
)

# PUBLIC: authoring headers include editor_common headers, and the shell and the
# test targets must compile against the same view of the engine that this
# library did (editor_common's Vulkan/debug-UI defines change engine layouts).
target_link_libraries(level_authoring PUBLIC editor_common)
sencha_warnings(level_authoring)

# Manifold: the solid boolean behind brush subtraction and hidden-face removal
# (docs/plans/brush-subtract-and-cook-cleanup.md). Apache-2.0. STATIC and
# PRIVATE, serial, with nothing downloaded; only brush/SolidBoolean.cpp may
# include it (cmake/CheckSolidBooleanIsolation.cmake). Editor-only: the
# runtime never evaluates a boolean.
include(FetchContent)
set(MANIFOLD_PAR       OFF CACHE BOOL "" FORCE)
set(MANIFOLD_TEST      OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CBIND     OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PYBIND    OFF CACHE BOOL "" FORCE)
set(MANIFOLD_DOWNLOADS OFF CACHE BOOL "" FORCE)
set(_sencha_saved_build_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF)
FetchContent_Declare(
    manifold
    GIT_REPOSITORY https://github.com/elalish/manifold.git
    GIT_TAG        2800e3b453e4c16b4c28530d8cdaa6451d423369 # v4.0.0
)
FetchContent_MakeAvailable(manifold)
set(BUILD_SHARED_LIBS "${_sencha_saved_build_shared}")
target_link_libraries(level_authoring PRIVATE manifold)
target_include_directories(level_authoring PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
sencha_generate_component_metadata(level_authoring
    INCLUDE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/src"
    HEADERS
        src/document/BrushComponents.h
        src/document/EntityNameComponent.h
        src/document/NoteComponent.h
)

# The level editor's shell: its composition root, panels, render passes and
# SDL/window plumbing. A library so the application that hosts the level
# workspace links it rather than compiling it.
add_library(level_editor STATIC
    ${LEVEL_SHELL_SOURCES}
    ${LEVEL_GENERATED_HEADERS}
)

target_link_libraries(level_editor PUBLIC level_authoring)
sencha_warnings(level_editor)
target_include_directories(level_editor PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

target_compile_definitions(level_editor PRIVATE
    # Dev-time editor visual assets (e.g. camera.glb). Packaging will replace
    # this with a resolved install path.
    SENCHA_EDITOR_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/meshes"
)
