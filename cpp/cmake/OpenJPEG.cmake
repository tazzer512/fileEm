# OpenJPEG (JPEG 2000), fetched and built as a static library: the dev machines have no headers
# for it and CI would otherwise need a package per OS. Third-party code: built without our warning
# flags. Provides the target fileem_openjpeg (link it PRIVATE to fileem_img).
include_guard(GLOBAL)
include(FetchContent)

set(BUILD_SHARED_LIBS_SAVED ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_CODEC OFF CACHE BOOL "" FORCE)        # the opj_* command line tools
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_DOC OFF CACHE BOOL "" FORCE)
set(BUILD_JPIP OFF CACHE BOOL "" FORCE)
set(BUILD_JAVA OFF CACHE BOOL "" FORCE)
set(BUILD_THIRDPARTY OFF CACHE BOOL "" FORCE)   # no lcms2/png/tiff: only the codec library
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)

FetchContent_Declare(openjpeg
    GIT_REPOSITORY https://github.com/uclouvain/openjpeg.git
    GIT_TAG v2.5.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(openjpeg)
# OpenJPEG sets these (cached) and would move every executable and library of the project into its own build folder.
# Plain C library: no Qt automoc (it would add a C++ file that gets OpenJPEG's C-only warning flags).
set_target_properties(openjp2 PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
unset(EXECUTABLE_OUTPUT_PATH CACHE)
unset(LIBRARY_OUTPUT_PATH CACHE)
set(BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS_SAVED} CACHE BOOL "" FORCE)

# openjp2 only exports include paths for an installed copy: our own target points at the source and
# build trees (adding them to openjp2 itself fails CMake's export checks).
add_library(fileem_openjpeg INTERFACE)
target_link_libraries(fileem_openjpeg INTERFACE openjp2)
target_include_directories(fileem_openjpeg SYSTEM INTERFACE
    "${openjpeg_SOURCE_DIR}/src/lib/openjp2" "${openjpeg_BINARY_DIR}/src/lib/openjp2")
