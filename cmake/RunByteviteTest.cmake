# RunByteviteTest.cmake
# Usage:
#   cmake -DCLI=<bytevite exe> -DSOURCE=<.byt file> -DEXPECTED_EXIT=<code>
#         -DEXPECTED_OUTPUT=<string> -DOBJECT_DIR=<tmp dir> -P RunByteviteTest.cmake

file(MAKE_DIRECTORY ${OBJECT_DIR})

execute_process(
    COMMAND ${CLI} build ${SOURCE} -o ${OBJECT_DIR}/test_exe
    RESULT_VARIABLE build_rc
    OUTPUT_VARIABLE build_out
    ERROR_VARIABLE build_err
)
if(NOT build_rc EQUAL 0)
    message(FATAL_ERROR
        "build failed (${SOURCE}) rc=${build_rc}\nstdout: ${build_out}\nstderr: ${build_err}")
endif()

execute_process(
    COMMAND ${OBJECT_DIR}/test_exe
    RESULT_VARIABLE run_rc
    OUTPUT_VARIABLE run_out
    ERROR_VARIABLE run_err
)
if(NOT DEFINED EXPECTED_EXIT)
    set(EXPECTED_EXIT 0)
endif()
if(NOT run_rc EQUAL EXPECTED_EXIT)
    message(FATAL_ERROR
        "run failed (${SOURCE}) rc=${run_rc} expected ${EXPECTED_EXIT}\nstdout: ${run_out}\nstderr: ${run_err}")
endif()
if(DEFINED EXPECTED_OUTPUT)
    if(NOT run_out STREQUAL EXPECTED_OUTPUT)
        message(FATAL_ERROR
            "output mismatch (${SOURCE}):\n--- got ---\n${run_out}\n--- want ---\n${EXPECTED_OUTPUT}\n")
    endif()
endif()
message(STATUS "PASS ${SOURCE}")
