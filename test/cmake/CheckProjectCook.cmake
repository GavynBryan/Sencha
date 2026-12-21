# --cook loads a project's game module and cooks what a running game can ask for,
# then the scene named and no other level, and finds it all up to date the second time.
# A scene that fails is named and fails the run, and the rest still cook. With nothing
# named, every scene and world cooks.
# -DBATCH=<kyusu_batch> -DMODULE=<game module> -DPROJECT=<its project> -DWORK=<scratch directory>
file(REMOVE_RECURSE "${WORK}")
file(COPY "${PROJECT}/assets" DESTINATION "${WORK}" PATTERN ".cooked" EXCLUDE)
file(WRITE "${WORK}/project.senchaproj"
    "{ \"name\": \"Cooked\", \"gameModule\": \"${MODULE}\", \"contentRoots\": [ \"assets\" ] }\n")

function(run_cook expected_result)
    execute_process(COMMAND "${BATCH}" --project "${WORK}/project.senchaproj" --cook ${ARGN}
                    OUTPUT_VARIABLE output ERROR_VARIABLE errors RESULT_VARIABLE result)
    if(NOT result EQUAL expected_result)
        message(FATAL_ERROR "--cook ${ARGN} exited ${result}, not ${expected_result}:\n${output}${errors}")
    endif()
    set(output "${output}" PARENT_SCOPE)
endfunction()

set(cooked "${WORK}/assets/.cooked")
run_cook(0 levels/room_2.sscene)
if(NOT output MATCHES "cook prefabs/bolt.sscene.*cook levels/room_2.sscene")
    message(FATAL_ERROR "the prefabs did not cook before the level:\n${output}")
endif()
foreach(scene prefabs/bolt prefabs/player_pawn levels/room_2)
    if(NOT EXISTS "${cooked}/${scene}.smap")
        message(FATAL_ERROR "${scene} was not cooked:\n${output}")
    endif()
endforeach()
if(EXISTS "${cooked}/levels/bumper.smap")
    message(FATAL_ERROR "a level nobody named was cooked:\n${output}")
endif()

file(TIMESTAMP "${cooked}/levels/room_2.smap" first "%s")
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1.1)
run_cook(0 levels/room_2.sscene)
file(TIMESTAMP "${cooked}/levels/room_2.smap" second "%s")
if(NOT first STREQUAL second)
    message(FATAL_ERROR "a scene already up to date was cooked again")
endif()

file(WRITE "${WORK}/assets/levels/broken.sscene" "{ format_version: 3, entities: [ { id: 'zz' } ] }\n")
run_cook(1 levels/broken.sscene levels/bumper.sscene)
if(NOT output MATCHES "failed levels/broken.sscene" OR NOT EXISTS "${cooked}/levels/bumper.smap")
    message(FATAL_ERROR "a failed scene was not named, or stopped the rest:\n${output}")
endif()
file(REMOVE "${WORK}/assets/levels/broken.sscene")

run_cook(0)
if(NOT EXISTS "${cooked}/worlds/traversal3.sworld.json")
    message(FATAL_ERROR "cooking everything left out the world:\n${output}")
endif()

run_cook(2 levels/nowhere.sscene)
if(NOT output MATCHES "no scene or world 'levels/nowhere.sscene'")
    message(FATAL_ERROR "a scene that is not there was not named:\n${output}")
endif()
