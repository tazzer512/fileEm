#include "platform/uri.h"

#include <cctype>

#include "core/fs_util.h"

namespace fileem::platform {

namespace {

bool is_unreserved(unsigned char b) {
    return std::isalnum(b) != 0 || b == '-' || b == '_' || b == '.' || b == '~';
}

void append_encoded(std::string& out, std::string_view text, bool keep_colon) {
    static const char* hex = "0123456789ABCDEF";
    for (const char ch : text) {
        const auto b = static_cast<unsigned char>(ch);
        if (b < 0x80 && (is_unreserved(b) || b == '/' || (keep_colon && b == ':'))) {
            out.push_back(ch);
        } else {
            out.push_back('%');
            out.push_back(hex[b >> 4]);
            out.push_back(hex[b & 15]);
        }
    }
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

std::string unescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hex_value(s[i + 1]) >= 0 && hex_value(s[i + 2]) >= 0) {
            out.push_back(static_cast<char>(hex_value(s[i + 1]) << 4 | hex_value(s[i + 2])));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

}  // namespace

std::string file_uri(std::string_view native, Os os) {
    std::string out = "file://";
    if (os == Os::Windows) {
        std::string text(native);
        for (char& c : text) {
            if (c == '\\') {
                c = '/';
            }
        }
        if (text.rfind("//", 0) == 0) {  // UNC: the server is the host part
            append_encoded(out, text.substr(2), false);
            return out;
        }
        out.push_back('/');
        append_encoded(out, text, true);
        return out;
    }
    append_encoded(out, native, false);
    return out;
}

std::string file_uri(const std::filesystem::path& p) {
    return file_uri(fs_util::to_utf8(p), current_os());
}

std::optional<std::string> native_from_uri(std::string_view uri, Os os) {
    while (!uri.empty() && std::isspace(static_cast<unsigned char>(uri.front())) != 0) {
        uri.remove_prefix(1);
    }
    while (!uri.empty() && std::isspace(static_cast<unsigned char>(uri.back())) != 0) {
        uri.remove_suffix(1);
    }
    if (uri.rfind("file://", 0) != 0) {
        return std::nullopt;
    }
    std::string_view rest = uri.substr(7);
    std::string host;
    if (rest.empty()) {
        return std::nullopt;
    }
    if (rest.front() != '/') {  // file://host/path
        const auto slash = rest.find('/');
        if (slash == std::string_view::npos) {
            return std::nullopt;
        }
        host = std::string(rest.substr(0, slash));
        rest = rest.substr(slash);
    }
    std::string path = unescape(rest);
    if (host == "localhost") {
        host.clear();
    }
    if (os == Os::Windows) {
        for (char& c : path) {
            if (c == '/') {
                c = '\\';
            }
        }
        if (!host.empty()) {
            return "\\\\" + host + path;
        }
        // "/C:\dir" -> "C:\dir"
        if (path.size() >= 3 && path[0] == '\\' && path[2] == ':') {
            path.erase(0, 1);
        }
    }
    return path;
}

std::optional<std::filesystem::path> path_from_uri(std::string_view uri) {
    const auto native = native_from_uri(uri, current_os());
    if (!native) {
        return std::nullopt;
    }
    return fs_util::from_utf8(*native);
}

}  // namespace fileem::platform
