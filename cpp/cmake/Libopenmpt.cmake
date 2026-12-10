# libopenmpt (playing tracker modules in the preview: ProTracker MOD, OctaMED, Scream Tracker, Fasttracker, Impulse
# Tracker and some 60 more, C++ only), fetched as its release source and built as our own static library: no system
# libopenmpt is needed or used. BSD licence. Third-party code: built without our warning flags. Provides the target
# fileem_libopenmpt.
#
# Built with none of its optional libraries (zlib, mpg123, Ogg / Vorbis): the packaged app must not depend on one.
# Without them, the samples a few formats keep compressed as MP3 or Vorbis (some MO3 files) play silent, and Jazz
# Jackrabbit's J2B (zlib) isn't read. The release's Makefile is not used: its sources are listed the way it lists them.

include_guard(GLOBAL)
include(FetchContent)

set(FILEEM_LIBOPENMPT_VERSION 0.8.9)
FetchContent_Declare(fileem_libopenmpt_src
    URL "https://lib.openmpt.org/files/libopenmpt/src/libopenmpt-${FILEEM_LIBOPENMPT_VERSION}+release.makefile.tar.gz"
    URL_HASH SHA256=9273b88b67973cc69e54d748ab1b749399d6d07695f1c37d0c59f88b4106074f
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR no-cmake-build)  # a folder without a CMakeLists.txt: nothing of the release's own build is added
FetchContent_MakeAvailable(fileem_libopenmpt_src)
set(_ompt "${fileem_libopenmpt_src_SOURCE_DIR}")
# its BSD notice goes into the package (src/app/CMakeLists.txt)
set(FILEEM_LIBOPENMPT_LICENSE "${_ompt}/LICENSE" CACHE INTERNAL "libopenmpt's licence, installed with the app")

# The Makefile's LIBOPENMPT_CXX_SOURCES (COMMON, SOUNDLIB and libopenmpt's own), without the archive hack.
set(_ompt_sources)
foreach(dir src/openmpt/all src/openmpt/base src/openmpt/logging src/openmpt/random common
        src/openmpt/fileformat_base src/openmpt/soundbase src/openmpt/soundfile_data
        soundlib soundlib/plugins soundlib/plugins/dmo sounddsp libopenmpt)
    file(GLOB _found CONFIGURE_DEPENDS "${_ompt}/${dir}/*.cpp")
    list(SORT _found)
    list(APPEND _ompt_sources ${_found})
endforeach()

add_library(fileem_libopenmpt STATIC ${_ompt_sources})
target_compile_features(fileem_libopenmpt PRIVATE cxx_std_20)
target_compile_definitions(fileem_libopenmpt PRIVATE LIBOPENMPT_BUILD)
target_include_directories(fileem_libopenmpt PRIVATE "${_ompt}/src" "${_ompt}/common" "${_ompt}")
# users include <libopenmpt/libopenmpt.hpp>; SYSTEM: its headers' warnings are not ours
target_include_directories(fileem_libopenmpt SYSTEM INTERFACE "${_ompt}")
set_target_properties(fileem_libopenmpt PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
find_package(Threads REQUIRED)
target_link_libraries(fileem_libopenmpt PRIVATE Threads::Threads)
unset(_ompt)
unset(_ompt_sources)
unset(_found)
