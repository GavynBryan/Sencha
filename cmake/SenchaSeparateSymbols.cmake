# sencha_separate_symbols(<target>)
#
# With SENCHA_SEPARATE_SYMBOLS on, builds the target with debug information and keeps it in a
# file of its own beside the binary: <binary>.debug, or the .pdb of a Microsoft build.
# sencha_install_symbols(<target> <component>) installs that file where a game's component goes, and
# sencha_symbols_file(<variable> <target>) is its path.
# docs/building.md, "Symbols of a shipping build".
include_guard(GLOBAL)

option(SENCHA_SEPARATE_SYMBOLS
    "Keep debug information in a file beside each binary that ships, which then carries none. ON in the shipping preset."
    OFF)

function(sencha_separate_symbols target)
    if(NOT SENCHA_SEPARATE_SYMBOLS)
        return()
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /Z7)
        # /DEBUG turns these two off unless they are asked for.
        target_link_options(${target} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
        return()
    endif()
    if(NOT CMAKE_OBJCOPY OR NOT CMAKE_STRIP)
        message(FATAL_ERROR "SENCHA_SEPARATE_SYMBOLS needs objcopy and strip, and CMake found no such tools")
    endif()
    target_compile_options(${target} PRIVATE -g)
    if(NOT WIN32)
        target_link_options(${target} PRIVATE -Wl,--build-id=sha1)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} --only-keep-debug "$<TARGET_FILE:${target}>" "$<TARGET_FILE:${target}>.debug"
        COMMAND ${CMAKE_STRIP} --strip-unneeded "$<TARGET_FILE:${target}>"
        COMMAND ${CMAKE_OBJCOPY} "--add-gnu-debuglink=$<TARGET_FILE:${target}>.debug" "$<TARGET_FILE:${target}>"
        COMMENT "Separating the symbols of ${target}"
        VERBATIM)
endfunction()

function(sencha_symbols_file out target)
    if(MSVC)
        set(${out} "$<TARGET_PDB_FILE:${target}>" PARENT_SCOPE)
    else()
        set(${out} "$<TARGET_FILE:${target}>.debug" PARENT_SCOPE)
    endif()
endfunction()

function(sencha_install_symbols target component)
    if(NOT SENCHA_SEPARATE_SYMBOLS)
        return()
    endif()
    sencha_symbols_file(_symbols ${target})
    install(FILES "${_symbols}" DESTINATION . COMPONENT ${component} EXCLUDE_FROM_ALL)
endfunction()
