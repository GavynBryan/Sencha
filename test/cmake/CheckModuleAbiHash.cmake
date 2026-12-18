# What moves the game-module ABI fingerprint and what does not.
# -DSCRIPT=<HashModuleAbi.cmake> -DWORK=<scratch directory>
set(base [=[
#pragma once
// A type.
struct Thing
{
    int Value = 0; // how many
    const char* Asset = "asset://data/thing"; int After = 1;
    /* one
       two */ int Closing = 2;
};
]=])

function(fingerprint result label definitions text)
    file(WRITE "${WORK}/Thing.h" "${text}")
    file(WRITE "${WORK}/inputs.txt" "define ${definitions}\nheader ${label} ${WORK}/Thing.h\n")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DINPUTS=${WORK}/inputs.txt" "-DOUTPUT=${WORK}/out.h" -P "${SCRIPT}"
                    RESULT_VARIABLE failed)
    file(READ "${WORK}/out.h" out)
    if(failed OR NOT out MATCHES "FINGERPRINT (0x[0-9a-f]+)ULL")
        message(FATAL_ERROR "no fingerprint was written:\n${out}")
    endif()
    set(${result} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

fingerprint(expected thing/Thing.h "A|B" "${base}")

function(check_edit moves from to)
    string(REPLACE "${from}" "${to}" text "${base}")
    if(text STREQUAL base)
        message(FATAL_ERROR "the edit '${from}' changed nothing")
    endif()
    fingerprint(actual thing/Thing.h "A|B" "${text}")
    if(moves AND actual STREQUAL expected)
        message(FATAL_ERROR "'${from}' -> '${to}' went unnoticed")
    elseif(NOT moves AND NOT actual STREQUAL expected)
        message(FATAL_ERROR "'${from}' -> '${to}' moved the fingerprint")
    endif()
endfunction()

check_edit(FALSE "// A type." "// The \"type\", see asset://x.")
check_edit(FALSE "// how many" "// count")
check_edit(FALSE "struct Thing\n{" "struct Thing   {")
check_edit(TRUE "int Value" "long Value")
check_edit(TRUE "data/thing" "data/other")
check_edit(TRUE "int After" "long After")
check_edit(TRUE "int Closing" "long Closing")

fingerprint(renamed thing/Other.h "A|B" "${base}")
fingerprint(redefined thing/Thing.h "A" "${base}")
if(renamed STREQUAL expected OR redefined STREQUAL expected)
    message(FATAL_ERROR "a renamed header or a dropped definition went unnoticed")
endif()
