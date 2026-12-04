set(FILEEM_PLATFORM_SOURCES
    clipboard.cpp
    dir_watcher.cpp
    file_clipboard.cpp
    platform_module.cpp
    qt_clipboard.cpp
    recent_system.cpp
    shell.cpp
    uri.cpp
    volumes.cpp)
if(APPLE)
    list(APPEND FILEEM_PLATFORM_SOURCES dir_watcher_mac.cpp process_posix.cpp volumes_mac.cpp)
else()
    list(APPEND FILEEM_PLATFORM_SOURCES dir_watcher_linux.cpp process_posix.cpp volumes_posix.cpp)
endif()

add_library(fileem_platform STATIC ${FILEEM_PLATFORM_SOURCES})
target_include_directories(fileem_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_platform PUBLIC fileem_core Qt6::Core Qt6::Gui)
if(APPLE)
    target_link_libraries(fileem_platform PRIVATE "-framework CoreServices" "-framework CoreFoundation")
endif()
fileem_warnings(fileem_platform)
