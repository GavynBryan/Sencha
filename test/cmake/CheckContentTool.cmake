# sencha cooks a folder and packages it, whole or by a project's groups, and says what it
# cannot do. The same content gives the same package.
# -DSENCHA=<the tool> -DWORK=<scratch directory>
file(REMOVE_RECURSE "${WORK}")
set(assets "${WORK}/assets")
file(WRITE "${assets}/materials/wall.smat" "{ \"version\": 2, \"base_color_texture\": \"asset://art/wall.svg\" }\n")
file(WRITE "${assets}/materials/floor.smat" "{ \"version\": 2 }\n")
file(WRITE "${assets}/art/wall.svg" "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"8\" height=\"8\"><rect width=\"8\" height=\"8\"/></svg>\n")
file(WRITE "${WORK}/project.senchaproj" "{ \"name\": \"Packaged\", \"gameModule\": \"\", \"contentRoots\": [ \"assets\" ] }\n")
file(WRITE "${WORK}/apart.senchaproj"
    "{ \"name\": \"Packaged\", \"gameModule\": \"\", \"contentRoots\": [ \"assets\" ], \"packageGroups\": [ { \"name\": \"materials\", \"kinds\": [ \"Material\" ] } ] }\n")

function(run_sencha expected_result expected_words)
    execute_process(COMMAND "${SENCHA}" ${ARGN}
                    OUTPUT_VARIABLE output ERROR_VARIABLE errors RESULT_VARIABLE result)
    if(NOT result EQUAL expected_result OR NOT "${output}${errors}" MATCHES "${expected_words}")
        message(FATAL_ERROR "sencha ${ARGN} exited ${result}, not ${expected_result} with '${expected_words}':\n${output}${errors}")
    endif()
endfunction()

run_sencha(2 "usage")
run_sencha(2 "usage" package "${assets}")
run_sencha(2 "usage" package "${assets}" "${WORK}/game.spak" --group shared)
run_sencha(2 "ends in .spak" package "${assets}" "${WORK}/game.pak")
run_sencha(1 "no folder" cook "${WORK}/nowhere")
run_sencha(1 "cook the project" package "${assets}" "${WORK}/game.spak")

run_sencha(0 "" cook "${assets}")
execute_process(COMMAND "${SENCHA}" cook . WORKING_DIRECTORY "${assets}" RESULT_VARIABLE result ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "sencha cook . failed: ${errors}")
endif()
run_sencha(0 ": 3 assets" package "${assets}" "${WORK}/game.spak")
file(SHA256 "${WORK}/game.spak" first)
run_sencha(0 ": 3 assets" package "${assets}" "${WORK}/a/new/folder/again.spak")
file(SHA256 "${WORK}/a/new/folder/again.spak" second)
if(NOT first STREQUAL second)
    message(FATAL_ERROR "the same content gave two packages")
endif()

run_sencha(0 ": 2 assets" package "${assets}" "${WORK}/shared.spak" --project "${WORK}/project.senchaproj" --group shared)
run_sencha(0 ": 1 assets" package "${assets}" "${WORK}/client.spak" --project "${WORK}/project.senchaproj" --group client)
run_sencha(0 ": 2 assets" package "${assets}" "${WORK}/materials.spak" --project "${WORK}/apart.senchaproj" --group materials)
run_sencha(1 "no package group 'client'" package "${assets}" "${WORK}/x.spak" --project "${WORK}/apart.senchaproj" --group client)
run_sencha(1 "not a content root" package "${WORK}" "${WORK}/x.spak" --project "${WORK}/project.senchaproj" --group shared)
if(EXISTS "${WORK}/x.spak")
    message(FATAL_ERROR "a package that was refused was written")
endif()
