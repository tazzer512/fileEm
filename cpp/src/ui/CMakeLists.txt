add_library(fileem_ui STATIC
    address_bar.cpp
    app_setup.cpp
    dialogs.cpp
    elided_label.cpp
    mac_keys.cpp
    operation_ui.cpp
    progress_window.cpp
    audio_view.cpp
    module_player.cpp
    archive_view.cpp
    preview_pane.cpp
    video_view.cpp
    model_view.cpp
    preview_window.cpp
    spectrum_view.cpp
    properties_window.cpp
    search_window.cpp
    base64_window.cpp
    bookmarks_window.cpp
    context_menu.cpp
    explorer_side.cpp
    keep_above.cpp
    file_grid.cpp
    file_list_model.cpp
    file_tab.cpp
    dnd.cpp
    file_table.cpp
    folder_tree.cpp
    main_window.cpp
    mdi.cpp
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
