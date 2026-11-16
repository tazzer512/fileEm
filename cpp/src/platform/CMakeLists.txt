add_library(fileem_platform STATIC platform_module.cpp)
target_include_directories(fileem_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_platform PUBLIC fileem_core Qt6::Core)
fileem_warnings(fileem_platform)
