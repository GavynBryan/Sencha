include("${CMAKE_CURRENT_LIST_DIR}/SenchaBuildId.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/SenchaCodePage.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/SenchaProgramResources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/SenchaSeparateSymbols.cmake")

# sencha_game_executable(<target> MODULE <module target> PROJECT <file.senchaproj>)
#
# The program a player starts: a small executable over the shared engine that runs what the
# launch.json beside it names (docs/gameplay/launch.md, "A game's own executable"). The project
# file says what the game is: the program is named by its `id`, and carries its `name`, `version`
# and `icon`. Where it is built it has a launch.json for the project's content, so it runs there.
#
# `cmake --install <build> --component <id> --prefix <folder>` puts the program, the module,
# the engine and SDL in one folder, where each finds the others. The component <id>-symbols
# has the symbol files of a build that separates them.
function(sencha_game_executable target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "MODULE;PROJECT" "")
    if(NOT TARGET "${ARG_MODULE}" OR NOT ARG_PROJECT)
        message(FATAL_ERROR "sencha_game_executable(${target}) needs MODULE, a game module's target, and PROJECT, a .senchaproj")
    endif()
    get_filename_component(_project "${ARG_PROJECT}" ABSOLUTE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_project}")
    file(READ "${_project}" _json)
    foreach(_field id name version icon)
        string(JSON _${_field} ERROR_VARIABLE _error GET "${_json}" ${_field})
        if(_error)
            set(_${_field} "")
        endif()
    endforeach()
    # IsApplicationId (core/config/AppConfig.h) has the same rule.
    if(NOT _id MATCHES "^[a-z0-9]+(-[a-z0-9]+)*$" OR _name STREQUAL "")
        message(FATAL_ERROR "${_project} has to say what the game is: an `id` of lower-case letters, digits and "
                            "single dashes, which names its program and its saves folder, and a `name` for players")
    endif()
    get_filename_component(_folder "${_project}" DIRECTORY)
    if(_icon)
        get_filename_component(_icon "${_icon}" ABSOLUTE BASE_DIR "${_folder}")
    endif()

    add_executable(${target} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SenchaGameMain.cpp")
    target_link_libraries(${target} PRIVATE sencha::engine)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${_id}" WIN32_EXECUTABLE ON
        PDB_NAME "${_id}-program") # or it would share <id>.pdb with a module of that name
    if(MSVC)
        # A windowed program would otherwise have to start at WinMain.
        target_link_options(${target} PRIVATE /ENTRY:mainCRTStartup)
    endif()
    sencha_build_id(${target} "${CMAKE_CURRENT_SOURCE_DIR}")
    sencha_utf8_code_page(${target})
    sencha_program_resources(${target} NAME "${_name}" VERSION "${_version}" ICON "${_icon}")
    sencha_separate_symbols(${target})

    _sencha_launch_where_built(${target} ${ARG_MODULE} "${_folder}" "${_json}")

    set_target_properties(${target} ${ARG_MODULE} PROPERTIES INSTALL_RPATH "$ORIGIN")
    install(TARGETS ${target} ${ARG_MODULE}
        RUNTIME DESTINATION . COMPONENT ${_id} EXCLUDE_FROM_ALL
        LIBRARY DESTINATION . COMPONENT ${_id} EXCLUDE_FROM_ALL)
    _sencha_install_engine(${_id})
    _sencha_install_what_the_engine_needs(${ARG_MODULE} ${_id})
    sencha_install_symbols(${target} ${_id}-symbols)
    sencha_install_symbols(${ARG_MODULE} ${_id}-symbols)
endfunction()

# Writes launch.json beside the program in the build folder.
function(_sencha_launch_where_built target module folder project)
    set(_app "{}")
    foreach(_field id name version)
        string(JSON _value ERROR_VARIABLE _error GET "${project}" ${_field})
        if(NOT _error)
            _sencha_json_text(_value "${_value}")
            string(JSON _app SET "${_app}" ${_field} "${_value}")
        endif()
    endforeach()
    set(_content "[]")
    string(JSON _count ERROR_VARIABLE _error LENGTH "${project}" contentRoots)
    if(NOT _error AND _count GREATER 0)
        math(EXPR _last "${_count} - 1")
        foreach(_at RANGE ${_last})
            string(JSON _root GET "${project}" contentRoots ${_at})
            get_filename_component(_root "${_root}" ABSOLUTE BASE_DIR "${folder}")
            _sencha_json_text(_root "${_root}")
            string(JSON _content SET "${_content}" ${_at} "${_root}")
        endforeach()
    endif()
    string(JSON _launch SET "{}" app "${_app}")
    string(JSON _launch SET "${_launch}" module "\"$<TARGET_FILE:${module}>\"")
    string(JSON _launch SET "${_launch}" content "${_content}")
    file(GENERATE OUTPUT "$<TARGET_FILE_DIR:${target}>/launch.json" CONTENT "${_launch}\n")
endfunction()

function(_sencha_json_text out text)
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\\\"" text "${text}")
    set(${out} "\"${text}\"" PARENT_SCOPE)
endfunction()

function(_sencha_install_engine component)
    get_target_property(_from_sdk sencha::engine IMPORTED)
    if(_from_sdk)
        install(PROGRAMS "$<TARGET_FILE:sencha::engine>" DESTINATION . COMPONENT ${component} EXCLUDE_FROM_ALL)
        install(CODE [[
            set(_library "$<TARGET_FILE:sencha::engine>")
            cmake_path(REPLACE_EXTENSION _library LAST_ONLY pdb OUTPUT_VARIABLE _pdb)
            set(_found FALSE)
            foreach(_file "${_library}.debug" "${_pdb}")
                if(EXISTS "${_file}")
                    file(INSTALL "${_file}" DESTINATION "${CMAKE_INSTALL_PREFIX}")
                    set(_found TRUE)
                endif()
            endforeach()
            if(NOT _found)
                message(STATUS "This SDK has no symbols for the engine, so a crash in it cannot be read")
            endif()]]
            COMPONENT ${component}-symbols EXCLUDE_FROM_ALL)
    else()
        install(TARGETS sencha_engine
            RUNTIME DESTINATION . COMPONENT ${component} EXCLUDE_FROM_ALL
            LIBRARY DESTINATION . COMPONENT ${component} EXCLUDE_FROM_ALL
            ARCHIVE DESTINATION . COMPONENT ${component}-import EXCLUDE_FROM_ALL)
        sencha_install_symbols(sencha_engine ${component}-symbols)
    endif()
endfunction()

# SDL, and on Windows every other library that the engine or the module needs and Windows does not have.
function(_sencha_install_what_the_engine_needs module component)
    # A package's targets are seen only in the folder that asked for it, and below.
    find_package(SDL3 REQUIRED CONFIG)
    if(WIN32)
        set(_copy [[
            file(GET_RUNTIME_DEPENDENCIES LIBRARIES "$<TARGET_FILE:sencha::engine>" "$<TARGET_FILE:@module@>"
                DIRECTORIES "$<TARGET_FILE_DIR:sencha::engine>" "$<TARGET_FILE_DIR:SDL3::SDL3-shared>"
                RESOLVED_DEPENDENCIES_VAR _needed UNRESOLVED_DEPENDENCIES_VAR _nowhere
                PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" POST_EXCLUDE_REGEXES "[/\\\\][Ss]ystem32[/\\\\]")
            if(_nowhere)
                message(FATAL_ERROR "The game needs ${_nowhere}, and nothing beside the engine or SDL has it")
            endif()
            file(INSTALL ${_needed} DESTINATION "${CMAKE_INSTALL_PREFIX}")]])
        string(REPLACE "@module@" "${module}" _copy "${_copy}")
    else()
        # Under the name programs ask for, which is a link to the file.
        set(_copy [[
            file(COPY_FILE "$<TARGET_FILE:SDL3::SDL3-shared>"
                "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3-shared>")]])
    endif()
    install(CODE "${_copy}" COMPONENT ${component} EXCLUDE_FROM_ALL)
endfunction()
