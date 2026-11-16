string(TIMESTAMP FILEEM_BUILD_DATE "%Y-%m-%d" UTC)
configure_file(version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/fileem/version.h" @ONLY)

add_library(fileem_core STATIC app_info.cpp)
target_include_directories(fileem_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/generated")
fileem_warnings(fileem_core)
