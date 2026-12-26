# SenchaShippedContent.cmake
#
# The content Sencha ships of its own: the engine's (engine/assets) and the editor's UI
# (editor/ui), cooked and packaged by the build into the folder ShippedFolder() finds,
# share/sencha beside the engine library's. docs/building.md, "Sencha's own content".
#
# Programs and tests that mount it depend on the sencha_shipped_content target, which is
# there whatever the options.
include_guard(GLOBAL)

if(CMAKE_INSTALL_LIBDIR MATCHES "/")
    message(FATAL_ERROR
        "CMAKE_INSTALL_LIBDIR is '${CMAKE_INSTALL_LIBDIR}'. Sencha finds its content in share/sencha beside the "
        "library's folder, so that folder has to be directly under the prefix: pass -DCMAKE_INSTALL_LIBDIR=lib.")
endif()

add_custom_target(sencha_shipped_content ALL)

# A generator with several configurations adds a folder of its own under the library's.
get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
set(_library_folder "${CMAKE_BINARY_DIR}/engine")
if(WIN32)
    set(_library_folder "${CMAKE_BINARY_DIR}/bin")
endif()
if(NOT _multi_config)
    set(_library_folder "${CMAKE_BINARY_DIR}")
endif()
set(SENCHA_SHIPPED_FOLDER "${_library_folder}/share/sencha")

if(NOT SENCHA_ENABLE_COOK OR CMAKE_CROSSCOMPILING)
    set(SENCHA_ENGINE_CONTENT_PACKAGE "" CACHE FILEPATH
        "An engine.spak from another build, for one that cannot run the sencha tool to use and install")
    if(SENCHA_ENGINE_CONTENT_PACKAGE)
        file(MAKE_DIRECTORY "${SENCHA_SHIPPED_FOLDER}")
        file(COPY_FILE "${SENCHA_ENGINE_CONTENT_PACKAGE}" "${SENCHA_SHIPPED_FOLDER}/engine.spak" ONLY_IF_DIFFERENT)
        install(FILES "${SENCHA_SHIPPED_FOLDER}/engine.spak" DESTINATION share/sencha)
    else()
        message(STATUS "No engine content: this build cannot run the sencha tool, and SENCHA_ENGINE_CONTENT_PACKAGE names none")
    endif()
    return()
endif()

# sencha_ship_folder(<source> <name>): the folder's files, as share/sencha/<name>.
function(sencha_ship_folder source name)
    file(GLOB_RECURSE _files RELATIVE "${source}" CONFIGURE_DEPENDS "${source}/*")
    list(FILTER _files EXCLUDE REGEX "(^|/)\\.")
    string(MAKE_C_IDENTIFIER "shipped_${name}" _target)
    set(_stamp "${CMAKE_CURRENT_BINARY_DIR}/${_target}.stamp")
    # Rewritten only when it changes, which is how a file that is gone gets the folder made again.
    set(_list "${CMAKE_CURRENT_BINARY_DIR}/${_target}.files")
    list(JOIN _files "\n" _lines)
    file(CONFIGURE OUTPUT "${_list}" CONTENT "${_lines}\n" @ONLY)
    list(TRANSFORM _files PREPEND "${source}/")
    add_custom_command(OUTPUT "${_stamp}"
        COMMAND ${CMAKE_COMMAND} "-DSOURCE=${source}" "-DDESTINATION=${SENCHA_SHIPPED_FOLDER}/${name}"
                "-DFILES=${_list}" -P "${CMAKE_SOURCE_DIR}/cmake/MirrorFolder.cmake"
        COMMAND ${CMAKE_COMMAND} -E touch "${_stamp}"
        DEPENDS ${_files} "${_list}" "${CMAKE_SOURCE_DIR}/cmake/MirrorFolder.cmake"
        COMMENT "Copying ${name}"
        VERBATIM)
    add_custom_target(${_target} DEPENDS "${_stamp}")
    add_dependencies(sencha_shipped_content ${_target})
    install(DIRECTORY "${source}/" DESTINATION "share/sencha/${name}" PATTERN ".*" EXCLUDE)
endfunction()

# sencha_ship_package(<source> <name> <package> [NEEDS <package>]): the folder as above, and
# cooked and packaged as share/sencha/<package>. NEEDS is one whose sources its cook reads.
function(sencha_ship_package source name package)
    cmake_parse_arguments(ARG "" "NEEDS" "" ${ARGN})
    sencha_ship_folder("${source}" "${name}")
    string(MAKE_C_IDENTIFIER "shipped_${name}" _sources)
    string(MAKE_C_IDENTIFIER "shipped_${package}" _target)
    set(_stamp "${CMAKE_CURRENT_BINARY_DIR}/${_target}.stamp")
    set(_needs "")
    if(ARG_NEEDS)
        string(MAKE_C_IDENTIFIER "shipped_${ARG_NEEDS}" _needed)
        set(_needs "${CMAKE_CURRENT_BINARY_DIR}/${_needed}.stamp")
    endif()
    # This tree's content, whatever the shell points a running game at. The tool's own leaks are
    # not the build's business in an address sanitizer build.
    set(_sencha ${CMAKE_COMMAND} -E env --unset=SENCHA_ENGINE_CONTENT ASAN_OPTIONS=detect_leaks=0
        $<TARGET_FILE:sencha>)
    set(_folder "${SENCHA_SHIPPED_FOLDER}/${name}")
    # A stamp, because a package that comes out the same leaves its file as old as it was.
    add_custom_command(OUTPUT "${_stamp}"
        BYPRODUCTS "${SENCHA_SHIPPED_FOLDER}/${package}"
        COMMAND ${_sencha} cook "${_folder}"
        COMMAND ${_sencha} package "${_folder}" "${SENCHA_SHIPPED_FOLDER}/${package}"
        COMMAND ${CMAKE_COMMAND} -E touch "${_stamp}"
        DEPENDS sencha "${CMAKE_CURRENT_BINARY_DIR}/${_sources}.stamp" ${_needs}
        COMMENT "Packaging ${package}"
        VERBATIM)
    add_custom_target(${_target} DEPENDS "${_stamp}")
    add_dependencies(${_target} ${_sources})
    if(ARG_NEEDS)
        add_dependencies(${_target} ${_needed})
    endif()
    add_dependencies(sencha_shipped_content ${_target})
    get_filename_component(_install_folder "share/sencha/${package}" DIRECTORY)
    install(FILES "${SENCHA_SHIPPED_FOLDER}/${package}" DESTINATION "${_install_folder}")
endfunction()

sencha_ship_package("${CMAKE_SOURCE_DIR}/engine/assets" content engine.spak)
sencha_ship_package("${CMAKE_SOURCE_DIR}/editor/ui" editor/ui editor/ui.spak NEEDS engine.spak)
sencha_ship_folder("${CMAKE_SOURCE_DIR}/editor/themes" editor/themes)
sencha_ship_folder("${CMAKE_SOURCE_DIR}/editor/meshes" editor/meshes)
sencha_ship_folder("${CMAKE_SOURCE_DIR}/editor/branding" editor/branding)
