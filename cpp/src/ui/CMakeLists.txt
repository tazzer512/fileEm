add_library(fileem_ui STATIC
    address_bar.cpp
    dialogs.cpp
    operation_ui.cpp
    progress_window.cpp
    preview_pane.cpp
    preview_window.cpp
    properties_window.cpp
    search_window.cpp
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
    menu_model.cpp
    qt_dispatcher.cpp
    snapshot.cpp
    termination.cpp
    thumbnails.cpp
    tree_model.cpp
    view_icons.cpp)
target_include_directories(fileem_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_ui PUBLIC fileem_platform fileem_img_qt fileem_img fileem_ops fileem_core Qt6::Widgets)
fileem_warnings(fileem_ui)
