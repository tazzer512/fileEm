add_library(fileem_img STATIC img_module.cpp)
target_include_directories(fileem_img PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_img PUBLIC fileem_core)
fileem_warnings(fileem_img)
