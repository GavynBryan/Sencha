# --check-rehearsals passes a rehearsal that goes as it was kept, and names one that no longer does.
# -DBATCH=<kyusu_batch> -DWORK=<scratch directory>
file(REMOVE_RECURSE "${WORK}")
file(WRITE "${WORK}/work.senchaproj" "{ \"name\": \"Work\", \"gameModule\": \"\", \"contentRoots\": [\"assets\"] }\n")
file(WRITE "${WORK}/assets/graphs/wait.sdata" [=[
{ "type": "logic.graph", "version": 1, "data": { "states": [
  { "key": "waiting", "steps": [{ "key": "begin", "on_enter": true, "next": "pause" },
                                { "key": "pause", "wait": 0.5, "next": "leave" },
                                { "key": "leave", "go_to": "done" }] },
  { "key": "done" } ] } }
]=])

function(run_batch expected_result)
    execute_process(COMMAND "${BATCH}" --project "${WORK}/work.senchaproj" --check-rehearsals
                    OUTPUT_VARIABLE output ERROR_VARIABLE errors RESULT_VARIABLE result)
    if(NOT result EQUAL expected_result)
        message(FATAL_ERROR "kyusu_batch exited ${result}, not ${expected_result}:\n${output}${errors}")
    endif()
    set(output "${output}" PARENT_SCOPE)
endfunction()

run_batch(0)
if(NOT output MATCHES "0 checked, 0 failed")
    message(FATAL_ERROR "a project that keeps none has nothing to fail:\n${output}")
endif()

# Nothing is expected of it, so what the graph does first is what it is told apart by.
file(WRITE "${WORK}/.rehearsals/waits.rehearsal"
     "{ \"type\": \"logic.rehearsal\", \"version\": 1, \"graph\": \"asset://graphs/wait.sdata\", \"end\": 60, \"acts\": [], \"expects\": [] }\n")
run_batch(1)
if(NOT output MATCHES "failed waits: .*nothing more was expected" OR NOT output MATCHES "1 checked, 1 failed")
    message(FATAL_ERROR "what the graph did was not told:\n${output}")
endif()
