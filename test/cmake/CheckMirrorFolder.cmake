# A mirrored folder has the listed files and no other, and keeps what was cooked from them
# until one is gone.
# -DSCRIPT=<MirrorFolder.cmake> -DWORK=<scratch directory>
cmake_minimum_required(VERSION 3.21)
file(REMOVE_RECURSE "${WORK}")
file(WRITE "${WORK}/source/ui/a page.rml" "page")
file(WRITE "${WORK}/source/wall.smat" "wall")

function(mirror)
    list(JOIN ARGN "\n" lines)
    file(WRITE "${WORK}/files" "${lines}\n")
    execute_process(COMMAND ${CMAKE_COMMAND} "-DSOURCE=${WORK}/source" "-DDESTINATION=${WORK}/copy"
                            "-DFILES=${WORK}/files" -P "${SCRIPT}"
                    ERROR_VARIABLE errors RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "the mirror failed: ${errors}")
    endif()
endfunction()

function(expect_copy)
    file(GLOB_RECURSE held RELATIVE "${WORK}/copy" "${WORK}/copy/*" "${WORK}/copy/.*")
    list(SORT held)
    if(NOT held STREQUAL "${ARGN}")
        message(FATAL_ERROR "the copy holds '${held}', not '${ARGN}'")
    endif()
endfunction()

mirror("ui/a page.rml" "wall.smat")
file(WRITE "${WORK}/copy/.cooked/wall" "cooked")
mirror("ui/a page.rml" "wall.smat")
expect_copy(".cooked/wall" "ui/a page.rml" "wall.smat")
mirror("wall.smat")
expect_copy("wall.smat")
