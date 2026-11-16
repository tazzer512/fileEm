// Linux: the mount table (/proc/self/mounts), sysfs for drive buses and disks, statvfs for space.
#include <sys/statvfs.h>

#include <fstream>

#include "core/fs_util.h"
#include "core/os.h"
#include "platform/volumes_internal.h"

namespace fileem::platform::volumes {

namespace fs = std::filesystem;

namespace {

std::vector<std::string> read_mount_lines() {
    std::vector<std::string> lines;
    std::ifstream in("/proc/self/mounts");
    for (std::string line; std::getline(in, line);) {
        lines.push_back(std::move(line));
    }
    return lines;
}

/// /dev/disk/by-uuid/... links to /dev/sdb1: the block device's name, and its place in sysfs.
std::optional<fs::path> sys_block_path(const std::string& dev) {
    std::error_code ec;
    const fs::path real = fs::canonical(fs_util::from_utf8(dev), ec);
    if (ec) {
        return std::nullopt;
    }
    const fs::path sys = fs::canonical(fs::path("/sys/class/block") / real.filename(), ec);
    if (ec) {
        return std::nullopt;
    }
    return sys;
}

bool is_hotplug(const std::string& dev) {
    const auto sys = sys_block_path(dev);
    return sys && sys_path_is_hotplug(sys->string());
}

/// The whole-disk device of a partition ("/dev/sdc1" -> "/dev/sdc", "/dev/mmcblk0p1" -> "/dev/mmcblk0").
std::optional<std::string> disk_of(const std::string& dev) {
    const auto sys = sys_block_path(dev);
    if (!sys) {
        return std::nullopt;
    }
    std::error_code ec;
    const fs::path disk = fs::exists(*sys / "partition", ec) ? sys->parent_path() : *sys;
    return "/dev/" + disk.filename().string();
}

}  // namespace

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
    std::vector<Volume> out;
    for (const auto& mount : linux_mounts(read_mount_lines(), is_hotplug)) {
        const fs::path root = fs_util::from_utf8(mount.mount_point);
        const auto info = lookup.info(root);
        const std::string label = mount.mount_point == "/" ? "File System" : fs_util::display_name(root);
        out.emplace_back(root, label, mount.kind, info ? info->free : -1, info ? info->total : -1, mount.ejectable);
    }
    return out;
}

std::vector<fs::path> same_drive(const fs::path& root) {
    try {
        return same_drive_mounts(read_mount_lines(), root, disk_of);
    } catch (...) {
        return {root};
    }
}

std::unique_ptr<Ejector> make_system_ejector(Launcher& launcher) {
    LinuxEjectorEnvironment env;
    env.mount_lines = read_mount_lines;
    env.disk_of = disk_of;
    env.installed = [](const std::string& program) { return os::on_path(program); };
    return make_linux_ejector(launcher, std::move(env));
}

}  // namespace fileem::platform::volumes
