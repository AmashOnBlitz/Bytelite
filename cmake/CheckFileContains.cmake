# CheckFileContains.cmake  -DFILE=<path> -DMUST_CONTAIN=<regex> -P CheckFileContains.cmake
if(NOT EXISTS ${FILE})
    message(FATAL_ERROR "missing file: ${FILE}")
endif()
file(READ ${FILE} text)
if(NOT text MATCHES "${MUST_CONTAIN}")
    message(FATAL_ERROR "${FILE} does not contain: ${MUST_CONTAIN}")
endif()
message(STATUS "PASS ${FILE}")
