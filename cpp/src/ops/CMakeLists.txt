include("${CMAKE_SOURCE_DIR}/cmake/Minizip.cmake")

add_library(fileem_ops STATIC
    archives.cpp
    durable.cpp
    file_operation.cpp
    fs_ops.cpp
    io_error.cpp
    names.cpp
    rewrite.cpp
    trash.cpp)
target_include_directories(fileem_ops PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_ops PUBLIC fileem_core PRIVATE MINIZIP::minizip-ng)
if(WIN32)
    target_link_libraries(fileem_ops PRIVATE ole32 shell32 uuid)
endif()
fileem_warnings(fileem_ops)
