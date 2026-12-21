# Programs and tests over a game module built by sencha_game_module(), which
# includes this file. MODULE names that target everywhere below. Call them from the
# project's own CMakeLists.txt, or a file it include()s: the project's directory
# is where they find its assets. Unit tests need GoogleTest found first
# (find_package(GTest)); the SDK does not carry it.

# The checks beside this file's repository; an SDK's package config names its own.
if(NOT SENCHA_CODE_CHECKS_DIR)
    set(SENCHA_CODE_CHECKS_DIR "${CMAKE_CURRENT_LIST_DIR}/../scripts")
endif()

# What every one of them needs: the module's headers and generated companions,
# the module built first, and SENCHA_GAME_CONTENT_ROOT, the project's assets.
function(_sencha_game_test_target target module)
    add_dependencies(${target} ${module})
    target_include_directories(${target} PRIVATE "$<TARGET_PROPERTY:${module},INCLUDE_DIRECTORIES>")
    target_compile_definitions(${target} PRIVATE "$<TARGET_PROPERTY:${module},COMPILE_DEFINITIONS>")
    target_compile_options(${target} PRIVATE "$<TARGET_PROPERTY:${module},COMPILE_OPTIONS>")
    target_compile_definitions(${target} PRIVATE SENCHA_GAME_CONTENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets")
endfunction()

# A test's program is in no install, so it is told where the engine's content is.
function(_sencha_game_test_properties test)
    set_tests_properties(${test} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    if(SENCHA_ENGINE_CONTENT_ROOT)
        set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT "SENCHA_ENGINE_CONTENT=${SENCHA_ENGINE_CONTENT_ROOT}")
    endif()
endfunction()

# sencha_game_unit_tests(<test> MODULE <module> SOURCES <src>...)
#
# One GoogleTest program, built as <test>_tests and run as the ctest <test>. The
# module's own code is linked in (its object files, compiled as the module
# compiled them), so a case calls any of it directly. sencha::testing, the
# headless UI fixture, is linked when the engine was built with it.
function(sencha_game_unit_tests test)
    cmake_parse_arguments(ARG "" "MODULE" "SOURCES" ${ARGN})
    set(program ${test}_tests)
    add_executable(${program} ${ARG_SOURCES} "$<TARGET_OBJECTS:${ARG_MODULE}>")
    target_link_libraries(${program} PRIVATE sencha::engine GTest::gtest_main)
    if(TARGET sencha::testing)
        target_link_libraries(${program} PRIVATE sencha::testing)
    endif()
    _sencha_game_test_target(${program} ${ARG_MODULE})
    add_test(NAME ${test} COMMAND ${program})
    _sencha_game_test_properties(${test})
endfunction()

# sencha_game_probe(<program> MODULE <module> SOURCES <src>...)
#
# A program that loads the built module and runs it, through app/GameModuleRun.h.
function(sencha_game_probe program)
    cmake_parse_arguments(ARG "" "MODULE" "SOURCES" ${ARGN})
    add_executable(${program} ${ARG_SOURCES})
    target_link_libraries(${program} PRIVATE sencha::engine)
    _sencha_game_test_target(${program} ${ARG_MODULE})
    set_target_properties(${program} PROPERTIES SENCHA_GAME_MODULE ${ARG_MODULE})
endfunction()

# sencha_game_probe_test(<test> PROBE <program> [ARGS <arg>...] [TIMEOUT <seconds>])
#
# Runs a probe from the project directory, as: <module file> <content root> <arg>...
function(sencha_game_probe_test test)
    cmake_parse_arguments(ARG "" "PROBE;TIMEOUT" "ARGS" ${ARGN})
    get_target_property(module ${ARG_PROBE} SENCHA_GAME_MODULE)
    add_test(NAME ${test} COMMAND ${ARG_PROBE} "$<TARGET_FILE:${module}>" "${CMAKE_CURRENT_SOURCE_DIR}/assets" ${ARG_ARGS})
    _sencha_game_test_properties(${test})
    if(ARG_TIMEOUT)
        set_tests_properties(${test} PROPERTIES TIMEOUT ${ARG_TIMEOUT})
    endif()
endfunction()

# sencha_game_complexity_test(<test> TREES <dir>...)
#
# No function in those directories may grow past the limit, or past its count in
# the project's scripts/complexity_baseline.tsv. The script reports itself
# skipped when SENCHA_LIZARD_EXECUTABLE, or lizard on PATH, is not found.
function(sencha_game_complexity_test test)
    cmake_parse_arguments(ARG "" "" "TREES" ${ARGN})
    find_package(Python3 COMPONENTS Interpreter QUIET)
    find_program(SENCHA_LIZARD_EXECUTABLE lizard)
    if(NOT Python3_Interpreter_FOUND)
        return()
    endif()
    add_test(NAME ${test}
        COMMAND ${Python3_EXECUTABLE} "${SENCHA_CODE_CHECKS_DIR}/check_complexity.py" check
                --root "${CMAKE_CURRENT_SOURCE_DIR}" --lizard ${SENCHA_LIZARD_EXECUTABLE} --trees ${ARG_TREES})
    set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
endfunction()
