#include "platform/process.h"

namespace fileem::platform {

namespace {

// UTF-8 to UTF-16 for the command line (code points only; invalid bytes become U+FFFD).
void append_utf16(std::wstring& out, const std::string& s) {
    std::size_t i = 0;
    while (i < s.size()) {
        const auto b = static_cast<unsigned char>(s[i]);
        char32_t cp = 0xFFFD;
        std::size_t len = 1;
        if (b < 0x80) {
            cp = b;
        } else if (b >= 0xC2 && b < 0xE0 && i + 1 < s.size()) {
            cp = static_cast<char32_t>(((b & 0x1F) << 6) | (s[i + 1] & 0x3F));
            len = 2;
        } else if (b >= 0xE0 && b < 0xF0 && i + 2 < s.size()) {
            cp = static_cast<char32_t>(((b & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F));
            len = 3;
        } else if (b >= 0xF0 && b < 0xF5 && i + 3 < s.size()) {
            cp = static_cast<char32_t>(((b & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) |
                                       (s[i + 3] & 0x3F));
            len = 4;
        }
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<wchar_t>(cp));
        }
    }
}

void quote_argument(std::wstring& out, const std::wstring& arg) {
    const bool plain = !arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos;
    if (plain) {
        out += arg;
        return;
    }
    out.push_back(L'"');
    std::size_t backslashes = 0;
    for (const wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');  // backslashes before a quote double up
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(c);
        }
        backslashes = 0;
    }
    out.append(backslashes * 2, L'\\');  // before the closing quote
    out.push_back(L'"');
}

}  // namespace

std::string Launcher::start_command_line(const std::string&) {
    return "Raw command lines are only started on Windows.";
}

std::wstring windows_command_line(const std::vector<std::string>& argv) {
    std::wstring line;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i > 0) {
            line.push_back(L' ');
        }
        std::wstring arg;
        append_utf16(arg, argv[i]);
        quote_argument(line, arg);
    }
    return line;
}

}  // namespace fileem::platform
