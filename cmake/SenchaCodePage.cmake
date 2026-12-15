# sencha_utf8_code_page(<executable>)
#
# Makes Windows hand the program its narrow strings as UTF-8.
# docs/building.md, "Text on Windows".
include_guard(GLOBAL)

if(WIN32 AND NOT MSVC)
    enable_language(RC)
endif()

function(sencha_utf8_code_page target)
    set(_manifest "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/utf8.manifest")
    if(MSVC)
        target_sources(${target} PRIVATE "${_manifest}")
    elseif(WIN32)
        # 1 and 24 are the resource numbers Windows reads a program's manifest from.
        set(_resource "${CMAKE_CURRENT_BINARY_DIR}/${target}-utf8.rc")
        file(CONFIGURE OUTPUT "${_resource}" CONTENT "1 24 \"${_manifest}\"\n")
        target_sources(${target} PRIVATE "${_resource}")
    endif()
endfunction()
