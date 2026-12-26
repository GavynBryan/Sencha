# sencha_level: the level as authored (brushes, entities, the scenes and worlds that
# hold them) and the cook that turns one into what the engine loads. It names no
# editor, window or graphics device, so a program with none of them can cook
# (editor/ARCHITECTURE.md, "The authored level is a library").
# Not installed: a game links the engine and sencha_cook, and the tools link this.

file(GLOB_RECURSE SENCHA_LEVEL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE SENCHA_LEVEL_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

add_library(sencha_level STATIC
    ${SENCHA_LEVEL_SOURCES}
    ${SENCHA_LEVEL_HEADERS}
)
add_library(sencha::level ALIAS sencha_level)
target_link_libraries(sencha_level PUBLIC sencha::cook)
target_include_directories(sencha_level PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
sencha_engine_arithmetic(sencha_level)
sencha_warnings(sencha_level)

# Manifold: the solid boolean behind brush subtraction and hidden-face removal
# (docs/plans/brush-subtract-and-cook-cleanup.md). Apache-2.0. STATIC and
# PRIVATE, serial, with nothing downloaded; only brush/SolidBoolean.cpp may
# include it (cmake/CheckSolidBooleanIsolation.cmake). The runtime never
# evaluates a boolean.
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
target_link_libraries(sencha_level PRIVATE manifold)

sencha_generate_component_metadata(sencha_level
    INCLUDE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/src"
    HEADERS
        src/document/BrushComponents.h
        src/document/DecalComponent.h
        src/document/EntityNameComponent.h
        src/document/NoteComponent.h
)
