#pragma once
// Which archives Extract handles, told by their extension (C++ only for 7z and RAR): ZIP through minizip-ng, 7z and
// RAR (4 and 5) through libarchive. A RAR archive split into volumes is extracted from its first volume on, whichever
// volume was picked: "name.part1.rar", "name.part2.rar", ... (or "part01"), and the old naming "name.rar",
// "name.r00", "name.r01", ... "name.r99", "name.s00", ... (WinRAR's -vn and RAR 2 to 4).

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fileem::ops::archive_formats {

enum class Format { None, Zip, SevenZip, Rar };

/// By extension, case ignored: .zip, .7z, .rar, and .r00 … .r99 (old-style RAR volumes).
Format of(const std::filesystem::path& p);
/// Whether Extract handles `p`.
inline bool extractable(const std::filesystem::path& p) {
    return of(p) != Format::None;
}

/// The most volumes one RAR archive is read from.
inline constexpr int MAX_VOLUMES = 999;

/// The files to read for `p`, in order: for a RAR volume "name.partN.rar" the volumes from part 1 up to the first one
/// that `exists` doesn't find (the digits keep their width: part01, part02, ...); for an old-style set ("name.rar" with
/// a "name.r00" next to it, or a "name.rNN") "name.rar", then "name.r00" … "name.r99", "name.s00", ... up to the first
/// missing one (the letters' case follows the picked file's); else `p` alone.
std::vector<std::filesystem::path> volumes(const std::filesystem::path& p,
                                           const std::function<bool(const std::filesystem::path&)>& exists);

/// The name of the folder an archive is extracted into: its name without the extension, and without ".partN" for a
/// RAR volume ("photos.part2.rar" -> "photos", "photos.r03" -> "photos").
std::string base_name(const std::filesystem::path& p);

}  // namespace fileem::ops::archive_formats
