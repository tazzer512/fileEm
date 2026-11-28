# CPack: the Windows packages (a zip of the deployed folder and an MSI through WiX), built from the install component
# `fileem` only (the app, Qt from windeployqt). Linux packages come from packaging/linux (make-dist.sh, make-deb.sh,
# install.sh), which work on that same component.
#   cmake --build --preset windows-msvc-release && cd build/windows-msvc-release && cpack -G ZIP   (or -G WIX)
set(CPACK_PACKAGE_NAME "fileEm")
set(CPACK_PACKAGE_VENDOR "fileEm")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Explorer-style file manager with an optional second side")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "fileEm")
set(CPACK_PACKAGE_FILE_NAME "fileem-qt-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}")
set(CPACK_RESOURCE_FILE_LICENSE "${FILEEM_REPO_ROOT}/LICENSE")
set(CPACK_PACKAGE_EXECUTABLES "fileem;fileEm")  # the Start menu shortcut
set(CPACK_COMPONENTS_ALL fileem)                 # never the third-party projects' headers and libraries
set(CPACK_ARCHIVE_COMPONENT_INSTALL OFF)
set(CPACK_STRIP_FILES ON)
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
    # A fixed upgrade code: a newer MSI replaces the installed one. Never change it.
    set(CPACK_WIX_UPGRADE_GUID "6F0C2B8E-3A54-4E8B-9C1D-7B2E5F4A9C31")
    set(CPACK_WIX_PRODUCT_ICON "${FILEEM_REPO_ROOT}/src/packaging/fileem.ico")
    set(CPACK_WIX_PROGRAM_MENU_FOLDER "fileEm")
    # WiX wants a license as .rtf or .txt
    configure_file("${FILEEM_REPO_ROOT}/LICENSE" "${CMAKE_BINARY_DIR}/LICENSE.txt" COPYONLY)
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_BINARY_DIR}/LICENSE.txt")
else()
    set(CPACK_GENERATOR "TGZ")
endif()
include(CPack)
