add_library(fileem_ui STATIC
    address_bar.cpp
    app_setup.cpp
    dialogs.cpp
    elided_label.cpp
    hang_log.cpp
    mac_keys.cpp
    mac_titlebar.cpp
    operation_ui.cpp
    progress_window.cpp
    audio_view.cpp
    module_player.cpp
    archive_view.cpp
    preview_pane.cpp
    preview_pane_media.cpp
    preview_pane_text.cpp
    preview_pane_tools.cpp
    moving_picture.cpp
    preview_window_folder.cpp
    media_player.cpp
    rendered_view.cpp
    video_view.cpp
    model_view.cpp
    preview_window.cpp
    preview_window_entries.cpp
    preview_window_save.cpp
    preview_load.cpp
    preview_load_models.cpp
    spectrum_view.cpp
    visuals.cpp
    dancer.cpp
    demo_scene.cpp
    wireframes.cpp
    properties_window.cpp
    search_window.cpp
    base64_window.cpp
    bookmarks_window.cpp
    context_menu.cpp
    explorer_side.cpp
    icon_label.cpp
    keep_above.cpp
    wayland_parent.cpp
    file_grid.cpp
    file_list_model.cpp
    file_tab.cpp
    dnd.cpp
    file_table.cpp
    folder_tree.cpp
    main_window.cpp
    main_window_files.cpp
    main_window_menus.cpp
    main_window_places.cpp
    main_window_session.cpp
    main_window_toolbar.cpp
    mdi.cpp
    system_icons.cpp
    menu_model.cpp
    qt_dispatcher.cpp
    snapshot.cpp
    termination.cpp
    themes.cpp
    thumbnails.cpp
    tree_model.cpp)
target_include_directories(fileem_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_ui PUBLIC fileem_platform fileem_img_qt fileem_img fileem_ops fileem_core Qt6::Widgets Qt6::Multimedia Qt6::PdfWidgets
    PRIVATE Qt6::GuiPrivate)
fileem_warnings(fileem_ui)

# fileEm's title bar on Wayland (ui/wayland_decoration): a Qt Wayland decoration plugin built into the app as a static
# plugin, Linux only, when Qt's WaylandClient (its private part) and libwayland-client with its headers are there (Qt's
# WaylandClient loads that library anyway). ui/wayland_parent uses the same.
if(UNIX AND NOT APPLE)
    find_package(Qt6 QUIET COMPONENTS WaylandClient)
    if(Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
        find_package(Qt6 QUIET COMPONENTS WaylandClientPrivate)
    endif()
    find_path(FILEEM_WAYLAND_CLIENT_INCLUDE wayland-client.h)
    find_library(FILEEM_WAYLAND_CLIENT_LIBRARY wayland-client)
    if(TARGET Qt6::WaylandClientPrivate AND FILEEM_WAYLAND_CLIENT_INCLUDE AND FILEEM_WAYLAND_CLIENT_LIBRARY)
        target_sources(fileem_ui PRIVATE wayland_decoration.cpp)
        # the moc output included in it exports the plugin as a static one (Q_IMPORT_PLUGIN in app_setup.cpp)
        set_source_files_properties(wayland_decoration.cpp PROPERTIES COMPILE_DEFINITIONS QT_STATICPLUGIN)
        target_link_libraries(fileem_ui PRIVATE Qt6::WaylandClientPrivate ${FILEEM_WAYLAND_CLIENT_LIBRARY})
        target_compile_definitions(fileem_ui PUBLIC FILEEM_WAYLAND_DECORATION=1)
        message(STATUS "Wayland title bar: built in")
    else()
        message(STATUS "Wayland title bar: not built (no Qt WaylandClient or wayland-client.h): Qt's own is used")
    endif()
endif()

# The theme sheets and the app icon (the PNGs in packaging/icons, drawn by tools/make-icon.py) as resources.
set(FILEEM_THEME_FILES_REL themes/app.qss)
foreach(family windows macos adwaita aurora)
    list(APPEND FILEEM_THEME_FILES_REL themes/${family}.qss themes/${family}-light.colors themes/${family}-dark.colors)
endforeach()
qt_add_resources(fileem_ui "fileem_themes" PREFIX "/themes"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/themes"
    FILES ${FILEEM_THEME_FILES_REL})
set(FILEEM_ICON_DIR "${FILEEM_REPO_ROOT}/cpp/packaging/icons")
set(FILEEM_ICON_FILES)
foreach(size 16 24 32 48 64 128 256 512)
    list(APPEND FILEEM_ICON_FILES "${FILEEM_ICON_DIR}/fileem-${size}.png")
endforeach()
qt_add_resources(fileem_ui "fileem_icons" PREFIX "/icons" BASE "${FILEEM_ICON_DIR}" FILES ${FILEEM_ICON_FILES})
# The icons: the Material Design Icons the app uses, a subset font made by cpp/tools/make-icon-font.py (ui/mdi).
qt_add_resources(fileem_ui "fileem_mdi" PREFIX "/mdi" BASE "${CMAKE_CURRENT_SOURCE_DIR}/icons"
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/icons/materialdesignicons-subset.ttf")
# The 3D view's shaders (ui/model_view), compiled by qsb for every graphics API (SPIR-V, GLSL, HLSL, MSL).
qt_add_shaders(fileem_ui "fileem_model_shaders" PREFIX "/shaders" BASE "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    GLSL "120,150,300es"
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/shaders/model.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/model.frag")
