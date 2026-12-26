# Holds each library and platform interface to the one place that may name it. The
# reasons are in docs/building.md, "Confined libraries".
#
# Reads every first-party source file, comments aside, and runs without a build:
#   cmake -DRULE=physics -P cmake/CheckConfinement.cmake

cmake_minimum_required(VERSION 3.20)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(INCLUDES "#[ \t]*include[ \t]*[<\"]")
# CMake's regular expressions have no \b.
set(NAME_STARTS "(^|[^A-Za-z0-9_])")
set(NAME_ENDS "([^A-Za-z0-9_]|$)")

# confine(<rule> <what> TO <path regex>... NAMED_BY <regex>...)
function(confine rule what)
    if(NOT rule STREQUAL RULE)
        return()
    endif()
    cmake_parse_arguments(PARSE_ARGV 2 CONFINED "" "" "TO;NAMED_BY")
    set(RULE_FOUND TRUE PARENT_SCOPE)

    set(sources "")
    foreach(tree engine cook level editor app example templates test)
        foreach(extension h hpp inl c cpp)
            file(GLOB_RECURSE found RELATIVE "${REPO}" "${REPO}/${tree}/*.${extension}")
            list(APPEND sources ${found})
        endforeach()
    endforeach()
    list(FILTER sources EXCLUDE REGEX "/(build[^/]*|_deps)/")

    set(violations 0)
    set(inside 0)
    foreach(source IN LISTS sources)
        file(READ "${REPO}/${source}" content)
        string(REGEX REPLACE "/\\*[^*]*\\*+([^/*][^*]*\\*+)*/" "" content "${content}")
        string(REGEX REPLACE "//[^\n]*" "" content "${content}")
        set(named "")
        foreach(pattern IN LISTS CONFINED_NAMED_BY)
            if(content MATCHES "${pattern}")
                set(named "${CMAKE_MATCH_0}")
                break()
            endif()
        endforeach()
        if(named STREQUAL "")
            continue()
        endif()
        set(allowed FALSE)
        foreach(place IN LISTS CONFINED_TO)
            if(source MATCHES "^${place}")
                set(allowed TRUE)
            endif()
        endforeach()
        if(allowed)
            math(EXPR inside "${inside} + 1")
        else()
            math(EXPR violations "${violations} + 1")
            string(STRIP "${named}" named)
            message(WARNING "${source} names ${what} ('${named}'), which stays in ${CONFINED_TO}")
        endif()
    endforeach()

    if(violations)
        message(FATAL_ERROR "${rule} confinement: ${violations} files name ${what} from outside")
    endif()
    # A pattern that matches nothing where it is allowed would match nothing anywhere.
    if(inside EQUAL 0)
        message(FATAL_ERROR "${rule} confinement: no file in ${CONFINED_TO} names ${what}, so this check proves nothing")
    endif()
    message(STATUS "${rule} confinement OK (${what}: ${inside} files in ${CONFINED_TO})")
endfunction()

confine(physics "Jolt"
    TO engine/src/physics/
    NAMED_BY "${INCLUDES}Jolt/" "JPH::")
confine(navigation "Recast or Detour"
    TO engine/src/navigation/
    NAMED_BY "${INCLUDES}(Recast|Detour)[A-Za-z]*\\.h"
             "(dtNavMesh|dtPolyRef|dtMeshTile|dtQueryFilter|dtStatus|rcContext|rcConfig|rcHeightfield|rcPolyMesh)")
confine(net "a platform socket"
    TO engine/src/net/ test/net/ editor/common/src/ipc/LineSocket\\.cpp
    NAMED_BY "${INCLUDES}(sys/socket|netinet/|arpa/|winsock2|ws2tcpip|netdb)"
             "${NAME_STARTS}(sockaddr(_in6?)?|recvfrom|sendto|WSAStartup)${NAME_ENDS}")
confine(ui "RmlUi"
    TO engine/src/ui/
    NAMED_BY "${INCLUDES}RmlUi/" "Rml::")
confine(solid_boolean "Manifold"
    TO level/src/brush/SolidBoolean\\.cpp
    NAMED_BY "${INCLUDES}manifold/" "manifold::")
confine(compression "zstd"
    TO engine/src/core/compression/
    NAMED_BY "${INCLUDES}zstd" "${NAME_STARTS}ZSTD_")

if(NOT RULE_FOUND)
    message(FATAL_ERROR "no confinement rule is named '${RULE}'")
endif()
