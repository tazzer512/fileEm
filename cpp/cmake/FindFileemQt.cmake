# Qt 6.8+: from vcpkg (toolchain file) or an installed Qt. With FILEEM_SYSTEM_QT (default ON) the
# search path is extended by, in order: CMAKE_PREFIX_PATH, $QT_ROOT, $QT_ROOT_DIR (install-qt-action),
# and the newest ~/Qt/<version>/gcc_64 | msvc2022_64 | macos (aqtinstall's default layout).
option(FILEEM_SYSTEM_QT "Look for an installed Qt (aqtinstall, distro) instead of vcpkg's" ON)

if(FILEEM_SYSTEM_QT AND NOT Qt6_DIR)
    set(_fileem_qt_hints "")
    foreach(var QT_ROOT QT_ROOT_DIR)
        if(DEFINED ENV{${var}} AND NOT "$ENV{${var}}" STREQUAL "")
            list(APPEND _fileem_qt_hints "$ENV{${var}}")
        endif()
    endforeach()
    if(NOT _fileem_qt_hints)
        set(_home "$ENV{HOME}")
        if(NOT _home)
            set(_home "$ENV{USERPROFILE}")
        endif()
        # The CI version (6.8.x) first, so local and CI builds agree; then the newest other one.
        file(GLOB _installs_68 "${_home}/Qt/6.8.*/gcc_64" "${_home}/Qt/6.8.*/msvc*_64" "${_home}/Qt/6.8.*/macos")
        file(GLOB _installs "${_home}/Qt/6.*/gcc_64" "${_home}/Qt/6.*/msvc*_64" "${_home}/Qt/6.*/macos")
        list(SORT _installs COMPARE NATURAL ORDER DESCENDING)
        list(SORT _installs_68 COMPARE NATURAL ORDER DESCENDING)
        list(APPEND _fileem_qt_hints ${_installs_68} ${_installs})
    endif()
    list(APPEND CMAKE_PREFIX_PATH ${_fileem_qt_hints})
endif()

# ShaderTools: qsb, which compiles the 3D view's shaders at build time (nothing of it ships with the app).
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Multimedia Pdf PdfWidgets ShaderTools Test)
# QRhi (<rhi/qrhi.h>, the 3D view) is in Qt Gui's private part; Qt 6.9+ asks for it by name.
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()
message(STATUS "Qt ${Qt6_VERSION} from ${Qt6_DIR}")
