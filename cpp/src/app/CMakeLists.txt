add_executable(fileem main.cpp)
target_link_libraries(fileem PRIVATE fileem_ui)
set_target_properties(fileem PROPERTIES WIN32_EXECUTABLE ON)
fileem_warnings(fileem)
