add_executable(fileem main.cpp)
target_link_libraries(fileem PRIVATE fileem_ui)
set_target_properties(fileem PROPERTIES
    INSTALL_RPATH "$<$<PLATFORM_ID:Linux>:$ORIGIN/../${CMAKE_INSTALL_LIBDIR}>")  # the deployed Qt next to it
fileem_warnings(fileem)
if(APPLE)
    # fileEm.app: the Dock and Finder take the name, the icon and the bundle id (the app id, shared with the Rust
    # app's bundle) from Info.plist
    set(FILEEM_APP_ID "com.fileem.FileEm")  # app_info::app_id(); packaging_test checks they agree
    configure_file(macos/Info.plist.in "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
    set(FILEEM_ICNS "${FILEEM_REPO_ROOT}/cpp/packaging/icons/fileem.icns")
    set_source_files_properties("${FILEEM_ICNS}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(fileem PRIVATE "${FILEEM_ICNS}")
    # INSTALL_RPATH: the installed app finds the frameworks macdeployqt puts into the bundle
    set_target_properties(fileem PROPERTIES MACOSX_BUNDLE ON OUTPUT_NAME fileEm
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
        INSTALL_RPATH "@executable_path/../Frameworks")
endif()

# A self-contained folder: `cmake --install <build> --component fileem --prefix <dist>` puts the app, the Qt libraries
# and the plugins Qt loads by name in one tree that runs without an installed Qt. The component keeps out what fetched
# third-party projects (OpenJPEG) would install.
# COMPONENT per kind: it applies only to the kind it follows
install(TARGETS fileem RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT fileem BUNDLE DESTINATION . COMPONENT fileem)
# third-party notices: the icon font (Material Design Icons, Apache 2.0) is embedded in the executable, and so is
# libopenmpt (BSD, tracker modules: cmake/Libopenmpt.cmake) and libsidplayfp (GPL 2 or later, C64 SID tunes:
# cmake/Libsidplayfp.cmake)
if(APPLE)
    set(FILEEM_NOTICE_DIR fileEm.app/Contents/Resources)
else()
    set(FILEEM_NOTICE_DIR ${CMAKE_INSTALL_DATADIR}/doc/fileem)
endif()
install(FILES "${CMAKE_SOURCE_DIR}/src/ui/icons/LICENSE-materialdesignicons.txt"
    DESTINATION ${FILEEM_NOTICE_DIR} COMPONENT fileem)
install(FILES "${FILEEM_LIBOPENMPT_LICENSE}" RENAME LICENSE-libopenmpt.txt
    DESTINATION ${FILEEM_NOTICE_DIR} COMPONENT fileem)
install(FILES "${FILEEM_LIBSIDPLAYFP_LICENSE}" RENAME LICENSE-libsidplayfp.txt
    DESTINATION ${FILEEM_NOTICE_DIR} COMPONENT fileem)
if(APPLE)
    # macdeployqt: the Qt frameworks and the plugins of the modules we link (cocoa, image formats, FFmpeg for video)
    # into fileEm.app/Contents
    qt_generate_deploy_app_script(TARGET fileem OUTPUT_SCRIPT fileem_deploy_script NO_UNSUPPORTED_PLATFORM_ERROR
        DEPLOY_TOOL_OPTIONS -always-overwrite)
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
if(APPLE)
    # macdeployqt rewrites the binaries' library paths, which breaks their signatures; Apple Silicon runs nothing
    # unsigned, so the whole bundle gets an ad-hoc signature again (no Developer ID: Gatekeeper asks on first start)
    install(CODE "
        set(app \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/fileEm.app\")
        execute_process(COMMAND codesign --force --deep --sign - \"\${app}\" RESULT_VARIABLE signed)
        if(NOT signed EQUAL 0)
            message(FATAL_ERROR \"codesign of \${app} failed\")
        endif()
    " COMPONENT fileem)
endif()
