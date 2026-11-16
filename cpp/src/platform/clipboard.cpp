#include "platform/clipboard.h"

#include "core/fs_util.h"

namespace fileem::platform::clipboard {

namespace {

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        start = end + 1;
    }
    return lines;
}

std::vector<std::string> utf8_paths(const std::vector<std::filesystem::path>& paths) {
    std::vector<std::string> out;
    out.reserve(paths.size());
    for (const auto& p : paths) {
        out.push_back(fs_util::to_utf8(p));
    }
    return out;
}

}  // namespace

std::string gnome_payload(const std::vector<std::string>& paths, bool cut, Os os) {
    std::string s = cut ? "cut" : "copy";
    for (const auto& p : paths) {
        s += '\n';
        s += file_uri(p, os);
    }
    return s;
}

std::optional<DecodedFiles> parse_gnome(const std::string& text, Os os) {
    const auto lines = lines_of(text);
    if (lines.empty()) {
        return std::nullopt;
    }
    DecodedFiles files;
    if (lines[0] == "cut") {
        files.cut = true;
    } else if (lines[0] != "copy") {
        return std::nullopt;
    }
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (auto p = native_from_uri(lines[i], os)) {
            files.paths.push_back(std::move(*p));
        }
    }
    if (files.paths.empty()) {
        return std::nullopt;
    }
    return files;
}

std::string uri_list(const std::vector<std::string>& paths, Os os) {
    std::string s;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) {
            s += "\r\n";
        }
        s += file_uri(paths[i], os);
    }
    return s;
}

std::vector<std::string> parse_uri_list(const std::string& text, Os os) {
    std::vector<std::string> out;
    for (auto line : lines_of(text)) {
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') {
            continue;
        }
        if (auto p = native_from_uri(line, os)) {
            out.push_back(std::move(*p));
        }
    }
    return out;
}

std::string paths_text(const std::vector<std::string>& paths, Os os) {
    std::string s;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) {
            s += os == Os::Windows ? "\r\n" : "\n";
        }
        s += paths[i];
    }
    return s;
}

std::string drop_effect(bool cut) {
    const unsigned value = cut ? 2U : 5U;  // DROPEFFECT_MOVE; DROPEFFECT_COPY | DROPEFFECT_LINK
    std::string bytes(4, '\0');
    for (int i = 0; i < 4; ++i) {
        bytes[static_cast<std::size_t>(i)] = static_cast<char>((value >> (8 * i)) & 0xFF);
    }
    return bytes;
}

bool drop_effect_is_move(const std::string& bytes) {
    return bytes.size() >= 1 && (static_cast<unsigned char>(bytes[0]) & 2U) != 0;
}

Formats encode(const std::vector<std::string>& paths, bool cut, Os os) {
    Formats formats;
    formats[kText] = paths_text(paths, os);
    formats[kUriList] = uri_list(paths, os);
    if (os == Os::Windows) {
        formats[kDropEffect] = drop_effect(cut);
    } else {
        formats[kGnomeFiles] = gnome_payload(paths, cut, os);
        formats[kKdeCut] = cut ? "1" : "0";
    }
    return formats;
}

Formats encode(const std::vector<std::filesystem::path>& paths, bool cut, Os os) {
    return encode(utf8_paths(paths), cut, os);
}

std::optional<DecodedFiles> decode_native(const Formats& formats, Os os) {
    const auto find = [&](const char* name) -> const std::string* {
        const auto it = formats.find(name);
        return it == formats.end() ? nullptr : &it->second;
    };
    if (os == Os::Linux) {
        if (const auto* gnome = find(kGnomeFiles)) {
            if (auto files = parse_gnome(*gnome, os)) {
                return files;
            }
        }
    }
    const auto* list = find(kUriList);
    if (list == nullptr) {
        return std::nullopt;
    }
    DecodedFiles files;
    files.paths = parse_uri_list(*list, os);
    if (files.paths.empty()) {
        return std::nullopt;
    }
    if (os == Os::Windows) {
        const auto* effect = find(kDropEffect);
        files.cut = effect != nullptr && drop_effect_is_move(*effect);
    } else {
        const auto* kde = find(kKdeCut);
        files.cut = kde != nullptr && !kde->empty() && (*kde)[0] == '1';
    }
    return files;
}

std::optional<ClipFiles> decode(const Formats& formats, Os os) {
    auto native = decode_native(formats, os);
    if (!native) {
        return std::nullopt;
    }
    ClipFiles files;
    files.cut = native->cut;
    for (const auto& p : native->paths) {
        files.paths.push_back(fs_util::from_utf8(p));
    }
    return files;
}

}  // namespace fileem::platform::clipboard
