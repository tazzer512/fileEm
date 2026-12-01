#pragma once
// Moving items to the desktop's Trash / Recycle Bin (port of fs/Trash). The real implementation is
// a Backend; tests and the BDD driver install a fake one, so the real Trash is never touched.

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fileem::ops::trash {

class Backend {
public:
    virtual ~Backend() = default;

    /// Whether this system has a Trash at all.
    virtual bool supported() const = 0;
    /// Trashes several items with a single call where the platform allows it. False when nothing, or
    /// not everything, was trashed: callers then retry the remaining items with move_one to get
    /// an error message per item. Never throws.
    virtual bool move_all(const std::vector<std::filesystem::path>& paths) = 0;
    /// Trashes one item; throws IoError with the reason.
    virtual void move_one(const std::filesystem::path& p) = 0;
};

/// Linux: `gio trash` (an argument list, never a shell) with the freedesktop home trash as the
/// fallback; Windows: IFileOperation with recycle-bin flags; macOS: NSFileManager trashItemAtURL.
std::shared_ptr<Backend> system_backend();

/// Minimal freedesktop.org trash of the home volume (the fallback when gio is not installed).
/// `data_home` is $XDG_DATA_HOME or ~/.local/share. Throws IoError.
void freedesktop_trash(const std::filesystem::path& p, const std::filesystem::path& data_home);

/// `Path=` value of a .trashinfo file: the absolute path, percent-encoded like a file URI path.
std::string encode_trash_path(const std::filesystem::path& absolute);

}  // namespace fileem::ops::trash
