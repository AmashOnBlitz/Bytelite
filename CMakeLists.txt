cmake_minimum_required(VERSION 3.20)

# Hot Reload for MSVC
if (POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
        "$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>")
endif()

set(BYTELET_LANG_NAME "Bytevite")
set(BYTELET_FILE_EXT  ".byt")
set(BYTELET_CLI_NAME  "bytevite")

project(${BYTELET_LANG_NAME}
    VERSION 1.3.0
    LANGUAGES C CXX
)

if (NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR
        "Bytevite requires a 64-bit build "
        "(got ${CMAKE_SIZEOF_VOID_P}-byte pointers). "
        "Open an x64 developer shell, or use the x64 preset.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(BYTELET_LLVM_ROOT "" CACHE PATH "Root directory of LLVM installation (auto-detected if empty)")

function(bytelet_find_llvm)
    if (BYTELET_LLVM_ROOT AND EXISTS "${BYTELET_LLVM_ROOT}/lib/cmake/llvm/LLVMConfig.cmake")
        set(LLVM_DIR "${BYTELET_LLVM_ROOT}/lib/cmake/llvm" CACHE PATH "LLVM CMake package directory" FORCE)
        if (EXISTS "${BYTELET_LLVM_ROOT}/lib/cmake/clang/ClangConfig.cmake")
            set(Clang_DIR "${BYTELET_LLVM_ROOT}/lib/cmake/clang" CACHE PATH "Clang CMake package directory" FORCE)
        else()
            unset(Clang_DIR CACHE)
        endif()
        set(BYTELET_LLVM_ROOT "${BYTELET_LLVM_ROOT}" CACHE PATH "Root directory of LLVM installation" FORCE)
        return()
    endif()

    find_package(LLVM QUIET CONFIG)
    if (LLVM_FOUND)
        find_package(Clang QUIET CONFIG)
        if (Clang_FOUND)
            if (NOT BYTELET_LLVM_ROOT)
                get_filename_component(_llvm_root "${LLVM_DIR}" DIRECTORY)
                get_filename_component(_llvm_root "${_llvm_root}" DIRECTORY)
                get_filename_component(_llvm_root "${_llvm_root}" DIRECTORY)
                set(BYTELET_LLVM_ROOT "${_llvm_root}" CACHE PATH "Root directory of LLVM installation" FORCE)
            endif()
            return()
        endif()
    endif()

    if (WIN32)
        set(LLVM_COMMON_PATHS
            "C:/Program Files/LLVM"
            "C:/Program Files (x86)/LLVM"
            "C:/LLVM"
            "$ENV{ProgramFiles\(x86\)}/LLVM"
            "$ENV{LOCALAPPDATA}/Programs/LLVM"
        )
        foreach(path ${LLVM_COMMON_PATHS})
            if (EXISTS "${path}/lib/cmake/llvm/LLVMConfig.cmake")
                set(LLVM_DIR "${path}/lib/cmake/llvm" CACHE PATH "LLVM CMake package directory" FORCE)
                if (EXISTS "${path}/lib/cmake/clang/ClangConfig.cmake")
                    set(Clang_DIR "${path}/lib/cmake/clang" CACHE PATH "Clang CMake package directory" FORCE)
                else()
                    unset(Clang_DIR CACHE)
                endif()
                set(BYTELET_LLVM_ROOT "${path}" CACHE PATH "Root directory of LLVM installation" FORCE)
                return()
            endif()
        endforeach()
    else()
        set(LLVM_COMMON_PATHS
            "/usr/lib/llvm-17"
            "/usr/lib/llvm-18"
            "/usr/lib/llvm-19"
            "/usr/lib/llvm-20"
            "/usr/local/lib/llvm-17"
            "/usr/local/lib/llvm-18"
            "/usr/local/lib/llvm-19"
            "/usr/local/lib/llvm-20"
            "/opt/llvm"
            "/opt/homebrew/opt/llvm"
        )
        foreach(path ${LLVM_COMMON_PATHS})
            if (EXISTS "${path}/lib/cmake/llvm/LLVMConfig.cmake")
                set(LLVM_DIR "${path}/lib/cmake/llvm" CACHE PATH "LLVM CMake package directory" FORCE)
                if (EXISTS "${path}/lib/cmake/clang/ClangConfig.cmake")
                    set(Clang_DIR "${path}/lib/cmake/clang" CACHE PATH "Clang CMake package directory" FORCE)
                else()
                    unset(Clang_DIR CACHE)
                endif()
                set(BYTELET_LLVM_ROOT "${path}" CACHE PATH "Root directory of LLVM installation" FORCE)
                return()
            endif()
        endforeach()
    endif()

    message(FATAL_ERROR
        "LLVM/Clang not found.\n"
        "  Set BYTELET_LLVM_ROOT=/path/to/llvm\n"
        "  Or set CMAKE_PREFIX_PATH=/path/to/llvm/lib/cmake\n"
        "  Or install LLVM 17+ and ensure it's in your PATH\n"
        "  Windows: winget install LLVM.LLVM\n"
        "  Linux:   apt install llvm-19-dev clang-19 lld-19\n"
        "  macOS:   brew install llvm")
endfunction()

bytelet_find_llvm()

find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)

if (NOT EXISTS "${LLVM_DIR}/LLVMConfig.cmake")
    message(FATAL_ERROR
        "LLVM_DIR=${LLVM_DIR} does not contain LLVMConfig.cmake.")
endif()
if (NOT EXISTS "${Clang_DIR}/ClangConfig.cmake")
    message(WARNING "ClangConfig.cmake not found at ${Clang_DIR}. Some features may not work.")
endif()

llvm_map_components_to_libnames(
    BYTELET_LLVM_LIBS
    Core
    Support
    Passes
    Target
    native
)

# Use the shared LLVM library (libLLVM-19.so).
if (LLVM_LINK_LLVM_DYLIB)
    set(BYTELET_LLVM_LIBS "LLVM")
endif()

# Clang: prefer the single shared clang-cpp library when that target exists;
# otherwise fall back to the individual static Clang component targets.
# A static LLVM/Clang build (the common case on Windows + vcpkg x64-windows-static)
# produces no clang-cpp target, so linking "clang-cpp" makes the linker search for
# clang-cpp.lib and fail with LNK1104. The component targets are created by
# find_package(Clang) via ClangTargets.cmake and are named like the libraries
# themselves (clangBasic, clangFrontend, ...).
if (TARGET clang-cpp)
    set(BYTELET_CLANG_LIBS clang-cpp)
else()
    # High-level → low-level ordering helps static linkers that do not get full
    # transitive INTERFACE_LINK_LIBRARIES from every Clang import target.
    set(_BYTELET_CLANG_COMPONENTS
        clangInstallAPI
        clangDependencyScanning
        clangDirectoryWatcher
        clangTooling
        clangToolingRefactoring
        clangToolingInclusions
        clangToolingCore
        clangTransformer
        clangIndex
        clangCrossTU
        clangARCMigrate
        clangRewriteFrontend
        clangStaticAnalyzerFrontend
        clangStaticAnalyzerCheckers
        clangStaticAnalyzerCore
        clangCodeGen
        clangFrontend
        clangDriver
        clangSerialization
        clangParse
        clangSema
        clangAnalysis
        clangASTMatchers
        clangEdit
        clangRewrite
        clangAST
        clangLex
        clangAPINotes
        clangSupport
        clangBasic
    )
    set(BYTELET_CLANG_LIBS "")
    foreach(_comp IN LISTS _BYTELET_CLANG_COMPONENTS)
        if (TARGET ${_comp})
            list(APPEND BYTELET_CLANG_LIBS ${_comp})
        endif()
    endforeach()
    if (NOT BYTELET_CLANG_LIBS)
        message(FATAL_ERROR
            "No Clang libraries found: 'clang-cpp' is not a target and none of "
            "the individual clang component targets (clangBasic, clangFrontend, ...) "
            "were found. Verify that find_package(Clang) succeeded "
            "(Clang_DIR=\"${Clang_DIR}\", BYTELET_LLVM_ROOT=\"${BYTELET_LLVM_ROOT}\").")
    endif()
    message(STATUS "Clang libraries (static components): ${BYTELET_CLANG_LIBS}")
endif()

function(bytelet_sanitize_llvm_link_libs target)
    get_target_property(_libs ${target} INTERFACE_LINK_LIBRARIES)
    if (NOT _libs)
        return()
    endif()
    set(_new "")
    foreach(_lib IN LISTS _libs)
        if (IS_ABSOLUTE "${_lib}" AND NOT EXISTS "${_lib}")
            get_filename_component(_name "${_lib}" NAME)
            string(REGEX REPLACE "^lib" "" _name "${_name}")
            string(REGEX REPLACE "\\.(so|a|dylib)$" "" _name "${_name}")
            list(APPEND _new "-l${_name}")
        else()
            list(APPEND _new "${_lib}")
        endif()
    endforeach()
    set_target_properties(${target} PROPERTIES INTERFACE_LINK_LIBRARIES "${_new}")
endfunction()

foreach(_llvm_comp IN LISTS BYTELET_LLVM_LIBS)
    if (TARGET ${_llvm_comp})
        bytelet_sanitize_llvm_link_libs(${_llvm_comp})
    endif()
endforeach()

find_program(BYTELET_CLANG_EXECUTABLE
    NAMES clang clang.exe
    HINTS "${BYTELET_LLVM_ROOT}/bin" "${LLVM_DIR}/../../bin"
    DOC "Path to clang executable")
find_program(BYTELET_CLANGXX_EXECUTABLE
    NAMES clang++ clang++.exe
    HINTS "${BYTELET_LLVM_ROOT}/bin" "${LLVM_DIR}/../../bin"
    DOC "Path to clang++ executable")
find_program(BYTELET_LLD_EXECUTABLE
    NAMES lld lld.exe ld.lld ld.lld.exe
    HINTS "${BYTELET_LLVM_ROOT}/bin" "${LLVM_DIR}/../../bin"
    DOC "Path to lld executable")
find_program(BYTELET_LLD_LINK_EXECUTABLE
    NAMES lld-link lld-link.exe
    HINTS "${BYTELET_LLVM_ROOT}/bin" "${LLVM_DIR}/../../bin"
    DOC "Path to lld-link executable (Windows)")

if (NOT BYTELET_CLANGXX_EXECUTABLE)
    message(WARNING "clang++ not found in LLVM bin directory. Some features may not work.")
endif()

message(STATUS "LLVM version: ${LLVM_PACKAGE_VERSION}")
message(STATUS "LLVM include directory: ${LLVM_INCLUDE_DIRS}")
message(STATUS "Clang include directory: ${CLANG_INCLUDE_DIRS}")
message(STATUS "Clang executable: ${BYTELET_CLANG_EXECUTABLE}")
message(STATUS "Clang++ executable: ${BYTELET_CLANGXX_EXECUTABLE}")
message(STATUS "LLD executable: ${BYTELET_LLD_EXECUTABLE}")
message(STATUS "LLD linker: ${BYTELET_LLD_LINK_EXECUTABLE}")

# LLD as static component libraries
if (NOT LLD_DIR AND EXISTS "${LLVM_DIR}/../lld/LLDConfig.cmake")
    get_filename_component(_bytelet_lld_dir "${LLVM_DIR}/../lld" ABSOLUTE)
    set(LLD_DIR "${_bytelet_lld_dir}" CACHE PATH "LLD CMake package directory" FORCE)
endif()
find_package(LLD REQUIRED CONFIG)
message(STATUS "LLD package: ${LLD_PACKAGE_VERSION} (dir=${LLD_DIR})")

if (NOT TARGET ZLIB::ZLIB)
    find_package(ZLIB QUIET CONFIG)
endif()
if (NOT TARGET ZLIB::ZLIB AND NOT ZLIB_FOUND)
    find_package(PkgConfig QUIET)
    if (PKG_CONFIG_FOUND)
        pkg_check_modules(ZLIB QUIET IMPORTED_TARGET zlib)
    endif()
endif()
if (NOT TARGET ZLIB::ZLIB AND NOT ZLIB_FOUND)
    find_library(_BYTELET_ZLIB_LIB NAMES z zlib zlibstatic)
    find_path(_BYTELET_ZLIB_INC NAMES zlib.h)
    if (_BYTELET_ZLIB_LIB AND _BYTELET_ZLIB_INC)
        add_library(ZLIB::ZLIB STATIC IMPORTED)
        set_target_properties(ZLIB::ZLIB PROPERTIES
            IMPORTED_LOCATION "${_BYTELET_ZLIB_LIB}"
            INTERFACE_INCLUDE_DIRECTORIES "${_BYTELET_ZLIB_INC}")
        set(ZLIB_FOUND TRUE)
    endif()
endif()
if (NOT ZLIB_FOUND)
    message(FATAL_ERROR
        "zlib not found.\n"
        "  Set CMAKE_PREFIX_PATH=/path/to/zlib\n"
        "  Or set VCPKG_ROOT=/path/to/vcpkg (with zlib:x64-windows-static installed)\n"
        "  Linux:   apt install zlib1g-dev / dnf install zlib-devel\n"
        "  macOS:   brew install zlib\n"
        "  Windows: vcpkg install zlib:x64-windows-static")
endif()
if (NOT TARGET ZLIB::ZLIB)
    if (TARGET ZLIB::ZLIBSTATIC)
        add_library(ZLIB::ZLIB INTERFACE IMPORTED GLOBAL)
        set_target_properties(ZLIB::ZLIB PROPERTIES
            INTERFACE_LINK_LIBRARIES ZLIB::ZLIBSTATIC)
    elseif (TARGET PkgConfig::ZLIB)
        add_library(ZLIB::ZLIB INTERFACE IMPORTED GLOBAL)
        set_target_properties(ZLIB::ZLIB PROPERTIES
            INTERFACE_LINK_LIBRARIES PkgConfig::ZLIB)
    endif()
endif()

if (NOT TARGET zstd::libzstd_static)
    find_package(zstd QUIET CONFIG)
endif()
if (NOT TARGET zstd::libzstd_static AND NOT zstd_FOUND)
    find_package(PkgConfig QUIET)
    if (PKG_CONFIG_FOUND)
        pkg_check_modules(ZSTD QUIET IMPORTED_TARGET libzstd)
    endif()
endif()
if (NOT TARGET zstd::libzstd_static AND NOT zstd_FOUND)
    find_library(_BYTELET_ZSTD_LIB NAMES zstd zstd_static)
    find_path(_BYTELET_ZSTD_INC NAMES zstd.h)
    if (_BYTELET_ZSTD_LIB AND _BYTELET_ZSTD_INC)
        add_library(zstd::libzstd_static STATIC IMPORTED)
        set_target_properties(zstd::libzstd_static PROPERTIES
            IMPORTED_LOCATION "${_BYTELET_ZSTD_LIB}"
            INTERFACE_INCLUDE_DIRECTORIES "${_BYTELET_ZSTD_INC}")
        set(zstd_FOUND TRUE)
    endif()
endif()
if (NOT zstd_FOUND)
    message(FATAL_ERROR
        "zstd not found.\n"
        "  Set CMAKE_PREFIX_PATH=/path/to/zstd\n"
        "  Or set VCPKG_ROOT=/path/to/vcpkg (with zstd:x64-windows-static installed)\n"
        "  Linux:   apt install libzstd-dev / dnf install zstd-devel\n"
        "  macOS:   brew install zstd\n"
        "  Windows: vcpkg install zstd:x64-windows-static")
endif()
if (NOT TARGET zstd::libzstd_static)
    if (TARGET zstd::libzstd_shared)
        add_library(zstd::libzstd_static INTERFACE IMPORTED GLOBAL)
        set_target_properties(zstd::libzstd_static PROPERTIES
            INTERFACE_LINK_LIBRARIES zstd::libzstd_shared)
    elseif (TARGET PkgConfig::libzstd)
        add_library(zstd::libzstd_static INTERFACE IMPORTED GLOBAL)
        set_target_properties(zstd::libzstd_static PROPERTIES
            INTERFACE_LINK_LIBRARIES PkgConfig::libzstd)
    endif()
endif()
if (NOT TARGET zstd::libzstd_shared)
    if (TARGET zstd::libzstd_static)
        add_library(zstd::libzstd_shared INTERFACE IMPORTED GLOBAL)
        set_target_properties(zstd::libzstd_shared PROPERTIES
            INTERFACE_LINK_LIBRARIES zstd::libzstd_static)
    elseif (TARGET PkgConfig::libzstd)
        add_library(zstd::libzstd_shared INTERFACE IMPORTED GLOBAL)
        set_target_properties(zstd::libzstd_shared PROPERTIES
            INTERFACE_LINK_LIBRARIES PkgConfig::libzstd)
    endif()
endif()


include(FetchContent)

FetchContent_Declare(
    toml11
    GIT_REPOSITORY https://github.com/ToruNiina/toml11.git
    GIT_TAG v4.4.0
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(toml11)


include(GNUInstallDirs)

set(BYTELET_INSTALLED_LIB_SUBDIR    "${CMAKE_INSTALL_LIBDIR}")
set(BYTELET_INSTALLED_INCLUDE_SUBDIR "share/bytevite/include")

set(BYTELET_BUILD_TREE_ROOT "${CMAKE_CURRENT_BINARY_DIR}/runtime-tree")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY  "${BYTELET_BUILD_TREE_ROOT}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY  "${BYTELET_BUILD_TREE_ROOT}/${BYTELET_INSTALLED_LIB_SUBDIR}")

set(BYTELET_RUNTIME_LIB_FILENAME
    "${CMAKE_STATIC_LIBRARY_PREFIX}bytevite_runtime${CMAKE_STATIC_LIBRARY_SUFFIX}"
    CACHE STRING "Filename of the bytevite_runtime static library" FORCE)

set(BYTELET_NATIVE_HEADERS
    src/backend/runtime/Runtime.h
    src/runtime/Value.h
    src/runtime/NativeRegistry.h
    src/runtime/NativeLibrary.h
    src/semantic/Type.h
    src/semantic/TypeTable.h
    src/stdlib/StdLib.h
    src/stdlib/prelude/PreludeLibrary.h
    src/stdlib/prelude/PreludeNative.h
    src/stdlib/maths/MathLibrary.h
    src/stdlib/maths/MathNative.h
    src/stdlib/random/RandomLibrary.h
    src/stdlib/random/RandomNative.h)

set(BYTELET_BUILD_INCLUDE_DIR "${BYTELET_BUILD_TREE_ROOT}/${BYTELET_INSTALLED_INCLUDE_SUBDIR}")
file(MAKE_DIRECTORY "${BYTELET_BUILD_INCLUDE_DIR}/backend/runtime")
file(MAKE_DIRECTORY "${BYTELET_BUILD_INCLUDE_DIR}/runtime")
file(MAKE_DIRECTORY "${BYTELET_BUILD_INCLUDE_DIR}/semantic")
file(MAKE_DIRECTORY "${BYTELET_BUILD_INCLUDE_DIR}/stdlib/prelude")
file(MAKE_DIRECTORY "${BYTELET_BUILD_INCLUDE_DIR}/stdlib/maths")
file(MAKE_DIRECTORY "${BYTELET_BUILD_INCLUDE_DIR}/stdlib/random")

set(BYTELET_HEADER_STAMPS "")
foreach(hdr ${BYTELET_NATIVE_HEADERS})
    file(RELATIVE_PATH rel "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/${hdr}")
    set(src "${CMAKE_CURRENT_SOURCE_DIR}/${hdr}")
    set(dst "${BYTELET_BUILD_INCLUDE_DIR}/${rel}")
    add_custom_command(
        OUTPUT "${dst}.stamp"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${src}" "${dst}"
        COMMAND ${CMAKE_COMMAND} -E touch "${dst}.stamp"
        DEPENDS "${src}"
        COMMENT "Copy ${rel}"
        VERBATIM)
    list(APPEND BYTELET_HEADER_STAMPS "${dst}.stamp")
endforeach()

# Build runtime as static library
add_library(bytevite_runtime STATIC
    src/backend/runtime/Runtime.cpp
 "src/stdlib/hybrid/toml/toml.h" "src/stdlib/hybrid/BVNativeTypes.h")

target_include_directories(bytevite_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backend/runtime
)

set_target_properties(bytevite_runtime PROPERTIES
    CXX_STANDARD ${CMAKE_CXX_STANDARD}
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

add_executable(bytevite_error_test
    src/tests/runtime/ErrorRuntimeTest.cpp
 "src/stdlib/hybrid/toml/toml.h" "src/stdlib/hybrid/BVNativeTypes.h")

target_link_libraries(bytevite_error_test PRIVATE bytevite_runtime)

target_include_directories(bytevite_error_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

set_target_properties(bytevite_error_test PROPERTIES
    CXX_STANDARD ${CMAKE_CXX_STANDARD}
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if (MSVC)
    target_compile_options(bytevite_runtime PRIVATE
        $<$<CONFIG:Release>:/O2>
        $<$<CONFIG:RelWithDebInfo>:/O2>
        $<$<CONFIG:Debug>:/Od>
        /W3
    )
else()
    target_compile_options(bytevite_runtime PRIVATE
        $<$<CONFIG:Release>:-O2>
        $<$<CONFIG:RelWithDebInfo>:-O2>
        $<$<CONFIG:Debug>:-O0>
        -Wall
        -Wextra
    )
endif()

set(BYTELET_GENERATED_STDLIB_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/stdlib")

configure_file(
    src/BuildInfo.h.in
    generated/BuildInfo.h
    @ONLY
)

add_executable(${BYTELET_CLI_NAME}
    src/main.cpp
    src/SelfTest.h
    src/welcome/WelcomeWindow.h
    src/frontend/Lexer.cpp
    src/frontend/Lexer.h
    src/frontend/Parser.cpp
    src/frontend/Parser.h
    src/frontend/Token.h
    src/frontend/Ast.h
    src/backend/Backend.h
    src/backend/Backend.cpp
    src/backend/BuildCache.h
    src/backend/BuildCache.cpp
    src/backend/CodeGen.h
    src/backend/CodeGen.cpp
    src/backend/Shim.h
    src/backend/Shim.cpp
    src/semantic/Type.h
    src/semantic/TypeTable.h
    src/semantic/TypeTable.cpp
    src/semantic/Scope.h
    src/semantic/Scope.cpp
    src/semantic/FunctionTable.h
    src/semantic/FunctionTable.cpp
    src/semantic/SemanticAnalyzer.h
    src/semantic/SemanticAnalyzer.cpp
    src/diagnostics/Diagnostic.h
    src/diagnostics/Profiling.h
    src/diagnostics/Diagnostic.cpp
    src/runtime/Value.h
    src/runtime/NativeRegistry.h
    src/runtime/NativeRegistry.cpp
    src/runtime/NativeLibrary.h
    src/runtime/NativeLibrary.cpp
    src/stdlib/StdLib.h
    src/stdlib/StdLib.cpp
    src/stdlib/StdLibGen.h
    src/stdlib/StdLibGen.cpp
    src/stdlib/prelude/PreludeLibrary.h
    src/stdlib/prelude/PreludeLibrary.cpp
    src/stdlib/prelude/PreludeNative.h
    src/stdlib/maths/MathLibrary.h
    src/stdlib/maths/MathLibrary.cpp
    src/stdlib/maths/MathNative.h
    src/stdlib/random/RandomLibrary.h
    src/stdlib/random/RandomLibrary.cpp
    src/stdlib/random/RandomNative.h
    src/sandbox/NT_Graphic/NTPreprocessor.h
    src/sandbox/NT_Graphic/NTGraphics.h
    src/sandbox/NT_Graphic/Common/Types/Color.h
    src/sandbox/NT_Graphic/Common/Types/Point.h
    src/sandbox/NT_Graphic/Common/Types/Size.h
    src/sandbox/NT_Graphic/Common/Types/Rect.h
    src/sandbox/NT_Graphic/Common/Types/Line.h
    src/sandbox/NT_Graphic/Common/Types/RoundedRect.h
    src/sandbox/NT_Graphic/Common/Types/Circle.h
    src/sandbox/NT_Graphic/Common/geometryAlgorithms/Algos.h
    src/stdlib/hybrid/filesystem/filesystem.h
 "src/stdlib/hybrid/toml/toml.h" "src/stdlib/hybrid/BVNativeTypes.h")

# MSVC 14.52 rejects the Clang headers as C++23: constexpr unique_ptr is instantiated
# while clang::DiagnosticConsumer is still incomplete. Only Backend.cpp includes them.
if (MSVC)
    set_source_files_properties(src/backend/Backend.cpp PROPERTIES COMPILE_OPTIONS "/std:c++20")
endif()

# ============================================================
# Windows Executable Icon
# ============================================================

if(WIN32)

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/bytevite.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/bytevite.rc"
        @ONLY
    )

    target_sources(${BYTELET_CLI_NAME} PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/bytevite.rc"
     "src/stdlib/hybrid/toml/toml.h" "src/stdlib/hybrid/BVNativeTypes.h")

    target_sources(${BYTELET_CLI_NAME} PRIVATE
        src/welcome/WelcomeWindow.cpp
     "src/stdlib/hybrid/toml/toml.h" "src/stdlib/hybrid/BVNativeTypes.h")

    target_link_libraries(${BYTELET_CLI_NAME} PRIVATE
        d2d1
        dwrite
        user32
        gdi32
        shell32
        ole32
        advapi32
    )

endif()

target_include_directories(${BYTELET_CLI_NAME} PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)


# Writes generated/stdlib/<library>.byt (native fn declarations) after every build
add_custom_command(TARGET ${BYTELET_CLI_NAME} POST_BUILD
    COMMAND ${BYTELET_CLI_NAME} --gen-stdlib "${BYTELET_GENERATED_STDLIB_DIR}"
    COMMENT "Generating stdlib .byt files"
    VERBATIM
)

target_include_directories(${BYTELET_CLI_NAME} SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
    ${LLD_INCLUDE_DIRS}
)

target_link_libraries(${BYTELET_CLI_NAME} PRIVATE
    ${BYTELET_LLVM_LIBS}
    ${BYTELET_CLANG_LIBS}
    lldCommon
    lldELF
    lldCOFF
    lldMachO
    lldMinGW
    lldWasm
    ZLIB::ZLIB
    zstd::libzstd_static
    bytevite_runtime
    toml11::toml11
)

if (MSVC)
    target_compile_options(${BYTELET_CLI_NAME} PRIVATE
        /W4
        /permissive-
        /Zc:preprocessor
    )
else()
    target_compile_options(${BYTELET_CLI_NAME} PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )
endif()

install(TARGETS ${BYTELET_CLI_NAME}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

install(TARGETS bytevite_runtime
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})

install(FILES
        src/backend/runtime/Runtime.h
    DESTINATION share/bytevite/include/backend/runtime)

install(FILES
        src/runtime/Value.h
        src/runtime/NativeRegistry.h
        src/runtime/NativeLibrary.h
    DESTINATION share/bytevite/include/runtime)

install(FILES
        src/semantic/Type.h
        src/semantic/TypeTable.h
    DESTINATION share/bytevite/include/semantic)

install(FILES
        src/stdlib/StdLib.h
    DESTINATION share/bytevite/include/stdlib)

install(FILES
        src/stdlib/prelude/PreludeLibrary.h
        src/stdlib/prelude/PreludeNative.h
    DESTINATION share/bytevite/include/stdlib/prelude)

install(FILES
        src/stdlib/maths/MathLibrary.h
        src/stdlib/maths/MathNative.h
    DESTINATION share/bytevite/include/stdlib/maths)

install(FILES
        src/stdlib/random/RandomLibrary.h
        src/stdlib/random/RandomNative.h
    DESTINATION share/bytevite/include/stdlib/random)

install(DIRECTORY src/stdlib/
    DESTINATION share/bytevite/stdlib
    FILES_MATCHING
    PATTERN "hybrid" EXCLUDE
    PATTERN "*.byt")

install(DIRECTORY src/stdlib/hybrid/
    DESTINATION share/bytevite/stdlib
    FILES_MATCHING
    PATTERN "*.byt"
    PATTERN "*.h"
    PATTERN "*.hpp"
    PATTERN "*.inl")

# stdlib/<library>.byt (native fn declarations) are generated from the NativeRegistry,
# part of the build and of the install: nothing to run by hand
install(CODE "execute_process(COMMAND \"$<TARGET_FILE:${BYTELET_CLI_NAME}>\" --gen-stdlib \"${BYTELET_GENERATED_STDLIB_DIR}\")")
install(DIRECTORY "${BYTELET_GENERATED_STDLIB_DIR}/"
    DESTINATION share/bytevite/stdlib
    FILES_MATCHING PATTERN "*.byt")

# Clang resource directory
if (BYTELET_LLVM_ROOT AND EXISTS "${BYTELET_LLVM_ROOT}/lib/clang")
    file(GLOB _CLANG_RESOURCE_VERSIONS RELATIVE "${BYTELET_LLVM_ROOT}/lib/clang"
         "${BYTELET_LLVM_ROOT}/lib/clang/*")
    list(SORT _CLANG_RESOURCE_VERSIONS COMPARE NATURAL)
    list(REVERSE _CLANG_RESOURCE_VERSIONS)
    list(POP_FRONT _CLANG_RESOURCE_VERSIONS BYTELET_CLANG_RESOURCE_VERSION)
    set(BYTELET_CLANG_RESOURCE_DIR
        "${BYTELET_LLVM_ROOT}/lib/clang/${BYTELET_CLANG_RESOURCE_VERSION}")
    install(DIRECTORY "${BYTELET_CLANG_RESOURCE_DIR}/"
        DESTINATION share/bytevite/clang-resource)
    # Mirror into build tree so tests can run without `cmake --install`.
    add_custom_target(bytevite_clang_resource ALL
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${BYTELET_CLANG_RESOURCE_DIR}"
            "${BYTELET_BUILD_TREE_ROOT}/share/bytevite/clang-resource"
        COMMENT "Stage Clang resource directory")
    add_dependencies(${BYTELET_CLI_NAME} bytevite_clang_resource)
endif()

export(TARGETS ${BYTELET_CLI_NAME} bytevite_runtime
    FILE "${CMAKE_CURRENT_BINARY_DIR}/ByteviteTargets.cmake")

add_custom_target(bytevite_native_headers ALL DEPENDS ${BYTELET_HEADER_STAMPS})
add_dependencies(${BYTELET_CLI_NAME} bytevite_native_headers)
add_dependencies(bytevite_runtime bytevite_native_headers)

set(BYTELET_HYBRID_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/stdlib/hybrid")
set(BYTELET_HYBRID_BUILD_DIR "${BYTELET_BUILD_TREE_ROOT}/share/bytevite/stdlib")

file(GLOB BYTELET_HYBRID_ENTRIES LIST_DIRECTORIES true CONFIGURE_DEPENDS
    RELATIVE "${BYTELET_HYBRID_SRC_DIR}"
    "${BYTELET_HYBRID_SRC_DIR}/*")

set(BYTELET_HYBRID_NAMES "")
set(BYTELET_HYBRID_OUTPUTS "")
foreach(hybName ${BYTELET_HYBRID_ENTRIES})
    if(NOT IS_DIRECTORY "${BYTELET_HYBRID_SRC_DIR}/${hybName}")
        continue()
    endif()
    if(NOT EXISTS "${BYTELET_HYBRID_SRC_DIR}/${hybName}/${hybName}.byt")
        message(WARNING "hybrid library '${hybName}' has no ${hybName}.byt, skipped")
        continue()
    endif()
    list(APPEND BYTELET_HYBRID_NAMES "${hybName}")

    file(GLOB_RECURSE hybFiles CONFIGURE_DEPENDS
        RELATIVE "${BYTELET_HYBRID_SRC_DIR}"
        "${BYTELET_HYBRID_SRC_DIR}/${hybName}/*")
    foreach(hybRel ${hybFiles})
        set(hybFrom "${BYTELET_HYBRID_SRC_DIR}/${hybRel}")
        set(hybTo "${BYTELET_HYBRID_BUILD_DIR}/${hybRel}")
        get_filename_component(hybToDir "${hybTo}" DIRECTORY)
        add_custom_command(
            OUTPUT "${hybTo}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${hybToDir}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${hybFrom}" "${hybTo}"
            DEPENDS "${hybFrom}"
            COMMENT "Hybrid library ${hybRel}"
            VERBATIM)
        list(APPEND BYTELET_HYBRID_OUTPUTS "${hybTo}")
    endforeach()
endforeach()

if(BYTELET_HYBRID_OUTPUTS)
    add_custom_target(bytevite_hybrid_libs ALL DEPENDS ${BYTELET_HYBRID_OUTPUTS})
    add_dependencies(${BYTELET_CLI_NAME} bytevite_hybrid_libs)
endif()
message(STATUS "Hybrid libraries: ${BYTELET_HYBRID_NAMES}")

enable_testing()

set(BYTELET_TEST_PATH "" CACHE STRING "PATH prepended for ctest invocations")
set(BYTELET_TEST_LD_LIBRARY_PATH "" CACHE STRING "LD_LIBRARY_PATH prepended for ctest invocations")

if (BYTELET_TEST_PATH STREQUAL "" AND BYTELET_LLVM_ROOT)
    set(BYTELET_TEST_PATH "${BYTELET_LLVM_ROOT}/bin")
endif()
if (BYTELET_TEST_LD_LIBRARY_PATH STREQUAL "" AND BYTELET_LLVM_ROOT)
    set(BYTELET_TEST_LD_LIBRARY_PATH "${BYTELET_LLVM_ROOT}/lib")
endif()

if (WIN32)
    set(_BYTELET_PATH_SEP ";")
else()
    set(_BYTELET_PATH_SEP ":")
endif()
set(BYTELET_TEST_ENV
    "PATH=${BYTELET_TEST_PATH}${_BYTELET_PATH_SEP}$ENV{PATH};LD_LIBRARY_PATH=${BYTELET_TEST_LD_LIBRARY_PATH}${_BYTELET_PATH_SEP}$ENV{LD_LIBRARY_PATH}")
if (WIN32)
    set(BYTELET_TEST_ENV "PATH=${BYTELET_TEST_PATH}${_BYTELET_PATH_SEP}$ENV{PATH}")
endif()

add_test(NAME version_flag COMMAND ${BYTELET_CLI_NAME} --version)
set_tests_properties(version_flag PROPERTIES
    PASS_REGULAR_EXPRESSION "${BYTELET_CLI_NAME} ${PROJECT_VERSION}"
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME help_flag COMMAND ${BYTELET_CLI_NAME} --help)
set_tests_properties(help_flag PROPERTIES
    PASS_REGULAR_EXPRESSION "USAGE"
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME unknown_option_fails COMMAND ${BYTELET_CLI_NAME} --bogus)
set_tests_properties(unknown_option_fails PROPERTIES
    WILL_FAIL TRUE
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME no_args_fails COMMAND ${BYTELET_CLI_NAME})
set_tests_properties(no_args_fails PROPERTIES
    WILL_FAIL TRUE
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME selftest COMMAND ${BYTELET_CLI_NAME} --selftest)
set_tests_properties(selftest PROPERTIES
    PASS_REGULAR_EXPRESSION "ALL PASSED"
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME shadow_math_warns
    COMMAND ${BYTELET_CLI_NAME} build ${CMAKE_CURRENT_SOURCE_DIR}/src/tests/shadow/shadow_math.byt --emit-ir
)
set_tests_properties(shadow_math_warns PROPERTIES
    PASS_REGULAR_EXPRESSION "User-defined function sin\\(Float\\) shadows a native function from math"
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME shadow_prelude_warns
    COMMAND ${BYTELET_CLI_NAME} build ${CMAKE_CURRENT_SOURCE_DIR}/src/tests/shadow/shadow_prelude.byt --emit-ir
)
set_tests_properties(shadow_prelude_warns PROPERTIES
    PASS_REGULAR_EXPRESSION "User-defined function print\\(Int\\) shadows a native function from prelude"
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME shadow_overload_silent
    COMMAND ${BYTELET_CLI_NAME} build ${CMAKE_CURRENT_SOURCE_DIR}/src/tests/shadow/shadow_overload.byt --emit-ir
)
set_tests_properties(shadow_overload_silent PROPERTIES
    FAIL_REGULAR_EXPRESSION "shadows"
    ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME shadow_no_import_silent
    COMMAND ${BYTELET_CLI_NAME} build ${CMAKE_CURRENT_SOURCE_DIR}/src/tests/shadow/shadow_no_import.byt --emit-ir
)
set_tests_properties(shadow_no_import_silent PROPERTIES
    FAIL_REGULAR_EXPRESSION "shadows"
    ENVIRONMENT "${BYTELET_TEST_ENV}")

function(bytevite_build_run_test name source expected_exit expected_output)
    set(test_obj_dir "${CMAKE_CURRENT_BINARY_DIR}/br_${name}")
    add_test(NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DCLI=$<TARGET_FILE:${BYTELET_CLI_NAME}>
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/${source}
            -DEXPECTED_EXIT=${expected_exit}
            -DEXPECTED_OUTPUT=${expected_output}
            -DOBJECT_DIR=${test_obj_dir}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunByteviteTest.cmake
    )
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${BYTELET_TEST_ENV}")
endfunction()

bytevite_build_run_test(br_arrays_dynamic
    "src/tests/build_run/arrays_dynamic.byt" 0
    "3\n4\n40\n5\n5\n20\n4\n40\n3\n2\n4\n4\n0\n99\n"
)

bytevite_build_run_test(br_classes_basic
    "src/tests/build_run/classes_basic.byt" 0
    "Amash\n100\n105\n108\n118\n118\n18\n3\n"
)

bytevite_build_run_test(br_structs_basic
    "src/tests/build_run/structs_basic.byt" 0
    "(1, 2)\n(4, 6)\n99\n"
)

bytevite_build_run_test(br_strings_basic
    "src/tests/build_run/strings_basic.byt" 0
    "hello world\nn = 42\npi = 3.14\nflag = true\n"
)

bytevite_build_run_test(br_multi_file
    "src/tests/build_run/multi_file_main.byt" 0
    "10\n15\n30\n"
)

bytevite_build_run_test(br_native_stdlib
    "src/tests/build_run/native_stdlib.byt" 0
    "3.0\n2.0\n1.0\n42\ntrue\n7\n"
)

bytevite_build_run_test(br_native_user
    "src/tests/build_run/native_user.byt" 0
    "42\n2.5\ntrue\nhey!\n"
)

bytevite_build_run_test(br_native_enum
    "src/tests/build_run/native_enum.byt" 0
    "true\ntrue\n2\n3\n13.5\n3\n4.5\n5\n4.5\n25.0\n18.0\n10\n17.5\n"
)

bytevite_build_run_test(br_enums
    "src/tests/build_run/enums.byt" 0
    "true\ntrue\nfalse\ntrue\nfalse\n1\n1\n2\n11\n1\n10\nwarm\ncool\ntrue\n2\n2\n11\n1\ntrue\ntrue\n"
)

bytevite_build_run_test(br_native_user_throw
    "src/tests/build_run/native_user_throw.byt" 70
    ""
)

bytevite_build_run_test(br_runtime_error
    "src/tests/build_run/runtime_error.byt" 70
    ""
)

bytevite_build_run_test(br_strings_methods
    "src/tests/build_run/strings_methods.byt" 0
    "foobar\ntrue\nfalse\nhello world\n"
)

bytevite_build_run_test(br_arrays_of_structs
    "src/tests/build_run/arrays_of_structs.byt" 0
    "1\n3\n5\n10\n32\n"
)

bytevite_build_run_test(br_null_basic
    "src/tests/build_run/null_basic.byt" 0
    "NULL BASIC TESTS PASSED\n"
)

bytevite_build_run_test(br_nullable_basic
    "src/tests/build_run/nullable_basic.byt" 0
    "ALL TESTS PASSED\n"
)

bytevite_build_run_test(br_named_struct_init
    "src/tests/build_run/named_struct_init.byt" 0
    "NAMED STRUCT INIT TESTS PASSED\n"
)

bytevite_build_run_test(br_generics_functions
    "src/tests/build_run/generics_functions.byt" 0
    "5\nhello\n9\n2\n4\n3\n2\n1:x\ny:2\nint\ngeneric\ngeneric\n27\n6\n5\n7\n4\n(1, 2)\nGENERIC FUNCTION TESTS PASSED\n"
)

bytevite_build_run_test(br_strings_full
    "src/tests/build_run/strings_full.byt" 0
    "STRING TESTS PASSED\n"
)

bytevite_build_run_test(br_arrays_full
    "src/tests/build_run/arrays_full.byt" 0
    "[1, 2, 3]\n[x, y]\n[]\nARRAY TESTS PASSED\n"
)

bytevite_build_run_test(br_escapes
    "src/tests/build_run/escapes.byt" 0
    "ESCAPE TESTS PASSED\n"
)

bytevite_build_run_test(br_slice_error
    "src/tests/build_run/slice_error.byt" 70
    ""
)

bytevite_build_run_test(br_string_index_error
    "src/tests/build_run/string_index_error.byt" 70
    ""
)

function(bytevite_error_test name source expected)
    add_test(NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DCLI=$<TARGET_FILE:${BYTELET_CLI_NAME}>
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/${source}
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/${expected}
            -DNAMED=${ARGN}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunByteviteErrorTest.cmake
    )
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${BYTELET_TEST_ENV}")
endfunction()

bytevite_error_test(err_strings_arrays
    "src/tests/errors/strings_arrays.byt"
    "src/tests/errors/strings_arrays.expected")

bytevite_error_test(err_native_errors
    "src/tests/errors/native_errors.byt"
    "src/tests/errors/native_errors.expected")

bytevite_error_test(err_enums_errors
    "src/tests/errors/enums_errors.byt"
    "src/tests/errors/enums_errors.expected")

bytevite_error_test(err_generics_errors
    "src/tests/errors/generics_errors.byt"
    "src/tests/errors/generics_errors.expected")

bytevite_error_test(err_native_no_import
    "src/tests/errors/native_no_import.byt"
    "src/tests/errors/native_no_import.expected")

bytevite_error_test(err_native_parse
    "src/tests/errors/native_parse.byt"
    "src/tests/errors/native_parse.expected")

bytevite_error_test(err_let_arrays
    "src/tests/errors/let_arrays.byt"
    "src/tests/errors/let_arrays.expected")

bytevite_error_test(err_module_semantic
    "src/tests/errors/module_semantic.byt"
    "src/tests/errors/module_semantic.expected"
    "module_semantic_lib.byt")

bytevite_build_run_test(br_let_arrays
    "src/tests/build_run/let_arrays.byt" 0
    "2\n3\n1\ntrue\n"
)

bytevite_build_run_test(br_ref_params
    "src/tests/build_run/ref_params.byt" 0
    "6\n2\n1\n105\n5\n90\n80\n9\n9\n42\ntrue\nfalse\n7\n8\n8\nz\nz\nfalse\n"
)

bytevite_build_run_test(br_ref_point
    "src/tests/build_run/ref_point.byt" 0
    "1 10\n3 10\ntrue\nfalse\ntrue\ntrue\nfalse\ntrue\ntrue\ntrue\nfalse\n[1, 2, 30]\ntrue\n20\n7\n33\n101\n7\n1 22\ntrue\ntrue\nfalse\nfalse\ntrue\n8 2\n1 true\ntrue\ntrue\n-1\ntrue\n"
)
bytevite_build_run_test(br_ref_isref
    "src/tests/build_run/ref_isref.byt" 0
    "true\nfalse\n50\n51\n7\n99\ntrue\ntrue\nfalse\n5\n5\n40\n20\nfalse\ntrue\n1\n"
)

bytevite_build_run_test(br_ref_cpp
    "src/tests/build_run/ref_cpp.byt" 0
    "6\n16\n160\n16\n16\nhey!\nhey!\n[hey!]\n6\n3\n4\n12\n"
)

bytevite_build_run_test(br_function_params
    "src/tests/build_run/function_params.byt" 0
    "42\n15\n30\n12\n14\nhey!\n60\n16\n6\n0\n"
)

include(cmake/HybridTests.cmake OPTIONAL)

# the stdlib .byt files come with the build, no separate step
add_test(NAME stdlib_files_generated
    COMMAND ${CMAKE_COMMAND}
        -DFILE=${BYTELET_GENERATED_STDLIB_DIR}/prelude.byt
        "-DMUST_CONTAIN=native fn print.a: Int. -> Void"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckFileContains.cmake
)

add_test(NAME installed_compiler_runs
    COMMAND ${CMAKE_COMMAND}
        -DINSTALLED_CLI=$<TARGET_FILE:${BYTELET_CLI_NAME}>
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/src/tests/build_run/strings_basic.byt
        -DOBJECT_DIR=${CMAKE_CURRENT_BINARY_DIR}/installed_run
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunInstalledByteviteTest.cmake
)
set_tests_properties(installed_compiler_runs PROPERTIES
    PASS_REGULAR_EXPRESSION "INSTALLED_PASS"
    ENVIRONMENT "${BYTELET_TEST_ENV}")
	bytevite_build_run_test(br_try_catch_full
    "src/tests/build_run/try_catch_full.byt" 0
    "== 1: a thrown string becomes an Error ==
caught: plain string
== 2: print and interpolation take the message ==
plain string
plain string
== 3: catch (e: String) fetches the message ==
text: plain string
== 4: a typed catch keeps the fields ==
missing file at /x
== 5: catch (e: String) fetches a custom message ==
missing file
== 6: a class exception ==
auth 401: auth needed
== 7: the catch-all reads the custom message ==
all: missing file
== 8: first match wins ==
string clause
== 9: a runtime error becomes an Error ==
panic: runtime error: division by zero
== 10: a runtime error through catch (e: String) ==
panic: runtime error: index out of range
== 11: catch (e: Error) matches strings and panics ==
error: plain string
error: runtime error: division by zero
== 12: catch (e: Error) skips a custom error ==
got: missing file
== 13: no clause matches, the outer try gets it ==
outer: /x
== 14: propagation through fn ==
propagated: plain string
== 15: return from try runs finally ==
finally-on-return
r=42
== 16: break and continue unwind frames ==
h=24
ALL 16 DONE
"
)

bytevite_build_run_test(br_try_catch_deep
    "src/tests/build_run/try_catch_deep.byt" 0
    "runtime error: division by zero
runtime error: index out of range
text
hits=3
DEEP TRY TESTS PASSED
"
)

bytevite_build_run_test(br_error_messages
    "src/tests/build_run/error_messages.byt" 0
    "disk on fire
disk on fire
direct: disk on fire
string: disk on fire
disk on fire
missing file
missing file
at /x: missing file
caught auth needed
runtime error: division by zero
ERROR MESSAGE TESTS PASSED
"
)

bytevite_build_run_test(br_uncaught_error
    "src/tests/build_run/uncaught_error.byt" 70
    "before
"
)

bytevite_error_test(err_try_catch_errors
    "src/tests/errors/try_catch_errors.byt"
    "src/tests/errors/try_catch_errors.expected")

bytevite_error_test(err_try_catch_parse
    "src/tests/errors/try_catch_parse.byt"
    "src/tests/errors/try_catch_parse.expected")

bytevite_error_test(err_throw_errors
    "src/tests/errors/throw_errors.byt"
    "src/tests/errors/throw_errors.expected")

bytevite_error_test(err_ref_point_errors
    "src/tests/errors/ref_point_errors.byt"
    "src/tests/errors/ref_point_errors.expected")

bytevite_error_test(err_ref_errors
    "src/tests/errors/ref_errors.byt"
    "src/tests/errors/ref_errors.expected")

bytevite_error_test(err_function_errors
    "src/tests/errors/function_errors.byt"
    "src/tests/errors/function_errors.expected")

add_test(NAME error_runtime_cases
    COMMAND ${CMAKE_COMMAND}
        -DTEST_EXE=$<TARGET_FILE:bytevite_error_test>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunErrorRuntimeTest.cmake
)
set_tests_properties(error_runtime_cases PROPERTIES ENVIRONMENT "${BYTELET_TEST_ENV}")

add_test(NAME native_narrow_warns
    COMMAND ${BYTELET_CLI_NAME} build ${CMAKE_CURRENT_SOURCE_DIR}/src/tests/narrow/native_narrow.byt --emit-ir
)
set_tests_properties(native_narrow_warns PROPERTIES
    PASS_REGULAR_EXPRESSION "native fn 'twiceNarrow': the C\\+\\+ header uses 'int'"
    FAIL_REGULAR_EXPRESSION "error"
    ENVIRONMENT "${BYTELET_TEST_ENV}")
