#include "ops/archive_formats.h"

#include <cctype>
#include <optional>

#include "core/fs_util.h"

namespace fileem::ops::archive_formats {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool ends_with(const std::string& s, const std::string& end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

/// "name.partN.rar": the name before ".part", N and the digits' width.
struct Volume {
    std::string stem;
    int number = 0;
    std::size_t width = 0;
};

std::optional<Volume> rar_volume(const std::string& name) {
    const std::string low = lower(name);
    if (!ends_with(low, ".rar")) {
        return std::nullopt;
    }
    const std::string without = name.substr(0, name.size() - 4);  // "name.part12"
    std::size_t digits = without.size();
    while (digits > 0 && std::isdigit(static_cast<unsigned char>(without[digits - 1])) != 0) {
        --digits;
    }
    const std::size_t width = without.size() - digits;
    if (width == 0 || width > 4 || digits < 5 || lower(without.substr(digits - 5, 5)) != ".part") {
        return std::nullopt;
    }
    return Volume{without.substr(0, digits - 5), std::stoi(without.substr(digits)), width};
}

}  // namespace

Format of(const fs::path& p) {
    const std::string name = lower(fs_util::display_name(p));
    if (ends_with(name, ".zip")) {
        return Format::Zip;
    }
    if (ends_with(name, ".7z")) {
        return Format::SevenZip;
    }
    if (ends_with(name, ".rar")) {
        return Format::Rar;
    }
    return Format::None;
}

std::vector<fs::path> volumes(const fs::path& p, const std::function<bool(const fs::path&)>& exists) {
    const std::string name = fs_util::to_utf8(p.filename());
    const auto volume = rar_volume(name);
    if (!volume) {
        return {p};
    }
    const std::string extension = name.substr(name.size() - 4);  // ".rar" as written
    const std::string part = name.substr(volume->stem.size(), 5);  // ".part" as written
    std::vector<fs::path> out;
    for (int n = 1; n <= MAX_VOLUMES; ++n) {
        std::string digits = std::to_string(n);
        if (digits.size() < volume->width) {
            digits.insert(0, volume->width - digits.size(), '0');
        }
        const fs::path candidate = p.parent_path() / fs_util::from_utf8(volume->stem + part + digits + extension);
        if (!exists(candidate)) {
            break;
        }
        out.push_back(candidate);
    }
    if (out.empty()) {
        return {p};  // no part 1: reading the picked one says what is wrong
    }
    return out;
}

std::string base_name(const fs::path& p) {
    std::string name = fs_util::display_name(p);
    if (of(p) == Format::Rar) {
        if (const auto volume = rar_volume(name); volume && !volume->stem.empty()) {
            return volume->stem;
        }
    }
    const auto dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        name = name.substr(0, dot);
    }
    return name;
}

}  // namespace fileem::ops::archive_formats
