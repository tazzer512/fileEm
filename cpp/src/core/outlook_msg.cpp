#include "core/outlook_msg.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>

#include "core/cfb.h"
#include "core/formats.h"
#include "core/text.h"

namespace fileem::outlook_msg {

namespace {

// MAPI property ids and types
constexpr std::uint16_t SUBJECT = 0x0037;
constexpr std::uint16_t CLIENT_SUBMIT_TIME = 0x0039;
constexpr std::uint16_t SENDER_NAME = 0x0C1A;
constexpr std::uint16_t SENDER_EMAIL = 0x0C1F;
constexpr std::uint16_t SENDER_SMTP = 0x5D01;
constexpr std::uint16_t DISPLAY_BCC = 0x0E02;
constexpr std::uint16_t DISPLAY_CC = 0x0E03;
constexpr std::uint16_t DISPLAY_TO = 0x0E04;
constexpr std::uint16_t DELIVERY_TIME = 0x0E06;
constexpr std::uint16_t BODY = 0x1000;
constexpr std::uint16_t BODY_HTML = 0x1013;
constexpr std::uint16_t ATTACH_SIZE = 0x0E20;
constexpr std::uint16_t ATTACH_FILENAME = 0x3704;
constexpr std::uint16_t ATTACH_LONG_FILENAME = 0x3707;
constexpr std::uint16_t DISPLAY_NAME = 0x3001;
constexpr std::uint16_t PT_LONG = 0x0003;
constexpr std::uint16_t PT_STRING8 = 0x001E;
constexpr std::uint16_t PT_UNICODE = 0x001F;
constexpr std::uint16_t PT_SYSTIME = 0x0040;
constexpr std::uint16_t PT_BINARY = 0x0102;

std::string stream_name(std::uint16_t id, std::uint16_t type) {
    char name[32];
    std::snprintf(name, sizeof name, "__substg1.0_%04X%04X", id, type);
    return name;
}

bool valid_utf8(std::string_view s) {
    std::size_t pos = 0;
    while (pos < s.size()) {
        if (text::next(s, pos) >= text::kRawByteBase) {
            return false;
        }
    }
    return true;
}

/// 8-bit text: UTF-8 when it is valid UTF-8, else Windows-1252 read as Latin-1.
std::string from_8bit(std::span<const std::uint8_t> d) {
    std::string s(d.begin(), d.end());
    if (valid_utf8(s)) {
        return s;
    }
    std::string out;
    for (const std::uint8_t b : d) {
        text::append(out, b);
    }
    return out;
}

std::string strip_nuls(std::string s) {
    const auto nul = s.find('\0');
    if (nul != std::string::npos) {
        s.resize(nul);
    }
    return s;
}

/// A string property of `storage`, Unicode or 8-bit; empty when it has none.
std::string string_prop(const cfb::File& f, int storage, std::uint16_t id, std::size_t limit, bool* truncated = nullptr) {
    for (const std::uint16_t type : {PT_UNICODE, PT_STRING8}) {
        const int e = f.child(storage, stream_name(id, type));
        if (e < 0) {
            continue;
        }
        const std::size_t bytes = type == PT_UNICODE ? limit * 2 : limit;
        const auto data = f.read(e, bytes);
        if (!data) {
            return {};
        }
        if (truncated != nullptr) {
            *truncated = f.entries()[static_cast<std::size_t>(e)].size > bytes;
        }
        std::span<const std::uint8_t> d(*data);
        if (type == PT_UNICODE) {
            d = d.first(d.size() & ~std::size_t{1});
        }
        return strip_nuls(type == PT_UNICODE ? cfb::utf16le_to_utf8(d) : from_8bit(d));
    }
    return {};
}

std::uint32_t le32(std::span<const std::uint8_t> d, std::size_t at) {
    return static_cast<std::uint32_t>(d[at]) | static_cast<std::uint32_t>(d[at + 1]) << 8 |
           static_cast<std::uint32_t>(d[at + 2]) << 16 | static_cast<std::uint32_t>(d[at + 3]) << 24;
}

/// A fixed-size property from the storage's property stream (`header` bytes before the 16-byte entries).
std::optional<std::uint64_t> fixed_prop(const cfb::File& f, int storage, std::size_t header, std::uint16_t id,
                                        std::uint16_t type) {
    const int e = f.child(storage, "__properties_version1.0");
    if (e < 0) {
        return std::nullopt;
    }
    const auto data = f.read(e, 1024 * 1024);
    if (!data) {
        return std::nullopt;
    }
    const std::span<const std::uint8_t> d(*data);
    const std::uint32_t tag = static_cast<std::uint32_t>(id) << 16 | type;
    for (std::size_t at = header; at + 16 <= d.size(); at += 16) {
        if (le32(d, at) == tag) {
            return le32(d, at + 8) | static_cast<std::uint64_t>(le32(d, at + 12)) << 32;
        }
    }
    return std::nullopt;
}

/// A FILETIME (100 ns steps since 1601) as seconds since 1970.
std::optional<std::int64_t> unix_seconds(std::optional<std::uint64_t> filetime) {
    constexpr std::uint64_t EPOCH_DIFF = 11644473600ULL;
    if (!filetime || *filetime == 0) {
        return std::nullopt;
    }
    const std::uint64_t seconds = *filetime / 10000000ULL;
    if (seconds < EPOCH_DIFF) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(seconds - EPOCH_DIFF);
}

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return out;
}

}  // namespace

std::optional<Message> read(std::span<const std::uint8_t> data) {
    const auto file = cfb::File::open(data);
    if (!file) {
        return std::nullopt;
    }
    const cfb::File& f = *file;
    // a message has a property stream and its subject or body streams at the top
    if (f.child(0, "__properties_version1.0") < 0) {
        return std::nullopt;
    }
    Message m;
    constexpr std::size_t LINE = 64 * 1024;
    m.subject = string_prop(f, 0, SUBJECT, LINE);
    m.from_name = string_prop(f, 0, SENDER_NAME, LINE);
    m.from_address = string_prop(f, 0, SENDER_SMTP, LINE);
    if (m.from_address.empty()) {
        const std::string address = string_prop(f, 0, SENDER_EMAIL, LINE);
        if (address.find('@') != std::string::npos) {
            m.from_address = address;  // an Exchange "/O=..." address says nothing to people
        }
    }
    m.to = string_prop(f, 0, DISPLAY_TO, LINE);
    m.cc = string_prop(f, 0, DISPLAY_CC, LINE);
    m.bcc = string_prop(f, 0, DISPLAY_BCC, LINE);
    m.sent = unix_seconds(fixed_prop(f, 0, 32, CLIENT_SUBMIT_TIME, PT_SYSTIME));
    if (!m.sent) {
        m.sent = unix_seconds(fixed_prop(f, 0, 32, DELIVERY_TIME, PT_SYSTIME));
    }
    m.body = string_prop(f, 0, BODY, MAX_BODY_BYTES, &m.body_truncated);
    if (text::is_blank(m.body)) {
        const int html = f.child(0, stream_name(BODY_HTML, PT_BINARY));
        const int html_text = html >= 0 ? html : f.child(0, stream_name(BODY_HTML, PT_STRING8));
        if (html_text >= 0) {
            if (const auto bytes = f.read(html_text, MAX_BODY_BYTES * 4)) {
                m.body = html_to_text(from_8bit(*bytes));
                m.body_truncated = f.entries()[static_cast<std::size_t>(html_text)].size > MAX_BODY_BYTES * 4;
            }
        }
    }
    // attachments: storages "__attach_version1.0_#00000000", in their order
    std::vector<std::pair<std::string, int>> attach;
    for (const int c : f.entries()[0].children) {
        const auto& e = f.entries()[static_cast<std::size_t>(c)];
        if (e.storage && lower_ascii(e.name).starts_with("__attach_version1.0_#")) {
            attach.emplace_back(lower_ascii(e.name), c);
        }
    }
    std::sort(attach.begin(), attach.end());
    for (const auto& [name, storage] : attach) {
        Attachment a;
        a.name = string_prop(f, storage, ATTACH_LONG_FILENAME, 4096);
        if (a.name.empty()) {
            a.name = string_prop(f, storage, ATTACH_FILENAME, 4096);
        }
        if (a.name.empty()) {
            a.name = string_prop(f, storage, DISPLAY_NAME, 4096);
        }
        if (a.name.empty()) {
            a.name = "(attachment)";
        }
        if (const auto size = fixed_prop(f, storage, 8, ATTACH_SIZE, PT_LONG)) {
            a.size = static_cast<std::int64_t>(static_cast<std::uint32_t>(*size));
        }
        m.attachments.push_back(std::move(a));
    }
    return m;
}

std::string to_text(const Message& m) {
    std::string out;
    const auto line = [&](const char* label, const std::string& value) {
        if (!value.empty()) {
            out += label;
            out += ": ";
            out += value;
            out += '\n';
        }
    };
    std::string from = m.from_name;
    if (!m.from_address.empty() && m.from_address != m.from_name) {
        from += from.empty() ? m.from_address : " <" + m.from_address + ">";
    }
    line("From", from);
    line("To", m.to);
    line("Cc", m.cc);
    line("Bcc", m.bcc);
    line("Date", m.sent ? formats::date(FileTime(std::chrono::seconds(*m.sent))) : std::string());
    line("Subject", m.subject);
    std::string files;
    for (const Attachment& a : m.attachments) {
        if (!files.empty()) {
            files += ", ";
        }
        files += a.name;
        if (a.size) {
            files += " (" + formats::size(*a.size) + ")";
        }
    }
    line("Attachments", files);
    out += "\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\n\n";  // ────────
    std::string body = m.body;
    body.erase(std::remove(body.begin(), body.end(), '\r'), body.end());
    out += body;
    if (m.body_truncated) {
        out += "\n\n\xE2\x80\xA6 (the message is longer)";
    }
    return out;
}

std::string html_to_text(std::string_view html) {
    std::string out;
    std::size_t i = 0;
    const auto starts = [&](std::size_t at, std::string_view word) {
        return lower_ascii(html.substr(at, word.size())) == word;
    };
    while (i < html.size()) {
        const char c = html[i];
        if (c == '<') {
            const std::size_t close = html.find('>', i);
            if (close == std::string_view::npos) {
                break;
            }
            const std::string tag = lower_ascii(html.substr(i + 1, std::min<std::size_t>(close - i - 1, 12)));
            for (const std::string_view skip : {"script", "style", "head"}) {
                const bool whole = tag.size() == skip.size() || !std::isalnum(static_cast<unsigned char>(tag[skip.size()]));
                if (tag.starts_with(skip) && whole) {
                    // everything up to the closing tag goes
                    std::size_t end = close;
                    const std::string closing = "</" + std::string(skip);
                    while (end != std::string_view::npos && end < html.size() && !starts(end, closing)) {
                        end = html.find('<', end + 1);
                    }
                    i = end == std::string_view::npos ? html.size() : end;
                    goto next;
                }
            }
            if (tag.starts_with("br") || tag.starts_with("/p") || tag.starts_with("/div") || tag.starts_with("/tr") ||
                tag.starts_with("/li") || tag.starts_with("/h") || tag.starts_with("/table")) {
                out += '\n';
            } else if (tag.starts_with("li")) {
                out += "\xE2\x80\xA2 ";  // •
            } else if (tag.starts_with("td") || tag.starts_with("th")) {
                out += '\t';
            }
            i = close + 1;
        } else if (c == '&') {
            const std::size_t semi = html.find(';', i);
            if (semi != std::string_view::npos && semi - i <= 10) {
                const std::string name = lower_ascii(html.substr(i + 1, semi - i - 1));
                std::optional<char32_t> cp;
                if (name == "nbsp") cp = U' ';
                else if (name == "amp") cp = U'&';
                else if (name == "lt") cp = U'<';
                else if (name == "gt") cp = U'>';
                else if (name == "quot") cp = U'"';
                else if (name == "apos") cp = U'\'';
                else if (name.size() > 1 && name[0] == '#') {
                    try {
                        const unsigned long v = name[1] == 'x' ? std::stoul(name.substr(2), nullptr, 16) : std::stoul(name.substr(1));
                        if (v > 0 && v < 0x110000 && (v < 0xD800 || v >= 0xE000)) {
                            cp = static_cast<char32_t>(v);
                        }
                    } catch (const std::exception&) {
                    }
                }
                if (cp) {
                    text::append(out, *cp);
                    i = semi + 1;
                    continue;
                }
            }
            out += c;
            ++i;
        } else if (c == '\r' || c == '\n' || c == '\t') {
            if (!out.empty() && out.back() != ' ' && out.back() != '\n') {
                out += ' ';  // HTML line breaks are spaces
            }
            ++i;
        } else {
            out += c;
            ++i;
        }
    next:;
    }
    // at most one empty line in a row, no spaces at line starts
    std::string tidy;
    int newlines = 0;
    for (const char ch : out) {
        if (ch == '\n') {
            while (!tidy.empty() && tidy.back() == ' ') {
                tidy.pop_back();
            }
            if (++newlines <= 2) {
                tidy += ch;
            }
        } else if (ch == ' ' && (tidy.empty() || tidy.back() == '\n')) {
            continue;
        } else {
            newlines = 0;
            tidy += ch;
        }
    }
    return std::string(text::trim(tidy));
}

}  // namespace fileem::outlook_msg
