#pragma once
// Outlook .msg files for the preview: the sender, recipients, date, subject, attachments and body, read from the MAPI
// property streams of the compound file (cfb.h). Toolkit-free; damaged or hostile files give nullopt or less, never
// more memory than the file's size.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace fileem::outlook_msg {

/// The most of a .msg file the preview reads.
inline constexpr std::size_t MAX_FILE_BYTES = 64 * 1024 * 1024;
/// The most of the body shown.
inline constexpr std::size_t MAX_BODY_BYTES = 1024 * 1024;

struct Attachment {
    std::string name;
    std::optional<std::int64_t> size;
};

struct Message {
    std::string subject;
    std::string from_name;
    std::string from_address;
    std::string to;
    std::string cc;
    std::string bcc;
    std::optional<std::int64_t> sent;  // seconds since 1970 (UTC)
    std::vector<Attachment> attachments;
    std::string body;  // plain text; from the HTML body (tags dropped) when there is no plain one
    bool body_truncated = false;
};

/// The message in `data`, or nullopt when it isn't an Outlook message.
std::optional<Message> read(std::span<const std::uint8_t> data);

/// The preview's text: header lines (From, To, Cc, Bcc, Date, Subject, Attachments), a line, the body.
/// Dates and sizes as the file list shows them (formats::date, formats::size).
std::string to_text(const Message& m);

/// HTML as plain text: tags, scripts and styles dropped, block ends become line breaks, entities decoded.
std::string html_to_text(std::string_view html);

}  // namespace fileem::outlook_msg
