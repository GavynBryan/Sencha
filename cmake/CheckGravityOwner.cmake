# Enforces one owner for gravity (docs/physics/rigid-bodies.md, "The world's
# gravity"): standard gravity is written once, as WorldGravity's default. Other
# code asks WorldGravityOf(world), and content scales what that answers.
#
# Comments count: a number restated in prose goes stale as a copy in code does.
#
# Run standalone (no build needed):
#   cmake -P cmake/CheckGravityOwner.cmake

cmake_minimum_required(VERSION 3.20)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(OWNER "engine/include/world/WorldGravity.h")
# 9.8, 9.81, 9.80665, but not the end of a longer number such as 179.8.
set(STANDARD_GRAVITY "(^|[^0-9A-Za-z_.])9\\.8[0-9]*")

set(SOURCES "")
foreach(tree engine cook level editor templates example app tools)
    foreach(extension h hpp inl cpp)
        file(GLOB_RECURSE found RELATIVE "${REPO}" "${REPO}/${tree}/*.${extension}")
        list(APPEND SOURCES ${found})
    endforeach()
endforeach()
list(FILTER SOURCES EXCLUDE REGEX "^(templates|example)/[^/]+/build/")

set(VIOLATIONS "")
foreach(source ${SOURCES})
    file(READ "${REPO}/${source}" content)
    string(REGEX MATCHALL "${STANDARD_GRAVITY}" hits "${content}")
    list(LENGTH hits count)
    if(source STREQUAL OWNER)
        if(NOT count EQUAL 1)
            list(APPEND VIOLATIONS "${source} writes standard gravity ${count} times, not once")
        endif()
    elseif(count GREATER 0)
        list(APPEND VIOLATIONS "${source} writes its own gravity instead of asking WorldGravityOf(world)")
    endif()
endforeach()

if(NOT OWNER IN_LIST SOURCES)
    list(APPEND VIOLATIONS "${OWNER} is missing")
endif()

if(VIOLATIONS)
    foreach(v ${VIOLATIONS})
        message(WARNING "gravity owner: ${v}")
    endforeach()
    list(LENGTH VIOLATIONS n)
    message(FATAL_ERROR "gravity owner check failed: ${n} violation(s)")
endif()

list(LENGTH SOURCES source_count)
message(STATUS "gravity owner OK (one definition, ${source_count} files read)")
