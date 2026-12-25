# sencha_cook: everything that turns authored sources into what the engine loads,
# and keeps a running process's content current with them. It links the engine; the
# engine never links it (docs/assets/architecture.md, "The cook is a library").
# Added only when SENCHA_ENABLE_COOK is ON.

set(SENCHA_COOK_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")

file(GLOB_RECURSE SENCHA_COOK_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE SENCHA_COOK_HEADERS CONFIGURE_DEPENDS "${SENCHA_COOK_INCLUDE_DIR}/*.h")

# bc7enc.c and mikktspace.c are plain C.
enable_language(C)

# SOURCE_SUBDIR names a directory these repositories do not have, so
# FetchContent_MakeAvailable downloads each without add_subdirectory: only their
# sources are wanted, and bc7enc's own CMakeLists builds a test program.
include(FetchContent)
# BC block encoders for the texture cook: bc7enc (BC7), rgbcx (BC4/BC5), and
# bc7decomp, which the tests decode with.
FetchContent_Declare(
    bc7enc
    GIT_REPOSITORY https://github.com/richgel999/bc7enc.git
    GIT_TAG        f66c2e489b07138f2673a2fb3d27c1aa1d565c48
    SOURCE_SUBDIR  sencha-does-not-build-this
)
# glTF parsing for the mesh cook.
FetchContent_Declare(
    cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG        bbeb5b0b070ddacddac6852fb72143eb68454937 # v1.15
    SOURCE_SUBDIR  sencha-does-not-build-this
)
# Tangent generation for the mesh cook.
FetchContent_Declare(
    mikktspace
    GIT_REPOSITORY https://github.com/mmikk/MikkTSpace.git
    GIT_TAG        3e895b49d05ea07e4c2133156cfa94369e19e409
    SOURCE_SUBDIR  sencha-does-not-build-this
)
# SVG parsing and rasterization for vector art.
FetchContent_Declare(
    nanosvg
    GIT_REPOSITORY https://github.com/memononen/nanosvg.git
    GIT_TAG        239e102ec2c691f2902e20ace2ed36ee4a35cfe6
    SOURCE_SUBDIR  sencha-does-not-build-this
)
FetchContent_MakeAvailable(bc7enc cgltf mikktspace nanosvg)

# A target of their own, so the first-party warning set never binds to them.
add_library(sencha_cook_thirdparty OBJECT
    "${bc7enc_SOURCE_DIR}/bc7enc.c"
    "${bc7enc_SOURCE_DIR}/bc7decomp.cpp"
    "${mikktspace_SOURCE_DIR}/mikktspace.c"
)
target_include_directories(sencha_cook_thirdparty SYSTEM PUBLIC
    "${bc7enc_SOURCE_DIR}"
    "${mikktspace_SOURCE_DIR}")

# Static: only programs link it, never a game module, so a process holds one copy.
add_library(sencha_cook STATIC
    ${SENCHA_COOK_SOURCES}
    ${SENCHA_COOK_HEADERS}
    $<TARGET_OBJECTS:sencha_cook_thirdparty>
)
add_library(sencha::cook ALIAS sencha_cook)
set_target_properties(sencha_cook PROPERTIES EXPORT_NAME cook)
target_link_libraries(sencha_cook PUBLIC sencha_engine)
target_include_directories(sencha_cook PUBLIC
    "$<BUILD_INTERFACE:${SENCHA_COOK_INCLUDE_DIR}>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_include_directories(sencha_cook SYSTEM PRIVATE
    "${bc7enc_SOURCE_DIR}"
    "${cgltf_SOURCE_DIR}"
    "${mikktspace_SOURCE_DIR}"
    "${nanosvg_SOURCE_DIR}/src")
sencha_engine_arithmetic(sencha_cook)
sencha_warnings(sencha_cook)

# What a game's own tests link beside sencha::engine and GoogleTest, which the game
# finds itself (docs/ui/architecture.md §12). Header-only; it cooks the UI sources it
# lays out.
add_library(sencha_testing INTERFACE)
add_library(sencha::testing ALIAS sencha_testing)
set_target_properties(sencha_testing PROPERTIES EXPORT_NAME testing)
target_include_directories(sencha_testing INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/testing>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_link_libraries(sencha_testing INTERFACE sencha_cook)

install(TARGETS sencha_cook sencha_testing
    EXPORT SenchaTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY "${SENCHA_COOK_INCLUDE_DIR}/" "${CMAKE_CURRENT_SOURCE_DIR}/testing/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
