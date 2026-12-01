// macOS: the entries of /Volumes (Java's Volumes.mac()), statfs for file system types, statvfs for
// space, diskutil to eject.
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/statvfs.h>

#include "core/fs_util.h"
#include "platform/volumes_internal.h"

namespace fileem::platform::volumes {

namespace fs = std::filesystem;

StoreInfo system_store_info(const fs::path& root) {
    struct statvfs sv {};
    if (::statvfs(root.c_str(), &sv) != 0) {
        throw std::runtime_error("statvfs failed");
    }
    StoreInfo info;
    info.free = static_cast<std::int64_t>(sv.f_bavail) * static_cast<std::int64_t>(sv.f_frsize);
    info.total = static_cast<std::int64_t>(sv.f_blocks) * static_cast<std::int64_t>(sv.f_frsize);
    return info;
}

std::vector<Volume> list_system(StoreLookup& lookup) {
    std::vector<MacVolumeEntry> entries;
    std::error_code ec;
    const fs::path volumes("/Volumes");
    for (fs::directory_iterator it(volumes, ec), end; !ec && it != end; it.increment(ec)) {
        MacVolumeEntry e;
        e.name = fs_util::display_name(it->path());
        std::error_code real_ec;
        const fs::path real = fs::canonical(it->path(), real_ec);
        if (real_ec) {
            continue;  // a stale mount point: Java skips what it can't resolve
        }
        e.boot = real == fs::path("/");
        if (!e.boot) {
            struct statfs sf {};
            if (::statfs(it->path().c_str(), &sf) == 0) {
                e.fs_type = sf.f_fstypename;
            }
        }
        entries.push_back(std::move(e));
    }
    return mac_volumes(std::move(entries), [&lookup](const fs::path& root) { return lookup.info(root); });
}

std::vector<fs::path> same_drive(const fs::path& root) {
    return {root};  // diskutil eject takes the whole disk with it
}

std::unique_ptr<Ejector> make_system_ejector(Launcher& launcher) {
    return make_mac_ejector(launcher);
}

}  // namespace fileem::platform::volumes
