# libsidplayfp with reSIDfp (playing Commodore 64 SID tunes in the preview), fetched as its release source and
# built as our own static library: no system libsidplayfp is needed or used. GPL 2 or later (fileEm is GPL 3).
# Third-party code: built without our warning flags. Provides the target fileem_libsidplayfp.
#
# The release's configure is not run: its three generated headers are written here (config.h, reSIDfp's
# siddefs-fp.h and sidversion.h) and its sources are listed the way its
# Makefile.am lists them, with only the reSIDfp builder (no reSID, HardSID or exSID) and the internal MD5 (no
# libgcrypt). The C64 driver binaries (psiddrv.bin, ...) come prebuilt in the release. No C64 ROMs are used or shipped:
# PSID tunes play on libsidplayfp's own driver; an RSID tune that needs the C64's BASIC or KERNAL says so.

include_guard(GLOBAL)
include(FetchContent)

set(FILEEM_LIBSIDPLAYFP_VERSION 2.9.0)
FetchContent_Declare(fileem_libsidplayfp_src
    URL "https://github.com/libsidplayfp/libsidplayfp/releases/download/v${FILEEM_LIBSIDPLAYFP_VERSION}/libsidplayfp-${FILEEM_LIBSIDPLAYFP_VERSION}.tar.gz"
    URL_HASH SHA256=5143f621841efe1abc4646fe5389b24d3d6b73752f38049112ecb8fd69eddd4a
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR no-cmake-build)  # a folder without a CMakeLists.txt: nothing of the release's own build is added
FetchContent_MakeAvailable(fileem_libsidplayfp_src)
set(_sid "${fileem_libsidplayfp_src_SOURCE_DIR}/src")
set(_sid_gen "${CMAKE_BINARY_DIR}/generated/libsidplayfp")
# its licence goes into the package (src/app/CMakeLists.txt)
set(FILEEM_LIBSIDPLAYFP_LICENSE "${fileem_libsidplayfp_src_SOURCE_DIR}/COPYING" CACHE INTERNAL
    "libsidplayfp's licence, installed with the app")

include(TestBigEndian)
test_big_endian(_sid_big_endian)
set(_sid_endian "")
if(_sid_big_endian)
    set(_sid_endian "#define WORDS_BIGENDIAN 1")
endif()
file(WRITE "${_sid_gen}/private/config.h.tmp" "\
/* written by cmake/Libsidplayfp.cmake in place of the release's configure */
#define HAVE_CXX11
#define HAVE_CXX14
#define HAVE_CXX17
#define HAVE_STRCASECMP 1
#define HAVE_STRNCASECMP 1
#define PACKAGE \"libsidplayfp\"
#define PACKAGE_NAME \"libsidplayfp\"
#define PACKAGE_VERSION \"${FILEEM_LIBSIDPLAYFP_VERSION}\"
#define PACKAGE_STRING \"libsidplayfp ${FILEEM_LIBSIDPLAYFP_VERSION}\"
#define PACKAGE_URL \"https://github.com/libsidplayfp/libsidplayfp/\"
#define VERSION \"${FILEEM_LIBSIDPLAYFP_VERSION}\"
${_sid_endian}
")
configure_file("${_sid_gen}/private/config.h.tmp" "${_sid_gen}/private/config.h" COPYONLY)  # rewritten only when it changes

set(RESID_BRANCH_HINTS 1)
set(HAVE_BUILTIN_EXPECT 1)
set(RESID_INLINING 1)
set(RESID_INLINE inline)
set(PACKAGE_VERSION ${FILEEM_LIBSIDPLAYFP_VERSION})
configure_file("${_sid}/builders/residfp-builder/residfp/siddefs-fp.h.in"
    "${_sid_gen}/private/residfp/siddefs-fp.h" @ONLY)
string(REPLACE "." ";" _sid_v "${FILEEM_LIBSIDPLAYFP_VERSION}")
list(GET _sid_v 0 LIB_MAJOR)
list(GET _sid_v 1 LIB_MINOR)
list(GET _sid_v 2 LIB_LEVEL)
configure_file("${_sid}/sidplayfp/sidversion.h.in" "${_sid_gen}/sidplayfp/sidversion.h" @ONLY)
unset(LIB_MAJOR)
unset(LIB_MINOR)
unset(LIB_LEVEL)
unset(_sid_v)
unset(RESID_BRANCH_HINTS)
unset(HAVE_BUILTIN_EXPECT)
unset(RESID_INLINING)
unset(RESID_INLINE)
unset(PACKAGE_VERSION)

# Makefile.am's libsidplayfp, libresidfp and the reSIDfp builder
set(_sid_sources)
foreach(f EventScheduler player psiddrv mixer reloc65 sidemu
        c64/c64 c64/mmu c64/VIC_II/mos656x c64/CPU/mos6510 c64/CPU/mos6510debug
        c64/CIA/interrupt c64/CIA/mos652x c64/CIA/SerialPort c64/CIA/timer c64/CIA/tod
        sidplayfp/sidplayfp sidplayfp/sidbuilder sidplayfp/SidConfig sidplayfp/SidInfo sidplayfp/SidTune
        sidplayfp/SidTuneInfo
        sidtune/MUS sidtune/p00 sidtune/prg sidtune/PSID sidtune/SidTuneBase sidtune/SidTuneTools
        utils/iniParser utils/md5Factory utils/SidDatabase utils/MD5/MD5
        )
    list(APPEND _sid_sources "${_sid}/${f}.cpp")
endforeach()
# in place of the release's builder: ours can skip through a tune (src/img/sid_chip.h)
list(APPEND _sid_sources "${CMAKE_CURRENT_LIST_DIR}/../src/img/sid_chip.cpp" "${CMAKE_CURRENT_LIST_DIR}/../src/img/sid_voices.cpp")
foreach(f Dac EnvelopeGenerator ExternalFilter Filter Filter6581 Filter8580 FilterModelConfig FilterModelConfig6581
        FilterModelConfig8580 Integrator6581 Integrator8580 OpAmp SID Spline WaveformCalculator WaveformGenerator
        resample/SincResampler)
    list(APPEND _sid_sources "${_sid}/builders/residfp-builder/residfp/${f}.cpp")
endforeach()
list(APPEND _sid_sources "${_sid}/builders/residfp-builder/residfp/version.cc")

add_library(fileem_libsidplayfp STATIC ${_sid_sources})
target_compile_features(fileem_libsidplayfp PRIVATE cxx_std_20)
target_compile_definitions(fileem_libsidplayfp PRIVATE HAVE_CONFIG_H)
# siddefs-fp.h is included as "siddefs-fp.h" from the reSIDfp folder and as "residfp/siddefs-fp.h" from the builder
target_include_directories(fileem_libsidplayfp PRIVATE
    "${_sid_gen}/private" "${_sid_gen}/private/residfp" "${_sid_gen}" "${_sid}" "${_sid}/builders/residfp-builder" "${CMAKE_CURRENT_LIST_DIR}/../src")
# users include <sidplayfp/sidplayfp.h> (SYSTEM: its warnings aren't ours);
# sidplayfp.h includes the generated sidversion.h
target_include_directories(fileem_libsidplayfp SYSTEM INTERFACE "${_sid}" "${_sid_gen}")
set_target_properties(fileem_libsidplayfp PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
find_package(Threads REQUIRED)
target_link_libraries(fileem_libsidplayfp PRIVATE Threads::Threads)
unset(_sid)
unset(_sid_gen)
unset(_sid_sources)
unset(_sid_endian)
unset(_sid_big_endian)
