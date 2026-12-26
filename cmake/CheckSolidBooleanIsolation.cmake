# Enforces the solid boolean firewall: Manifold is an implementation detail of
# level/src/brush/SolidBoolean.cpp, which speaks BrushMesh and
# plain types. No other first-party file may include a Manifold header or name
# its namespace, so the solver can be replaced behind one file.
#
# Run standalone (no build needed):
#   cmake -P cmake/CheckSolidBooleanIsolation.cmake

cmake_minimum_required(VERSION 3.20)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

set(ALLOWED "/level/src/brush/SolidBoolean\\.cpp$")

set(VIOLATIONS "")

file(GLOB_RECURSE FIRST_PARTY_FILES
    "${REPO}/engine/*.h" "${REPO}/engine/*.cpp"
    "${REPO}/cook/*.h" "${REPO}/cook/*.cpp"
    "${REPO}/level/*.h" "${REPO}/level/*.cpp"
    "${REPO}/editor/*.h" "${REPO}/editor/*.cpp"
    "${REPO}/app/*.h" "${REPO}/app/*.cpp"
    "${REPO}/test/*.h" "${REPO}/test/*.cpp"
)
foreach(file ${FIRST_PARTY_FILES})
    if(file MATCHES "${ALLOWED}")
        continue()
    endif()

    file(READ "${file}" content)
    file(RELATIVE_PATH rel "${REPO}" "${file}")

    string(REGEX MATCH "#[ \t]*include[ \t]*[<\"]manifold/" inc_hit "${content}")
    if(inc_hit)
        list(APPEND VIOLATIONS "${rel} includes a Manifold header (it must stay behind brush/SolidBoolean.cpp)")
    endif()

    string(REGEX MATCH "manifold::" ns_hit "${content}")
    if(ns_hit)
        list(APPEND VIOLATIONS "${rel} names the manifold namespace outside brush/SolidBoolean.cpp")
    endif()
endforeach()

if(VIOLATIONS)
    foreach(v ${VIOLATIONS})
        message(WARNING "solid boolean isolation: ${v}")
    endforeach()
    list(LENGTH VIOLATIONS n)
    message(FATAL_ERROR "solid boolean isolation check failed: ${n} violation(s)")
endif()

message(STATUS "solid boolean isolation OK (Manifold confined to brush/SolidBoolean.cpp)")
