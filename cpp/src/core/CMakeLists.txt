string(TIMESTAMP FILEEM_BUILD_DATE "%Y-%m-%d" UTC)
configure_file(version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/fileem/version.h" @ONLY)

add_library(fileem_core STATIC
    app_info.cpp
    eta.cpp
    file_entry.cpp
    file_types.cpp
    formats.cpp
    fs_util.cpp
    listing.cpp
    natural_order.cpp
    os.cpp
    progress_line.cpp
    text.cpp)
target_include_directories(fileem_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/generated")
if(WIN32)
    target_link_libraries(fileem_core PRIVATE advapi32)
endif()
fileem_warnings(fileem_core)
