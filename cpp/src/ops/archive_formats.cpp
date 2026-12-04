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

/// An old-style RAR volume "name.r00" … "name.r99": the name before the dot and the volume's place after "name.rar".
/// The set goes on with .s00, .t00 ... (WinRAR), but those count only as part of a set found from its "name.rar":
/// alone, .z01 is a split ZIP's volume and .s19 a Motorola S-record file.
struct OldVolume {
    std::string stem;
    bool upper = false;  // ".R00": the set is written in capitals
};

std::optional<OldVolume> old_volume(const std::string& name) {
    if (name.size() < 5 || name[name.size() - 4] != '.') {
        return std::nullopt;
    }
    const char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(name[name.size() - 3])));
    const char d1 = name[name.size() - 2];
    const char d2 = name[name.size() - 1];
    if (letter != 'r' || std::isdigit(static_cast<unsigned char>(d1)) == 0 ||
        std::isdigit(static_cast<unsigned char>(d2)) == 0) {
        return std::nullopt;
    }
    const bool upper = std::isupper(static_cast<unsigned char>(name[name.size() - 3])) != 0;
    return OldVolume{name.substr(0, name.size() - 4), upper};
}

/// The old-style volume name after "stem.rar" at `index` (0 -> ".r00", 100 -> ".s00").
std::string old_volume_name(const std::string& stem, int index, bool upper) {
    const char letter = static_cast<char>((upper ? 'R' : 'r') + index / 100);
    const int n = index % 100;
    return stem + "." + letter + static_cast<char>('0' + n / 10) + static_cast<char>('0' + n % 10);
}

/// The old-style set from its first file "stem.rar" (`rar` as written, ".rar" or ".RAR"): it, then .r00, .r01, ... up
/// to the first one `exists` doesn't find.
std::vector<fs::path> old_style_set(const fs::path& dir, const std::string& stem, const std::string& rar, bool upper,
                                    const std::function<bool(const fs::path&)>& exists) {
    std::vector<fs::path> out{dir / fs_util::from_utf8(stem + rar)};
    for (int i = 0; i + 1 < MAX_VOLUMES && i < 900; ++i) {
        const fs::path next = dir / fs_util::from_utf8(old_volume_name(stem, i, upper));
        if (!exists(next)) {
            break;
        }
        out.push_back(next);
    }
    return out;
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
    if (ends_with(name, ".rar") || old_volume(name)) {
        return Format::Rar;
    }
    return Format::None;
}

std::vector<fs::path> volumes(const fs::path& p, const std::function<bool(const fs::path&)>& exists) {
    const std::string name = fs_util::to_utf8(p.filename());
    if (const auto old = old_volume(name)) {
        // a later volume: the set starts at "stem.rar" (its case follows the picked one's)
        const std::string rar = old->upper ? ".RAR" : ".rar";
        if (!exists(p.parent_path() / fs_util::from_utf8(old->stem + rar))) {
            return {p};  // no first volume: reading the picked one says what is wrong
        }
        return old_style_set(p.parent_path(), old->stem, rar, old->upper, exists);
    }
    const auto volume = rar_volume(name);
    if (!volume) {
        if (ends_with(lower(name), ".rar") && name.size() > 4) {
            // "stem.rar" with a "stem.r00" next to it is the first volume of an old-style set
            const std::string stem = name.substr(0, name.size() - 4);
            const bool upper = name.substr(name.size() - 3) == "RAR";
            if (exists(p.parent_path() / fs_util::from_utf8(old_volume_name(stem, 0, upper)))) {
                return old_style_set(p.parent_path(), stem, name.substr(name.size() - 4), upper, exists);
            }
        }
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
        if (const auto old = old_volume(name); old && !old->stem.empty()) {
            return old->stem;
        }
    }
    const auto dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        name = name.substr(0, dot);
    }
    return name;
}

}  // namespace fileem::ops::archive_formats
