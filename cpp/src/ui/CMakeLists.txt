add_library(fileem_ui STATIC main_window.cpp)
target_include_directories(fileem_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_ui PUBLIC fileem_platform fileem_img fileem_ops fileem_core Qt6::Widgets)
fileem_warnings(fileem_ui)
