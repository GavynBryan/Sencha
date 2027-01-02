include("${CMAKE_CURRENT_LIST_DIR}/SenchaBuildId.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/SenchaCodePage.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/SenchaProgramResources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/SenchaSeparateSymbols.cmake")

# sencha_game_executable(<target> MODULE <module target> PROJECT <file.senchaproj>)
#
# The program a player starts: a small executable over the shared engine that runs what the
# launch.json beside it names (docs/gameplay/launch.md, "A game's own executable"). The project
# file says what the game is: the file is named by its `id`, and carries its `name`, `version`
# and `icon`.
#
# `cmake --install <build> --component <target> --prefix <folder>` puts the program, the module,
# the engine and SDL in one folder, where each finds the others. The component <target>-symbols
# has the symbol files of a build that separates them.
function(sencha_game_executable target)
    cmake_parse_arguments(ARG "" "MODULE;PROJECT" "" ${ARGN})
    get_filename_component(_project "${ARG_PROJECT}" ABSOLUTE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_project}")
    file(READ "${_project}" _json)
    foreach(_field id name version icon)
        string(JSON _${_field} ERROR_VARIABLE _missing GET "${_json}" ${_field})
        if(_missing)
            set(_${_field} "")
        endif()
    endforeach()
    if(NOT _id MATCHES "^[a-z0-9]+(-[a-z0-9]+)*$" OR _name STREQUAL "")
        message(FATAL_ERROR "${_project} has to say what the game is: an `id` of lower-case letters, digits and "
                            "single dashes, which names its program and its saves folder, and a `name` for players")
    endif()
    if(_icon)
        get_filename_component(_folder "${_project}" DIRECTORY)
        get_filename_component(_icon "${_icon}" ABSOLUTE BASE_DIR "${_folder}")
    endif()

    add_executable(${target} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SenchaGameMain.cpp")
    target_link_libraries(${target} PRIVATE sencha::engine)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${_id}" WIN32_EXECUTABLE ON)
    if(MSVC)
        # A windowed program would otherwise have to start at WinMain.
        target_link_options(${target} PRIVATE /ENTRY:mainCRTStartup)
    endif()
    sencha_build_id(${target} "${CMAKE_CURRENT_SOURCE_DIR}")
    sencha_utf8_code_page(${target})
    sencha_program_resources(${target} NAME "${_name}" VERSION "${_version}" ICON "${_icon}")
    sencha_separate_symbols(${target})

    set_target_properties(${target} ${ARG_MODULE} PROPERTIES INSTALL_RPATH "$ORIGIN")
    install(TARGETS ${target} ${ARG_MODULE}
        RUNTIME DESTINATION . COMPONENT ${target} EXCLUDE_FROM_ALL
        LIBRARY DESTINATION . COMPONENT ${target} EXCLUDE_FROM_ALL)
    sencha_install_engine_beside(${target})
    sencha_install_symbols(${target} ${target}-symbols)
    sencha_install_symbols(${ARG_MODULE} ${target}-symbols)
endfunction()

# The engine and SDL, in the folder the component installs to.
function(sencha_install_engine_beside component)
    get_target_property(_from_sdk sencha::engine IMPORTED)
    if(_from_sdk)
        install(PROGRAMS "$<TARGET_FILE:sencha::engine>" DESTINATION . COMPONENT ${component} EXCLUDE_FROM_ALL)
    else()
        install(TARGETS sencha_engine
            RUNTIME DESTINATION . COMPONENT ${component} EXCLUDE_FROM_ALL
            LIBRARY DESTINATION . COMPONENT ${component} EXCLUDE_FROM_ALL
            ARCHIVE DESTINATION . COMPONENT ${component}-import EXCLUDE_FROM_ALL)
        sencha_install_symbols(sencha_engine ${component}-symbols)
    endif()
    # A package's targets are seen only in the folder that asked for it, and below.
    find_package(SDL3 REQUIRED CONFIG)
    if(WIN32)
        # All the engine needs that Windows does not have, which SDL's folder holds.
        set(_copy [[
            file(GET_RUNTIME_DEPENDENCIES LIBRARIES "$<TARGET_FILE:sencha::engine>"
                DIRECTORIES "$<TARGET_FILE_DIR:SDL3::SDL3-shared>"
                RESOLVED_DEPENDENCIES_VAR _needed UNRESOLVED_DEPENDENCIES_VAR _
                PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" POST_EXCLUDE_REGEXES "[/\\\\][Ss]ystem32[/\\\\]")
            file(INSTALL ${_needed} DESTINATION "${CMAKE_INSTALL_PREFIX}")]])
    else()
        # Under the name programs ask for, which is a link to the file.
        set(_copy [[
            file(COPY_FILE "$<TARGET_FILE:SDL3::SDL3-shared>"
                "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3-shared>")]])
    endif()
    install(CODE "${_copy}" COMPONENT ${component} EXCLUDE_FROM_ALL)
endfunction()
