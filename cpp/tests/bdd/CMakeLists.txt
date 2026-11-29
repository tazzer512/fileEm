# The Gherkin runner (in-repo, see runner/README in CPP.md): parser + step registry, no Qt.
add_library(fileem_gherkin STATIC runner/gherkin.cpp)
target_include_directories(fileem_gherkin PUBLIC runner)
fileem_warnings(fileem_gherkin)

# The test driver: starts the real app (main window) for @ui scenarios; owns the fakes.
add_library(fileem_driver STATIC driver/driver.cpp)
target_include_directories(fileem_driver PUBLIC driver)
target_link_libraries(fileem_driver PUBLIC fileem_ui Qt6::Test)
fileem_warnings(fileem_driver)

# Step definitions are compiled straight into the executable so their registrars are never dropped.
add_executable(fileem_bdd main.cpp world.cpp runner/steps.cpp runner/runner.cpp
    steps/background_jobs_steps.cpp steps/bookmarks_history_steps.cpp steps/session_steps.cpp
    steps/file_entries_steps.cpp steps/file_names_steps.cpp steps/files_steps.cpp
    steps/natural_order_formats_steps.cpp steps/progress_steps.cpp steps/version_steps.cpp
    steps/archives_steps.cpp steps/file_asserts_steps.cpp steps/ops_common.cpp steps/ops_steps.cpp
    steps/pause_steps.cpp steps/platform_clipboard_steps.cpp steps/platform_shell_volumes_steps.cpp
    steps/platform_watch_steps.cpp steps/images_steps.cpp steps/preview_search_steps.cpp
    steps/ui_browsing_steps.cpp steps/ui_progress_steps.cpp steps/ui_properties_steps.cpp steps/ui_commands_steps.cpp steps/ui_columns_steps.cpp steps/ui_tree_steps.cpp steps/ui_tabs_steps.cpp steps/ui_menu_steps.cpp steps/ui_dnd_steps.cpp steps/ui_views_steps.cpp steps/ui_preview_steps.cpp steps/ui_search_steps.cpp steps/ui_bookmarks_eject_steps.cpp steps/ui_theme_steps.cpp steps/packaging_steps.cpp)
target_include_directories(fileem_bdd PRIVATE .)
target_link_libraries(fileem_bdd PRIVATE fileem_gherkin fileem_driver fileem_img_qt fileem_fixtures_qt fileem_img fileem_platform fileem_ops fileem_core)
target_compile_definitions(fileem_bdd PRIVATE FILEEM_REPO_ROOT="${FILEEM_REPO_ROOT}"
    FILEEM_BUILD_DIR="${CMAKE_BINARY_DIR}"
    FILEEM_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../data")
fileem_warnings(fileem_bdd)
# the packaging steps install and start the app
add_dependencies(fileem_bdd fileem)

set(FEATURES_DIR "${FILEEM_REPO_ROOT}/spec/features")

# Scenarios of finished milestones (highest @M tag <= FILEEM_BDD_MILESTONE): blocking; an undefined
# step there fails. The rest is reported (passed / pending / failed) but never fails ctest.
add_test(NAME bdd
    COMMAND fileem_bdd --features "${FEATURES_DIR}" --milestone ${FILEEM_BDD_MILESTONE} --select finished)
add_test(NAME bdd-pending
    COMMAND fileem_bdd --features "${FEATURES_DIR}" --milestone ${FILEEM_BDD_MILESTONE} --select open --report-only)
set_tests_properties(bdd bdd-pending PROPERTIES
    LABELS bdd
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 600)

# A stub for a later milestone skips only scenarios of earlier ones; in the others it stays undefined (pending), so the
# report of open milestones does not understate the work left.
add_test(NAME bdd-stubs
    COMMAND fileem_bdd --features "${CMAKE_CURRENT_SOURCE_DIR}/runner_features" --milestone 16 --select all --report-only)
set_tests_properties(bdd-stubs PROPERTIES
    LABELS bdd
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    PASS_REGULAR_EXPRESSION "2 scenarios: 0 passed, 0 failed, 1 pending, 1 skipped")

if(WIN32)
    set_tests_properties(bdd bdd-pending bdd-stubs PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${FILEEM_TEST_DL_PATHS}")
endif()
