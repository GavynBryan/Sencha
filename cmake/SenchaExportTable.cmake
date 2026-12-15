# sencha_export_functions(<shared library> [<object library>...])
#
# Gives an MSVC shared library an export table holding the functions its own
# objects, and those of the object libraries named, define exactly once.
# docs/building.md, "The engine's exports on MSVC".
function(sencha_export_functions target)
    if(NOT MSVC)
        return()
    endif()

    set(_objects "$<TARGET_OBJECTS:${target}>")
    foreach(_library IN LISTS ARGN)
        list(APPEND _objects "$<TARGET_OBJECTS:${_library}>")
    endforeach()

    set(_stem "${CMAKE_CURRENT_BINARY_DIR}/${target}-exports-$<CONFIG>")
    file(GENERATE OUTPUT "${_stem}.objects" CONTENT "$<JOIN:${_objects},\n>\n")

    add_custom_command(TARGET ${target} PRE_LINK
        COMMAND sencha-export-table "${_stem}.objects" "${_stem}.def"
        COMMENT "Writing the export table of ${target}"
        VERBATIM)
    add_dependencies(${target} sencha-export-table)
    set_property(TARGET ${target} APPEND PROPERTY
        LINK_DEPENDS "$<TARGET_FILE:sencha-export-table>")
    target_link_options(${target} PRIVATE "/DEF:${_stem}.def")
endfunction()
