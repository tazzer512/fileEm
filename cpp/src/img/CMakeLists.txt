include("${CMAKE_SOURCE_DIR}/cmake/OpenJPEG.cmake")
# tracker modules (img/tracker)
include("${CMAKE_SOURCE_DIR}/cmake/Libopenmpt.cmake")
# C64 SID tunes (img/sid)
include("${CMAKE_SOURCE_DIR}/cmake/Libsidplayfp.cmake")

add_library(fileem_img STATIC
    decode.cpp
    image.cpp
    jpeg2000.cpp
    netpbm.cpp
    psd.cpp
    raw.cpp
    exif.cpp
    info.cpp
    rotate.cpp
    sid.cpp
    source.cpp
    tga.cpp
    thumbs.cpp
    tracker.cpp)
target_include_directories(fileem_img PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(fileem_img PUBLIC fileem_core PRIVATE fileem_openjpeg fileem_libopenmpt fileem_libsidplayfp)
fileem_warnings(fileem_img)

# The adapter for PNG/JPEG/GIF/BMP and friends: QImageReader behind img::CommonDecoder.
add_library(fileem_img_qt STATIC animation.cpp qt_decoder.cpp qt_rotate.cpp)
target_link_libraries(fileem_img_qt PUBLIC fileem_img Qt6::Gui)
fileem_warnings(fileem_img_qt)
