add_test(NAME hybrid_files_staged
    COMMAND ${CMAKE_COMMAND}
        -DFILE=${BYTELET_BUILD_TREE_ROOT}/share/bytevite/stdlib/filesystem/filesystem.byt
        "-DMUST_CONTAIN=native fn fileExists"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckFileContains.cmake
)

add_test(NAME hybrid_header_staged
    COMMAND ${CMAKE_COMMAND}
        -DFILE=${BYTELET_BUILD_TREE_ROOT}/share/bytevite/stdlib/filesystem/filesystem.h
        "-DMUST_CONTAIN=inline bool fileExists"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckFileContains.cmake
)

bytevite_build_run_test(br_hybrid_filesystem
    "src/tests/build_run/hybrid_filesystem.byt" 0
    "false\ntrue\nfalse\nhello\nhello world\n11\ntrue\nhello world\nnone\ntrue\ntrue\nfalse\n"
)

bytevite_error_test(err_main_in_import
    "src/tests/errors/main_in_import.byt"
    "src/tests/errors/main_in_import.expected")

bytevite_error_test(err_main_in_import_native
    "src/tests/errors/main_in_import_native.byt"
    "src/tests/errors/main_in_import_native.expected")
