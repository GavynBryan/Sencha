# sencha_build_id(<target> <folder>)
#
# Gives the target SenchaBuildId.h, which defines SENCHA_BUILD_ID: the cache value of that name,
# or the commit <folder> is at. Found at build time, so it belongs on a program small enough to
# build again at each commit, never on a library. docs/building.md, "Build ids".
include_guard(GLOBAL)

set(SENCHA_BUILD_ID "" CACHE STRING
    "The id every program of this build states. Empty takes the commit its own sources are at")

function(sencha_build_id target folder)
    set(_header "${CMAKE_CURRENT_BINARY_DIR}/${target}-build-id/SenchaBuildId.h")
    add_custom_target(${target}_build_id
        COMMAND ${CMAKE_COMMAND} "-DBUILD_ID=${SENCHA_BUILD_ID}" "-DFOLDER=${folder}" "-DOUTPUT=${_header}"
                -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/WriteBuildId.cmake"
        BYPRODUCTS "${_header}"
        COMMENT "Finding the build id of ${target}"
        VERBATIM)
    add_dependencies(${target} ${target}_build_id)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${target}-build-id")
endfunction()
