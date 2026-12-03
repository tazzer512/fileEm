#pragma once
// Which archives Extract handles, told by their extension (C++ only for 7z and RAR): ZIP through minizip-ng, 7z and
// RAR (4 and 5) through libarchive. A RAR archive split into volumes ("name.part1.rar", "name.part2.rar", ... or
// "name.part01.rar") is extracted from its first volume on, whichever volume was picked.

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fileem::ops::archive_formats {

enum class Format { None, Zip, SevenZip, Rar };

/// By extension, case ignored: .zip, .7z, .rar.
Format of(const std::filesystem::path& p);
/// Whether Extract handles `p`.
inline bool extractable(const std::filesystem::path& p) {
    return of(p) != Format::None;
}

/// The most volumes one RAR archive is read from.
inline constexpr int MAX_VOLUMES = 999;

/// The files to read for `p`, in order: for a RAR volume "name.partN.rar" the volumes from part 1 up to the first one
/// that `exists` doesn't find (the digits keep their width: part01, part02, ...); else `p` alone.
std::vector<std::filesystem::path> volumes(const std::filesystem::path& p,
                                           const std::function<bool(const std::filesystem::path&)>& exists);

/// The name of the folder an archive is extracted into: its name without the extension, and without ".partN" for a
/// RAR volume ("photos.part2.rar" -> "photos").
std::string base_name(const std::filesystem::path& p);

}  // namespace fileem::ops::archive_formats
