# libarchive (reading 7z and RAR archives for Extract, C++ only) with liblzma from xz (7z's LZMA and LZMA2), zlib
# (Deflate) and bzip2 (BZip2), all fetched and built as static libraries: no system libarchive, liblzma, zlib or
# libbz2 is needed or used. Third-party code: built without our warning flags. Provides the target fileem_libarchive.
#
# libarchive looks for them with find_package(LibLZMA / ZLIB / BZip2); the fetched libraries are not built yet at
# configure time, so the find modules' results are given up front (headers in the source trees, our targets as the
# libraries). A static liblzma carries LZMA_API_STATIC to whatever links it. zlib and bzip2 are built from their
# sources by fileem_zlib / fileem_bzip2 (zlib's own CMake would clash with zlib-ng's `zlib` target, which minizip
# uses without the zlib API; bzip2 1.0.8 has no CMake at all). zlib-ng already provides the ZLIB::ZLIB alias, so
# FindZLIB makes no imported target of its own, and nothing else here looks for zlib or bzip2. Every other optional
# library libarchive would pick up from the system (OpenSSL, iconv, libxml2, zstd, ...) is off: the packaged app
# must not depend on one. So encrypted entries are refused with a message.

include_guard(GLOBAL)
include(FetchContent)
enable_language(C)  # for fileem_zlib and fileem_bzip2 (the project itself is C++ only)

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
# the sandbox is the xz tool's (none is built), and xz refuses it under -fsanitize (the linux-fuzz preset)
set(XZ_SANDBOX no CACHE STRING "" FORCE)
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

# ---- zlib (7z's Deflate) ----
# Only the sources: SOURCE_SUBDIR names a folder without a CMakeLists.txt, so nothing of zlib's own build is added.
FetchContent_Declare(fileem_zlib_src
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG v1.3.1
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR no-cmake-build)
FetchContent_MakeAvailable(fileem_zlib_src)
add_library(fileem_zlib STATIC)
foreach(f adler32 compress crc32 deflate gzclose gzlib gzread gzwrite infback inffast inflate inftrees trees uncompr
        zutil)
    target_sources(fileem_zlib PRIVATE "${fileem_zlib_src_SOURCE_DIR}/${f}.c")
endforeach()
target_include_directories(fileem_zlib SYSTEM PUBLIC "${fileem_zlib_src_SOURCE_DIR}")
target_compile_definitions(fileem_zlib PRIVATE HAVE_UNISTD_H _LARGEFILE64_SOURCE=1)
set_target_properties(fileem_zlib PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)

set(ZLIB_INCLUDE_DIR "${fileem_zlib_src_SOURCE_DIR}" CACHE PATH "" FORCE)
set(ZLIB_LIBRARY fileem_zlib CACHE STRING "" FORCE)

# ---- bzip2 (7z's BZip2) ----
FetchContent_Declare(fileem_bzip2_src
    GIT_REPOSITORY https://sourceware.org/git/bzip2.git
    GIT_TAG bzip2-1.0.8
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR no-cmake-build)
FetchContent_MakeAvailable(fileem_bzip2_src)
add_library(fileem_bzip2 STATIC)
foreach(f blocksort huffman crctable randtable compress decompress bzlib)
    target_sources(fileem_bzip2 PRIVATE "${fileem_bzip2_src_SOURCE_DIR}/${f}.c")
endforeach()
target_sources(fileem_bzip2 PRIVATE "${CMAKE_SOURCE_DIR}/src/ops/bzip2_internal_error.c")
target_include_directories(fileem_bzip2 SYSTEM PUBLIC "${fileem_bzip2_src_SOURCE_DIR}")
# BZ_NO_STDIO: no file helpers and no printing; its internal-error hook is src/ops/bzip2_internal_error.c
target_compile_definitions(fileem_bzip2 PUBLIC BZ_NO_STDIO)
set_target_properties(fileem_bzip2 PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)

set(BZIP2_INCLUDE_DIR "${fileem_bzip2_src_SOURCE_DIR}" CACHE PATH "" FORCE)
set(BZIP2_LIBRARIES fileem_bzip2 CACHE STRING "" FORCE)
set(BZIP2_LIBRARY_RELEASE fileem_bzip2 CACHE STRING "" FORCE)
set(BZIP2_NEED_PREFIX TRUE CACHE INTERNAL "")  # 1.0.8's names all start with BZ2_ (FindBZip2 would try a link)

# ---- libarchive: the library only, liblzma, zlib, bzip2 and nothing else from outside ----
foreach(option ENABLE_MBEDTLS ENABLE_NETTLE ENABLE_OPENSSL ENABLE_MD ENABLE_LIBB2 ENABLE_LZ4 ENABLE_LZO ENABLE_ZSTD
        ENABLE_LIBXML2 ENABLE_BSDXML ENABLE_EXPAT ENABLE_WIN32_XMLLITE ENABLE_PCREPOSIX
        ENABLE_PCRE2POSIX ENABLE_LIBGCC ENABLE_CNG ENABLE_TAR ENABLE_CPIO ENABLE_CAT ENABLE_UNZIP ENABLE_XATTR
        ENABLE_ACL ENABLE_ICONV ENABLE_TEST ENABLE_COVERAGE ENABLE_INSTALL ENABLE_WERROR)
    set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(ENABLE_LZMA ON CACHE BOOL "" FORCE)
set(ENABLE_ZLIB ON CACHE BOOL "" FORCE)
set(ENABLE_BZip2 ON CACHE BOOL "" FORCE)
# No regular expressions (only for libarchive's file matching, which Extract doesn't use): with AUTO, a system
# without POSIX regex (Windows) goes on to look for libgcc and stops the configure when that is off
set(POSIX_REGEX_LIB NONE CACHE STRING "" FORCE)

FetchContent_Declare(libarchive
    GIT_REPOSITORY https://github.com/libarchive/libarchive.git
    GIT_TAG v3.8.11
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(libarchive)
# Plain C libraries: no Qt automoc (it would add a C++ file that gets xz's C-only warning flags).
set_target_properties(archive_static liblzma fileem_zlib fileem_bzip2 PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
set(BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS_SAVED} CACHE BOOL "" FORCE)

add_library(fileem_libarchive INTERFACE)
target_link_libraries(fileem_libarchive INTERFACE archive_static liblzma fileem_zlib fileem_bzip2)
target_include_directories(fileem_libarchive SYSTEM INTERFACE "${libarchive_SOURCE_DIR}/libarchive")
# archive_static has LIBARCHIVE_STATIC only for its own sources: without it, archive.h declares its functions
# dllimport on Windows and nothing links
target_compile_definitions(fileem_libarchive INTERFACE LIBARCHIVE_STATIC)
