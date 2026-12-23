include(Catch)

add_executable(fileem_unit_tests
    address_test.cpp
    chars_test.cpp
    app_info_test.cpp
    autosave_test.cpp
    bookmarks_test.cpp
    clipboard_test.cpp
    columns_test.cpp
    dir_watcher_test.cpp
    eta_test.cpp
    file_entry_test.cpp
    file_operation_test.cpp
    archives_7z_rar_test.cpp
    file_search_test.cpp
    file_types_test.cpp
    formats_test.cpp
    fs_util_test.cpp
    image_decode_test.cpp
    image_io_reader_test.cpp
    session_format_test.cpp
    jobs_test.cpp
    list_status_test.cpp
    measure_test.cpp
    listing_test.cpp
    nav_history_test.cpp
    names_test.cpp
    model3mf_test.cpp
    orbit_camera_test.cpp
    natural_order_test.cpp
    outlook_msg_test.cpp
    packaging_test.cpp
    places_test.cpp
    preview_pane_test.cpp
    preview_archive_test.cpp
    preview_audio_test.cpp
    preview_documents_test.cpp
    preview_edit_test.cpp
    preview_media_test.cpp
    preview_text_test.cpp
    ui_hang_test.cpp
    preview_test.cpp
    preview_lines_test.cpp
    syntax_test.cpp
    docx_test.cpp
    office_docs_test.cpp
    x509_test.cpp
    iwork_test.cpp
    java_decompiler_test.cpp
    mesh_files_test.cpp
    properties_test.cpp
    psd_reader_test.cpp
    raw_reader_test.cpp
    rotate_test.cpp
    spectrum_test.cpp
    tracker_test.cpp
    sid_test.cpp
    visuals_test.cpp
    svg_safe_test.cpp
    folder_summary_test.cpp
    picture_formats_test.cpp
    preview_pictures_test.cpp
    search_history_test.cpp
    recent_files_test.cpp
    search_results_test.cpp
    ui_search_test.cpp
    ui_bookmarks_test.cpp
    session_test.cpp
    shell_test.cpp
    ui_dialogs_test.cpp
    ui_dnd_test.cpp
    ui_icons_test.cpp
    ui_models_test.cpp
    ui_progress_test.cpp
    ui_menus_test.cpp
    ui_tabs_test.cpp
    ui_views_test.cpp
    text_test.cpp
    text_check_test.cpp
    theme_test.cpp
    ui_theme_test.cpp
    ui_titlebar_test.cpp
    thumbs_test.cpp
    trash_test.cpp
    view_mode_test.cpp
    volumes_test.cpp)
target_link_libraries(fileem_unit_tests PRIVATE Qt6::Test fileem_ui fileem_img_qt fileem_img fileem_fixtures_qt fileem_platform fileem_ops fileem_core fileem_libarchive Catch2::Catch2WithMain)
target_compile_definitions(fileem_unit_tests PRIVATE FILEEM_REPO_ROOT="${FILEEM_REPO_ROOT}"
    FILEEM_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../data")
fileem_warnings(fileem_unit_tests)

# One ctest test per Catch2 test case, all labelled "unit".
catch_discover_tests(fileem_unit_tests PROPERTIES LABELS unit)

# Tests of the test infrastructure: the Gherkin parser and the driver starting the main window.
add_executable(fileem_runner_tests gherkin_test.cpp driver_test.cpp)
target_link_libraries(fileem_runner_tests PRIVATE fileem_gherkin fileem_driver Catch2::Catch2WithMain)
target_include_directories(fileem_runner_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../bdd" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(fileem_runner_tests PRIVATE FILEEM_REPO_ROOT="${FILEEM_REPO_ROOT}")
fileem_warnings(fileem_runner_tests)
catch_discover_tests(fileem_runner_tests PROPERTIES LABELS unit
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TEST_PREFIX "runner:")
