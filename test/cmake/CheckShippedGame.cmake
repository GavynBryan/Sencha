# Puts a game together as a player has it and starts it with no window, from another folder.
#
#   cmake -DBUILD=<build folder> [-DCONFIG=<configuration>] -DPROGRAM=<sencha_game_executable target>
#         -DPROJECT=<file.senchaproj> -DENGINE=<engine.spak> -DPACKAGES=<file.spak>[;...]
#         [-DBUILD_ID=<id>] [-DPACKAGE_BUILD=<id>] [-DSYMBOLS=ON] -DWORK=<folder to use> -P CheckShippedGame.cmake
#
# Fails unless it runs, says which game and build it is, loads its first level with no error, keeps its log in
# the player's folder, and finds every library that is not the system's in its own folder.
cmake_minimum_required(VERSION 3.21)

set(_game "${WORK}/game")
set(_elsewhere "${WORK}/elsewhere")
set(_symbols "${WORK}/symbols")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${_game}" "${_elsewhere}" "${_symbols}")

set(_config "")
if(CONFIG)
    set(_config --config "${CONFIG}")
endif()
foreach(_part "${PROGRAM}|${_game}" "${PROGRAM}-symbols|${_symbols}")
    string(REPLACE "|" ";" _part "${_part}")
    list(GET _part 0 _component)
    list(GET _part 1 _folder)
    execute_process(COMMAND ${CMAKE_COMMAND} --install "${BUILD}" ${_config} --component ${_component} --prefix "${_folder}"
        COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
endforeach()

file(READ "${PROJECT}" _project)
string(JSON _id GET "${_project}" id)
string(JSON _name GET "${_project}" name)
string(JSON _version GET "${_project}" version)

get_filename_component(_assets "${PROJECT}" DIRECTORY)
string(APPEND _assets "/assets")
file(GLOB _levels RELATIVE "${_assets}" "${_assets}/levels/*.sscene")
list(SORT _levels)
list(GET _levels 0 _level)
string(REGEX REPLACE "\\.sscene$" "" _level "${_level}")

file(COPY_FILE "${ENGINE}" "${_game}/engine.spak")
set(_content "")
foreach(_package IN LISTS PACKAGES)
    file(COPY "${_package}" DESTINATION "${_game}")
    get_filename_component(_file "${_package}" NAME)
    list(APPEND _content "\"${_file}\"")
endforeach()
list(JOIN _content ", " _content)
file(GLOB _module RELATIVE "${_game}" "${_game}/game.*")
file(WRITE "${_game}/launch.json" "{
  \"app\": { \"id\": \"${_id}\", \"name\": \"${_name}\", \"version\": \"${_version}\" },
  \"module\": \"${_module}\",
  \"content\": [ ${_content} ]
}
")

file(GLOB _program "${_game}/${_id}" "${_game}/${_id}.exe")
if(NOT _program)
    message(FATAL_ERROR "the component '${PROGRAM}' installed no program named '${_id}'")
endif()

# A build folder's libraries may be found by a path written in a file, which another machine has not.
file(GLOB _libraries "${_game}/*.so*" "${_game}/*.dll")
file(GET_RUNTIME_DEPENDENCIES EXECUTABLES "${_program}" LIBRARIES ${_libraries}
    RESOLVED_DEPENDENCIES_VAR _resolved UNRESOLVED_DEPENDENCIES_VAR _unresolved
    DIRECTORIES "${_game}" PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-")
foreach(_library IN LISTS _resolved)
    get_filename_component(_folder "${_library}" DIRECTORY)
    string(TOLOWER "${_library}" _lower)
    if(NOT _folder STREQUAL _game AND (_lower MATCHES "sencha|sdl3" OR NOT _lower MATCHES "^(/lib|/usr/lib|[a-z]:[/\\]windows)"))
        message(SEND_ERROR "'${_library}' is not in the game's own folder")
    endif()
endforeach()
if(_unresolved)
    message(SEND_ERROR "nothing holds ${_unresolved}")
endif()

if(SYMBOLS)
    file(GLOB _separate "${_symbols}/*")
    list(LENGTH _separate _count)
    if(_count LESS 3)
        message(SEND_ERROR "the program, its module and the engine each have symbols, and these are all there are: ${_separate}")
    endif()
endif()

file(WRITE "${WORK}/no-input" "")
set(ENV{SDL_AUDIO_DRIVER} dummy)
foreach(_variable XDG_CONFIG_HOME XDG_DATA_HOME APPDATA LOCALAPPDATA)
    set(ENV{${_variable}} "${WORK}/player")
endforeach()
foreach(_variable LD_LIBRARY_PATH SENCHA_ENGINE_CONTENT DISPLAY WAYLAND_DISPLAY)
    unset(ENV{${_variable}})
endforeach()
execute_process(
    COMMAND "${_program}" --headless +map "${_level}" +set app.exit_after_frames 400
    WORKING_DIRECTORY "${_elsewhere}"
    INPUT_FILE "${WORK}/no-input"
    OUTPUT_VARIABLE _said ERROR_VARIABLE _said RESULT_VARIABLE _result TIMEOUT 120)

set(_build "")
if(BUILD_ID)
    set(_build " (build ${BUILD_ID})")
endif()
set(_packaged "")
if(PACKAGE_BUILD)
    set(_packaged "assets, build ${PACKAGE_BUILD})")
endif()
foreach(_expected "this is ${_name} ${_version}${_build}" "${_packaged}" "mounted '${_game}/engine.spak'" "loading '${_level}'")
    string(FIND "${_said}" "${_expected}" _at)
    if(_at EQUAL -1)
        message(SEND_ERROR "it did not say: ${_expected}")
        set(_wrong TRUE)
    endif()
endforeach()
file(GLOB_RECURSE _logs "${WORK}/player/sencha/${_id}/*.log")
if(NOT _logs)
    message(SEND_ERROR "it kept no log in the folder its id names, ${WORK}/player/sencha/${_id}")
endif()
file(GLOB_RECURSE _written "${_elsewhere}/*")
if(_written)
    message(SEND_ERROR "it wrote where it was started: ${_written}")
endif()
if(NOT _result EQUAL 0 OR _wrong OR _said MATCHES "\\[ERROR\\]")
    message(FATAL_ERROR "'${_program}' ended with ${_result}:\n${_said}")
endif()
