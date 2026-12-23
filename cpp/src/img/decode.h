#pragma once
// One decode(path, max side) for every format: never enlarged, upright (EXIF orientation applied),
// and "nothing" (not an error, not garbage) for what can't be shown. Our own readers (Photoshop,
// camera raw, JPEG 2000, Netpbm) live in their own headers; PNG/JPEG/GIF/BMP and friends go
// through an injected CommonDecoder (the Qt adapter in img_qt), so this library stays Qt-free.
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

#include "img/image.h"
#include "img/source.h"

namespace fileem::img {

/// The kinds of image files, by who decodes them.
enum class Format { Common, Psd, Raw, Jpeg2000, Netpbm, Tga };

/// The format of a file with this extension (any case), if it is an image we decode.
std::optional<Format> format_of(std::string_view extension);

/// Bigger files are not worth decoding for a thumbnail (Photoshop, raw, Netpbm and JPEG 2000 read
/// only a part or decode a smaller resolution, so even big ones are fine).
std::uint64_t max_file_size(Format f);

/// What a general-purpose decoder returns: the pixels as stored and the EXIF orientation the file
/// asks for (1: none). The decoder must refuse pictures needing more than MAX_DECODE_BYTES before
/// allocating them, and must not apply the orientation itself.
struct CommonDecoded {
    Image image;
    int orientation = 1;
};

class CommonDecoder {
public:
    virtual ~CommonDecoder() = default;
    /// Decodes whatever the bytes are by content (not by name); nullopt for what it can't show. `max_side` is the longer
    /// side the caller will keep: a decoder that can (JPEG's DCT scaling) decodes at most that big, and the size limit
    /// then applies to what it allocates, not to the picture's full size.
    virtual std::optional<CommonDecoded> decode(Source& source, int max_side) = 0;
};

/// Installs the decoder for common formats (null: none, they give nullopt). Install it once at
/// start-up, before threads decode; tests swap it and put it back.
void set_common_decoder(std::shared_ptr<CommonDecoder> decoder);
std::shared_ptr<CommonDecoder> common_decoder();

/// Decodes `path` with its longer side at most `max_side` (never enlarged), upright. nullopt when
/// it isn't an image we can show, can't be read, a decoder failed internally (any exception is
/// caught: it costs one picture, not the app) or `stop` fired.
std::optional<Image> decode(const std::filesystem::path& path, int max_side, const std::stop_token& stop = {},
                            Stats* stats = nullptr);

/// The same over bytes already at hand; `extension` (lower case) picks the reader.
std::optional<Image> decode(Source& source, std::string_view extension, int max_side, const std::stop_token& stop = {},
                            Stats* stats = nullptr);

}  // namespace fileem::img
