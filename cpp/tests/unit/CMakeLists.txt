include(Catch)

add_executable(fileem_unit_tests
    app_info_test.cpp
    eta_test.cpp
    file_entry_test.cpp
    file_types_test.cpp
    formats_test.cpp
    fs_util_test.cpp
    listing_test.cpp
    natural_order_test.cpp
    text_test.cpp)
target_link_libraries(fileem_unit_tests PRIVATE fileem_core Catch2::Catch2WithMain)
target_compile_definitions(fileem_unit_tests PRIVATE FILEEM_REPO_ROOT="${FILEEM_REPO_ROOT}")
fileem_warnings(fileem_unit_tests)

# One ctest test per Catch2 test case, all labelled "unit".
catch_discover_tests(fileem_unit_tests PROPERTIES LABELS unit)

# Tests of the test infrastructure: the Gherkin parser and the driver starting the main window.
add_executable(fileem_runner_tests gherkin_test.cpp driver_test.cpp)
target_link_libraries(fileem_runner_tests PRIVATE fileem_gherkin fileem_driver Catch2::Catch2WithMain)
target_include_directories(fileem_runner_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../bdd")
target_compile_definitions(fileem_runner_tests PRIVATE FILEEM_REPO_ROOT="${FILEEM_REPO_ROOT}")
fileem_warnings(fileem_runner_tests)
catch_discover_tests(fileem_runner_tests PROPERTIES LABELS unit
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TEST_PREFIX "runner:")
