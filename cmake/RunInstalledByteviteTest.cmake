# RunInstalledByteviteTest.cmake
# Usage:
#   cmake -DINSTALLED_CLI=<bytevite exe> -DSOURCE=<.byt file>
#         -DOBJECT_DIR=<tmp dir> -P RunInstalledByteviteTest.cmake

file(MAKE_DIRECTORY ${OBJECT_DIR})

execute_process(
    COMMAND ${INSTALLED_CLI} build ${SOURCE} -o ${OBJECT_DIR}/test_exe
    WORKING_DIRECTORY ${OBJECT_DIR}
    RESULT_VARIABLE build_rc
    OUTPUT_VARIABLE build_out
    ERROR_VARIABLE build_err
)
if(NOT build_rc EQUAL 0)
    message(FATAL_ERROR
        "installed-compiler build failed rc=${build_rc}\n"
        "stdout: ${build_out}\nstderr: ${build_err}")
endif()

execute_process(
    COMMAND ${OBJECT_DIR}/test_exe
    WORKING_DIRECTORY ${OBJECT_DIR}
    RESULT_VARIABLE run_rc
    OUTPUT_VARIABLE run_out
    ERROR_VARIABLE run_err
)
if(NOT run_rc EQUAL 0)
    message(FATAL_ERROR
        "installed-compiler run failed rc=${run_rc}\n"
        "stdout: ${run_out}\nstderr: ${run_err}")
endif()

message(STATUS "INSTALLED_PASS: ${SOURCE}\n${run_out}")
