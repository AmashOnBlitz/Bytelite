# RunErrorRuntimeTest.cmake
# Runs every case of the Error runtime test exe. Uncaught cases must exit 70
# with the expected stderr text; the in-process cases print PASS and exit 0.
#
# Usage:
#   cmake -DTEST_EXE=<ErrorRuntimeTest exe> -P RunErrorRuntimeTest.cmake

function(run_case index want_rc want_err)
	execute_process(
		COMMAND ${TEST_EXE} ${index}
		RESULT_VARIABLE rc
		OUTPUT_VARIABLE out
		ERROR_VARIABLE err
	)
	if(NOT rc EQUAL want_rc)
		message(FATAL_ERROR
			"case ${index}: expected rc ${want_rc}, got rc=${rc}\nstdout: ${out}\nstderr: ${err}")
	endif()
	if(NOT want_err STREQUAL "" AND NOT err MATCHES "${want_err}")
		message(FATAL_ERROR
			"case ${index}: stderr mismatch\nwant: ${want_err}\ngot: ${err}")
	endif()
	message(STATUS "PASS (case ${index}) rc=${rc}")
endfunction()

run_case(1 70 "uncaught exception: disk on fire")
run_case(2 70 "uncaught exception: auth needed")
run_case(3 70 "runtime error: division by zero \\(line 7\\)")
run_case(4 70 "uncaught exception: boom")
run_case(5 70 "uncaught exception: runtime error: boom")
run_case(6 0 "")
run_case(7 0 "")
run_case(8 70 "uncaught exception: missing file")
message(STATUS "ALL ERROR RUNTIME CASES PASSED")
