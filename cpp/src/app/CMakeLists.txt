add_executable(fileem main.cpp)
target_link_libraries(fileem PRIVATE fileem_ui)
set_target_properties(fileem PROPERTIES WIN32_EXECUTABLE ON
    INSTALL_RPATH "$<$<PLATFORM_ID:Linux>:$ORIGIN/../${CMAKE_INSTALL_LIBDIR}>")  # the deployed Qt next to it
fileem_warnings(fileem)
if(WIN32)
    # the app icon in the exe (Explorer, the taskbar) and the manifest: per-monitor DPI v2, long paths, UTF-8 code page
    target_sources(fileem PRIVATE fileem.rc fileem.manifest)
endif()

# A self-contained folder: `cmake --install <build> --component fileem --prefix <dist>` puts the app, the Qt libraries
# and the plugins Qt loads by name in one tree that runs without an installed Qt. The component keeps out what fetched
# third-party projects (OpenJPEG) would install.
install(TARGETS fileem RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT fileem)
# third-party notices: the icon font (Material Design Icons, Apache 2.0) is embedded in the executable
install(FILES "${CMAKE_SOURCE_DIR}/src/ui/icons/LICENSE-materialdesignicons.txt"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/fileem COMPONENT fileem)
if(WIN32)
    # windeployqt: qwindows, the image formats, the styles, the MSVC runtime, in plugins/ next to bin/ (with a qt.conf);
    # offscreen too, for headless runs, as on Linux
    qt_generate_deploy_app_script(TARGET fileem OUTPUT_SCRIPT fileem_deploy_script NO_UNSUPPORTED_PLATFORM_ERROR
        DEPLOY_TOOL_OPTIONS --include-plugins qoffscreen)
elseif(UNIX AND NOT APPLE)
    # Qt's generic deploy tool copies the libraries but no plugins on Linux: these are the ones the app loads by name
    # (X11 and Wayland, the shells and decorations Wayland asks for, image formats, FFmpeg for video (its av*
    # libraries come with it), input methods, the desktop's file
    # dialogs and icons, offscreen for headless runs). Their own libraries (QtXcbQpa, QtWaylandClient ...) come with
    # them as additional modules.
    set(FILEEM_QT_PLUGIN_DIR "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
    set(FILEEM_QT_PLUGINS
        platforms/libqxcb.so platforms/libqwayland-egl.so platforms/libqwayland-generic.so platforms/libqoffscreen.so
        xcbglintegrations/libqxcb-egl-integration.so xcbglintegrations/libqxcb-glx-integration.so
        wayland-shell-integration/libxdg-shell.so wayland-shell-integration/libqt-shell.so
        wayland-decoration-client/libadwaita.so wayland-decoration-client/libbradient.so
        wayland-graphics-integration-client/libqt-plugin-wayland-egl.so
        wayland-graphics-integration-client/libshm-emulation-server.so
        platforminputcontexts/libcomposeplatforminputcontextplugin.so
        platforminputcontexts/libibusplatforminputcontextplugin.so
        platformthemes/libqxdgdesktopportal.so platformthemes/libqgtk3.so
        imageformats/libqgif.so imageformats/libqico.so imageformats/libqjpeg.so imageformats/libqsvg.so
        imageformats/libqtiff.so imageformats/libqwebp.so imageformats/libqwbmp.so imageformats/libqtga.so
        iconengines/libqsvgicon.so
        multimedia/libffmpegmediaplugin.so)
    set(FILEEM_QT_PLUGIN_FILES)
    foreach(plugin ${FILEEM_QT_PLUGINS})
        set(file "${FILEEM_QT_PLUGIN_DIR}/${plugin}")
        if(EXISTS "${file}")
            get_filename_component(kind "${plugin}" DIRECTORY)
            install(FILES "${file}" DESTINATION plugins/${kind} COMPONENT fileem)
            list(APPEND FILEEM_QT_PLUGIN_FILES "${file}")
        else()
            message(STATUS "Qt plugin not found, not packaged: ${plugin}")
        endif()
    endforeach()
    list(JOIN FILEEM_QT_PLUGIN_FILES "\" \"" plugin_list)
    qt_generate_deploy_script(TARGET fileem OUTPUT_SCRIPT fileem_deploy_script CONTENT "
qt_deploy_runtime_dependencies(
    EXECUTABLE \"$<TARGET_FILE:fileem>\"
    ADDITIONAL_MODULES \"${plugin_list}\"
    GENERATE_QT_CONF
    NO_TRANSLATIONS)
")
endif()
if(DEFINED fileem_deploy_script)
    install(SCRIPT ${fileem_deploy_script} COMPONENT fileem)
endif()
