# libarchive (reading 7z and RAR archives for Extract, C++ only) with liblzma from xz (7z's LZMA and LZMA2), both
# fetched and built as static libraries: no system libarchive or liblzma is needed or used. Third-party code: built
# without our warning flags. Provides the target fileem_libarchive.
#
# libarchive looks for liblzma with find_package(LibLZMA); the fetched xz is not built yet at configure time, so
# FindLibLZMA's results are given up front (its headers in the source tree, the liblzma target as the library). A
# static liblzma carries LZMA_API_STATIC to whatever links it. Every other optional library libarchive would pick up
# from the system (zlib, bzip2, OpenSSL, iconv, libxml2, ...) is off: the packaged app must not depend on one. So 7z
# entries compressed with Deflate or BZip2 (rare; 7-Zip uses LZMA2) and encrypted entries are refused with a message.

include_guard(GLOBAL)
include(FetchContent)

set(BUILD_SHARED_LIBS_SAVED ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# ---- xz: only liblzma ----
set(XZ_NLS OFF CACHE BOOL "" FORCE)
set(XZ_DOC OFF CACHE BOOL "" FORCE)
set(XZ_DOXYGEN OFF CACHE BOOL "" FORCE)
set(XZ_TOOL_XZ OFF CACHE BOOL "" FORCE)
set(XZ_TOOL_XZDEC OFF CACHE BOOL "" FORCE)
set(XZ_TOOL_LZMADEC OFF CACHE BOOL "" FORCE)
set(XZ_TOOL_LZMAINFO OFF CACHE BOOL "" FORCE)
set(XZ_TOOL_SCRIPTS OFF CACHE BOOL "" FORCE)
set(XZ_TOOL_SYMLINKS OFF CACHE BOOL "" FORCE)
set(XZ_TOOL_SYMLINKS_LZMA OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

FetchContent_Declare(xz
    GIT_REPOSITORY https://github.com/tukaani-project/xz.git
    GIT_TAG v5.8.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(xz)

# FindLibLZMA's answers, for libarchive's find_package(LibLZMA)
set(LIBLZMA_INCLUDE_DIR "${xz_SOURCE_DIR}/src/liblzma/api" CACHE PATH "" FORCE)
set(LIBLZMA_LIBRARY liblzma CACHE STRING "" FORCE)
set(LIBLZMA_HAS_AUTO_DECODER TRUE CACHE BOOL "" FORCE)
set(LIBLZMA_HAS_EASY_ENCODER TRUE CACHE BOOL "" FORCE)
set(LIBLZMA_HAS_LZMA_PRESET TRUE CACHE BOOL "" FORCE)

# ---- libarchive: the library only, liblzma and nothing else from outside ----
foreach(option ENABLE_MBEDTLS ENABLE_NETTLE ENABLE_OPENSSL ENABLE_MD ENABLE_LIBB2 ENABLE_LZ4 ENABLE_LZO ENABLE_ZSTD
        ENABLE_ZLIB ENABLE_BZip2 ENABLE_LIBXML2 ENABLE_BSDXML ENABLE_EXPAT ENABLE_WIN32_XMLLITE ENABLE_PCREPOSIX
        ENABLE_PCRE2POSIX ENABLE_LIBGCC ENABLE_CNG ENABLE_TAR ENABLE_CPIO ENABLE_CAT ENABLE_UNZIP ENABLE_XATTR
        ENABLE_ACL ENABLE_ICONV ENABLE_TEST ENABLE_COVERAGE ENABLE_INSTALL ENABLE_WERROR)
    set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(ENABLE_LZMA ON CACHE BOOL "" FORCE)
# No regular expressions (only for libarchive's file matching, which Extract doesn't use): with AUTO, a system
# without POSIX regex (Windows) goes on to look for libgcc and stops the configure when that is off
set(POSIX_REGEX_LIB NONE CACHE STRING "" FORCE)

FetchContent_Declare(libarchive
    GIT_REPOSITORY https://github.com/libarchive/libarchive.git
    GIT_TAG v3.8.11
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(libarchive)
# Plain C libraries: no Qt automoc (it would add a C++ file that gets xz's C-only warning flags).
set_target_properties(archive_static liblzma PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
set(BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS_SAVED} CACHE BOOL "" FORCE)

add_library(fileem_libarchive INTERFACE)
target_link_libraries(fileem_libarchive INTERFACE archive_static liblzma)
target_include_directories(fileem_libarchive SYSTEM INTERFACE "${libarchive_SOURCE_DIR}/libarchive")
# archive_static has LIBARCHIVE_STATIC only for its own sources: without it, archive.h declares its functions
# dllimport on Windows and nothing links
target_compile_definitions(fileem_libarchive INTERFACE LIBARCHIVE_STATIC)
