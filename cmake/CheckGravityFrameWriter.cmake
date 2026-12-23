# Enforces one writer for an entity's gravity (docs/physics/rigid-bodies.md, "An
# entity's own gravity"): SetGravityFrame changes a GravityFrame, and nothing else
# takes one it could change. A reader asks GravityOf(world, entity), or GravityIn
# where a query already reads the column.
#
# TryGet is refused for reading too: this cannot tell a const World from a mutable one.
#
# Run standalone (no build needed):
#   cmake -P cmake/CheckGravityFrameWriter.cmake

cmake_minimum_required(VERSION 3.20)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(ALLOWED
    # The writer.
    "engine/src/world/GravityFrame.cpp"
    # Puts back what SetGravityFrame made on another machine.
    "engine/src/net/ReplicationInterpolation.cpp"
    # Stores what a file says as SetGravityFrame would.
    "engine/src/world/GravityFrameSerializer.cpp"
)
set(MUTABLE_ACCESS
    "(Write|TryGet|InitializeComponent|AddComponent|SetComponent|RemoveComponent)<GravityFrame>|[^A-Za-z0-9_]AddComponent\\([^;]*[^A-Za-z0-9_]GravityFrame{")

set(SOURCES "")
foreach(tree engine editor templates example app tools)
    foreach(extension h hpp inl cpp)
        file(GLOB_RECURSE found RELATIVE "${REPO}" "${REPO}/${tree}/*.${extension}")
        list(APPEND SOURCES ${found})
    endforeach()
endforeach()
list(FILTER SOURCES EXCLUDE REGEX "^(templates|example)/[^/]+/build/")

set(VIOLATIONS "")
foreach(allowed ${ALLOWED})
    if(NOT allowed IN_LIST SOURCES)
        list(APPEND VIOLATIONS "${allowed} is allowed and does not exist")
    endif()
endforeach()
list(REMOVE_ITEM SOURCES ${ALLOWED})
foreach(source ${SOURCES})
    file(READ "${REPO}/${source}" content)
    if(content MATCHES "${MUTABLE_ACCESS}")
        list(APPEND VIOLATIONS "${source} takes a GravityFrame it could change: call SetGravityFrame, or read through GravityOf")
    endif()
endforeach()

if(VIOLATIONS)
    foreach(v ${VIOLATIONS})
        message(WARNING "gravity frame writer: ${v}")
    endforeach()
    list(LENGTH VIOLATIONS n)
    message(FATAL_ERROR "gravity frame writer check failed: ${n} violation(s)")
endif()

list(LENGTH SOURCES source_count)
message(STATUS "gravity frame writer OK (${source_count} files read)")
