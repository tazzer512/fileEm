include("${CMAKE_SOURCE_DIR}/cmake/Minizip.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/Libarchive.cmake")

add_library(fileem_ops STATIC
    archive_formats.cpp
    archives.cpp
    durable.cpp
    file_operation.cpp
    fs_ops.cpp
    io_error.cpp
    names.cpp
    rewrite.cpp
    trash.cpp
    zip_entries.cpp)
target_include_directories(fileem_ops PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_ops PUBLIC fileem_core PRIVATE MINIZIP::minizip-ng fileem_libarchive)
if(WIN32)
    target_link_libraries(fileem_ops PRIVATE ole32 shell32 uuid)
elseif(APPLE)
    target_sources(fileem_ops PRIVATE trash_mac.mm)
    set_source_files_properties(trash_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(fileem_ops PRIVATE "-framework Foundation")
endif()
fileem_warnings(fileem_ops)
