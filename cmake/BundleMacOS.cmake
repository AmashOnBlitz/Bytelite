
if(NOT DEFINED STAGE_DIR)
    message(FATAL_ERROR "STAGE_DIR is required")
endif()

include(BundleUtilities)

set(EXECUTABLE "${STAGE_DIR}/bin/bytelite")
set(LIBRARY_DIR "${STAGE_DIR}/lib")

file(MAKE_DIRECTORY "${LIBRARY_DIR}")

fixup_bundle(
    "${EXECUTABLE}"
    "${LIBRARY_DIR}"
    "/opt/homebrew/opt/llvm/lib;/opt/homebrew/opt/lld/lib"
)
