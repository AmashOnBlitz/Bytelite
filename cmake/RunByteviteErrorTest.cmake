# RunByteviteErrorTest.cmake
# Compiles a .byt file that must FAIL and compares the errors with <name>.expected.
# Usage:
#   cmake -DCLI=<bytevite exe> -DSOURCE=<.byt file> -DEXPECTED=<.expected file> -P RunByteviteErrorTest.cmake
#
# .expected has one line per error:  <line>:<column> <message>
# Warnings and the source/caret lines are ignored, so file paths never matter.

execute_process(
    COMMAND ${CLI} build ${SOURCE} --emit-ir
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
)
if(NOT rc EQUAL 65)
    message(FATAL_ERROR
        "expected compile errors (exit 65) for ${SOURCE}, got rc=${rc}\nstdout: ${out}\nstderr: ${err}")
endif()

# Messages hold ';' and '[ ]', which CMake would read as list syntax, so hide them first
function(protect text out)
    string(REPLACE "\r\n" "\n" t "${${text}}")
    string(REPLACE ";" "<SEMI>" t "${t}")
    string(REPLACE "[" "<LB>" t "${t}")
    string(REPLACE "]" "<RB>" t "${t}")
    set(${out} "${t}" PARENT_SCOPE)
endfunction()

protect(err err_safe)
string(REGEX MATCHALL ":[0-9]+:[0-9]+: error <LB>[a-z]+<RB>: [^\n]*" matches "${err_safe}")

set(got "")
foreach(entry IN LISTS matches)
    if(entry MATCHES "^:([0-9]+):([0-9]+): error <LB>[a-z]+<RB>: (.*)$")
        string(APPEND got "${CMAKE_MATCH_1}:${CMAKE_MATCH_2} ${CMAKE_MATCH_3}\n")
    endif()
endforeach()

file(READ ${EXPECTED} want_raw)
protect(want_raw want)

if(NOT got STREQUAL want)
    message(FATAL_ERROR
        "error output mismatch (${SOURCE}):\n--- got ---\n${got}--- want ---\n${want}")
endif()
if(NAMED)
    string(FIND "${err}" "${NAMED}:" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "errors should name ${NAMED}\nstderr: ${err}")
    endif()
endif()
message(STATUS "PASS (errors as expected) ${SOURCE}")
