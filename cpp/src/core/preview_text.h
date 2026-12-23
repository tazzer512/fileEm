#pragma once
// What the preview can show for a file, and the text reading it needs. No Qt;
// reading the disk is meant for a background thread.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace fileem::preview {

enum class Kind { Image, Psd, Raw, ImageIo, Video, Audio, Module, Sid, Pdf, Mail, Model3d, Office, Archive, Certificate, JavaClass, Text, Folder, Other };
/// Audio: a music file the pane plays (the Audio category but MIDI, which the player can't play).
/// Module: a tracker module (file_types::is_module), played through libopenmpt.
/// Sid: a Commodore 64 SID tune (file_types::is_sid), played through libsidplayfp.
/// Archive: an archive whose entries the preview lists (ops::archive_listing::listable; chosen by the window,
/// which knows the whole name: .tar.gz). Certificate: a .pem, .crt, .cer, .der, .cert or .ca-bundle file,
/// shown decoded when it holds a certificate (chosen by the window too). JavaClass: a compiled Java class, shown as
/// Java source (core/java_decompiler). Model3d: 3MF, STL and OBJ.

/// Text is shown up to this much; the window says when a file is longer.
inline constexpr std::size_t MAX_TEXT_BYTES = 256 * 1024;
/// The rest of a longer text is read after its start in pieces of this size (the window takes in one at a time: 4 MB
/// of short lines held it up for over a second)...
inline constexpr std::size_t TEXT_PIECE_BYTES = 1024 * 1024;
/// ...up to this much in all; the window says when a file is longer still.
inline constexpr std::size_t MAX_WHOLE_TEXT_BYTES = 64 * 1024 * 1024;

/// How a file is shown (the "Show as" button): Auto is what its name and content say, the others are the user's choice
/// for this file, whatever it is.
enum class ViewAs { Auto, Text, Raw, Java, Certificate, Markdown, Log, Json, Xml, Yaml, Properties };

/// What the choice is called ("Plain text", "Raw (hexadecimal)").
const char* view_name(ViewAs view);
/// The name that stands for the file while it is shown as something else: the colours, checks and the log level box go
/// by the name's extension. Its own name for Auto, one without an extension for plain text.
std::string assumed_name(ViewAs view, const std::string& name);

/// The kind judged from the name alone (`extension` lower case, may be empty). Unknown files are
/// Other; read_text may still find text in them.
Kind kind_of(std::string_view extension, bool directory);

/// Markdown files (`extension` lower case: md, markdown, mdown, mkd, mkdn): the preview shows them rendered, with a
/// button back to the text.
bool is_markdown(std::string_view extension);

/// Text read for the preview: the content (UTF-8) and whether the file is longer than what was read.
struct Text {
    std::string content;
    bool truncated = false;
    /// Where the file goes on after `content` (bytes; a character cut off at the limit isn't part of it), and whether
    /// it was read as Latin-1: what read_more needs.
    std::uint64_t next = 0;
    bool latin1 = false;
    bool utf16 = false;   // read as UTF-16: the rest of a longer file isn't read, and it can't be edited here
    bool binary = false;  // not text at all, shown as such because it was asked for
};

/// The start of a file's bytes as text: UTF-8, UTF-16 (a byte order mark, or every other byte 0), else Latin-1; nullopt
/// when they look binary. `force`: binary data too, with a dot for what isn't a character.
std::optional<Text> text_of(std::span<const std::uint8_t> data, bool truncated, bool force = false);

/// The bytes in rows of 16: offset, hexadecimal, and as characters.
std::string hex_dump(std::span<const std::uint8_t> data);
/// The most of a file shown that way.
inline constexpr std::size_t MAX_RAW_BYTES = 256 * 1024;
/// The start of a file as hex_dump gives it. nullopt when it isn't a regular file; throws when it can't be read.
std::optional<Text> read_raw(const std::filesystem::path& file, std::size_t max_bytes = MAX_RAW_BYTES);

/// A further piece of a text file.
struct TextPiece {
    std::string content;
    std::uint64_t next = 0;  // where the file goes on after this piece
    bool end = false;        // nothing is left after `next`
    bool lossy = false;      // bytes that aren't UTF-8 became U+FFFD (the start was UTF-8)
};

/// Reads the start of a file as text (UTF-8, else Latin-1), or nullopt when it looks binary (NUL
/// bytes or many control characters; `force`: that too, see text_of) or is not a regular file. Reads at most `max_bytes`. Throws
/// std::runtime_error when the file can't be read.
std::optional<Text> read_text(const std::filesystem::path& file, std::size_t max_bytes, bool force = false);

/// The piece of `file` from byte `offset` on, at most `max_bytes`, decoded as the start was (`latin1`, else UTF-8). A
/// piece that isn't the file's last ends after its last line end (when it has one), so a "\r\n" or a character is
/// never split between two pieces. Throws std::runtime_error when the file can't be read.
TextPiece read_more(const std::filesystem::path& file, std::uint64_t offset, std::size_t max_bytes, bool latin1);

/// NUL bytes, or more than 5% control characters (other than tab, newline, CR, form feed, escape)
/// in the first 8 KB.
bool looks_binary(std::span<const std::uint8_t> data);

/// UTF-8 (tolerating a character cut off at the end of a truncated read; a BOM dropped), else Latin-1.
std::string decode(std::span<const std::uint8_t> data, bool truncated);

}  // namespace fileem::preview
