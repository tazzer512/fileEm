add_library(fileem_ops STATIC ops_module.cpp)
target_include_directories(fileem_ops PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_ops PUBLIC fileem_core)
fileem_warnings(fileem_ops)
