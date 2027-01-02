# Starts every template of a shipping build as a player would: test/cmake/CheckShippedGame.cmake for each.
#
#   cmake -DBUILD=<shipping build> [-DCONFIG=<configuration>] -DPACKAGES_FROM=<build whose tests were run>
#         [-DBUILD_ID=<id>] -DWORK=<folder to use> -P scripts/check_shipping_templates.cmake
#
# A shipping build cannot make packages, so they come from a build that can.
cmake_minimum_required(VERSION 3.21)

set(_repository "${CMAKE_CURRENT_LIST_DIR}/..")
file(GLOB_RECURSE _engine "${BUILD}/engine.spak")
list(LENGTH _engine _engines)
if(NOT _engines EQUAL 1)
    message(FATAL_ERROR "'${BUILD}' should have one engine.spak, and has: ${_engine}")
endif()
foreach(_template blank fps arena platformer horror)
    file(GLOB _packages "${PACKAGES_FROM}/test/packages/${_template}/*.spak")
    if(NOT _packages)
        message(FATAL_ERROR "'${PACKAGES_FROM}' has no packages of ${_template}: run its ShippedGame tests first")
    endif()
    execute_process(
        COMMAND ${CMAKE_COMMAND} "-DBUILD=${BUILD}" "-DCONFIG=${CONFIG}"
                "-DPROJECT=${_repository}/templates/${_template}/project.senchaproj" "-DENGINE=${_engine}"
                "-DPACKAGES=${_packages}" "-DBUILD_ID=${BUILD_ID}" -DSYMBOLS=ON "-DWORK=${WORK}/${_template}"
                -P "${_repository}/test/cmake/CheckShippedGame.cmake"
        RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(SEND_ERROR "${_template} does not ship")
    else()
        message(STATUS "${_template} ships")
    endif()
endforeach()
