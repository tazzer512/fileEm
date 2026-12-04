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

std::string gnome_payload(const std::vector<std::string>& paths, bool cut) {
    std::string s = cut ? "cut" : "copy";
    for (const auto& p : paths) {
        s += '\n';
        s += file_uri_text(p);
    }
    return s;
}

std::optional<DecodedFiles> parse_gnome(const std::string& text) {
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
        if (auto p = native_from_uri(lines[i])) {
            files.paths.push_back(std::move(*p));
        }
    }
    if (files.paths.empty()) {
        return std::nullopt;
    }
    return files;
}

std::string uri_list(const std::vector<std::string>& paths) {
    std::string s;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) {
            s += "\r\n";
        }
        s += file_uri_text(paths[i]);
    }
    return s;
}

std::vector<std::string> parse_uri_list(const std::string& text) {
    std::vector<std::string> out;
    for (auto line : lines_of(text)) {
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') {
            continue;
        }
        if (auto p = native_from_uri(line)) {
            out.push_back(std::move(*p));
        }
    }
    return out;
}

std::string paths_text(const std::vector<std::string>& paths) {
    std::string s;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) {
            s += "\n";
        }
        s += paths[i];
    }
    return s;
}

Formats encode(const std::vector<std::string>& paths, bool cut) {
    Formats formats;
    formats[kText] = paths_text(paths);
    formats[kUriList] = uri_list(paths);
    formats[kGnomeFiles] = gnome_payload(paths, cut);
    formats[kKdeCut] = cut ? "1" : "0";
    return formats;
}

Formats encode(const std::vector<std::filesystem::path>& paths, bool cut) {
    return encode(utf8_paths(paths), cut);
}

std::optional<DecodedFiles> decode_native(const Formats& formats, Os os) {
    const auto find = [&](const char* name) -> const std::string* {
        const auto it = formats.find(name);
        return it == formats.end() ? nullptr : &it->second;
    };
    if (os == Os::Linux) {
        if (const auto* gnome = find(kGnomeFiles)) {
            if (auto files = parse_gnome(*gnome)) {
                return files;
            }
        }
    }
    const auto* list = find(kUriList);
    if (list == nullptr) {
        return std::nullopt;
    }
    DecodedFiles files;
    files.paths = parse_uri_list(*list);
    if (files.paths.empty()) {
        return std::nullopt;
    }
    const auto* kde = find(kKdeCut);
    files.cut = kde != nullptr && !kde->empty() && (*kde)[0] == '1';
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
