string(TIMESTAMP FILEEM_BUILD_DATE "%Y-%m-%d" UTC)
configure_file(version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/fileem/version.h" @ONLY)

add_library(fileem_core STATIC
    address.cpp
    app_info.cpp
    autosave.cpp
    bookmarks.cpp
    cfb.cpp
    chars.cpp
    columns.cpp
    grid_layout.cpp
    dnd.cpp
    dispatcher.cpp
    eta.cpp
    file_entry.cpp
    file_search.cpp
    file_types.cpp
    formats.cpp
    fs_util.cpp
    java_class.cpp
    java_code.cpp
    java_decompiler.cpp
    jobs.cpp
    list_status.cpp
    listing.cpp
    marquee.cpp
    mesh_files.cpp
    model3mf.cpp
    orbit_camera.cpp
    folder_summary.cpp
    measure.cpp
    svg_safe.cpp
    nav_history.cpp
    natural_order.cpp
    os.cpp
    outlook_msg.cpp
    places.cpp
    preview_text.cpp
    preview_lines.cpp
    spectrum.cpp
    syntax.cpp
    archive_tree.cpp
    base64.cpp
    docx.cpp
    office_docs.cpp
    iwork.cpp
    recent_files.cpp
    preview_zoom.cpp
    progress_line.cpp
    properties.cpp
    search_history.cpp
    search_results.cpp
    session.cpp
    sha.cpp
    text.cpp
    text_check.cpp
    theme.cpp
    toolbar_icons.cpp
    view_mode.cpp
    x509.cpp)
target_include_directories(fileem_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/generated")
find_package(Threads REQUIRED)
target_link_libraries(fileem_core PUBLIC Threads::Threads)
fileem_warnings(fileem_core)
# the preview's YAML check (core/text_check): yaml-cpp, fetched and linked statically
include("${CMAKE_SOURCE_DIR}/cmake/YamlCpp.cmake")
target_link_libraries(fileem_core PRIVATE yaml-cpp::yaml-cpp)
