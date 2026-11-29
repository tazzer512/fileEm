# minizip-ng (ZIP read/write) with zlib-ng, both fetched and built as static libraries: no system
# zlib/minizip headers are needed. Third-party code: built without our warning flags.
# Provides the target MINIZIP::minizip-ng.
include_guard(GLOBAL)
include(FetchContent)

# zlib-ng builds a shared library too while BUILD_SHARED_LIBS is undefined, and minizip links that one (on Windows a
# zlib-ng2.dll nothing finds): static only, like OpenJPEG.cmake.
set(BUILD_SHARED_LIBS_SAVED ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(MZ_COMPAT OFF CACHE BOOL "" FORCE)         # the native mz_* API, not the zlib-style one
set(MZ_ZLIB ON CACHE BOOL "" FORCE)
set(MZ_BZIP2 OFF CACHE BOOL "" FORCE)
set(MZ_LZMA OFF CACHE BOOL "" FORCE)
set(MZ_ZSTD OFF CACHE BOOL "" FORCE)
set(MZ_PKCRYPT OFF CACHE BOOL "" FORCE)
set(MZ_WZAES OFF CACHE BOOL "" FORCE)
set(MZ_OPENSSL OFF CACHE BOOL "" FORCE)
set(MZ_LIBBSD OFF CACHE BOOL "" FORCE)
set(MZ_ICONV OFF CACHE BOOL "" FORCE)          # CP437 names are converted by fileem itself
set(MZ_SIGNING OFF CACHE BOOL "" FORCE)
set(MZ_FETCH_LIBS ON CACHE BOOL "" FORCE)      # fetch zlib-ng instead of looking for a system zlib
set(MZ_FORCE_FETCH_LIBS ON CACHE BOOL "" FORCE)
set(MZ_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(MZ_BUILD_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(ZLIB_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(WITH_GTEST OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)   # we never install them (and zlib is an alias target)

FetchContent_Declare(minizip
    GIT_REPOSITORY https://github.com/zlib-ng/minizip-ng.git
    GIT_TAG 4.0.10
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(minizip)
set(BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS_SAVED} CACHE BOOL "" FORCE)
