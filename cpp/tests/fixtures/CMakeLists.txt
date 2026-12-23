# Test file builders. fileem_fixtures has no Qt (fuzz seeds use it); fileem_fixtures_qt adds the
# pictures that need a real encoder.
add_library(fileem_fixtures STATIC fixtures.cpp pictures.cpp)
target_include_directories(fileem_fixtures PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
fileem_warnings(fileem_fixtures)

add_library(fileem_fixtures_qt STATIC fixtures_qt.cpp)
target_link_libraries(fileem_fixtures_qt PUBLIC fileem_fixtures Qt6::Gui)
fileem_warnings(fileem_fixtures_qt)
