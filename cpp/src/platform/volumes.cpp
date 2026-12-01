#include "platform/volumes.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <set>
#include <thread>

#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"
#include "platform/volumes_internal.h"

namespace fileem::platform::volumes {

namespace fs = std::filesystem;

// ---- StoreLookup ----

struct StoreLookup::Lookup {
    std::mutex mutex;
    std::condition_variable done_cv;
    bool done = false;
    std::optional<StoreInfo> result;
};

struct StoreLookup::Shared {
    Fn fn;
    std::mutex mutex;
    std::map<fs::path, std::shared_ptr<Lookup>> lookups;
    std::atomic<std::size_t> started{0};
    std::atomic<std::size_t> running{0};
};

StoreLookup::StoreLookup(Fn fn, std::chrono::milliseconds timeout)
    : shared_(std::make_shared<Shared>()), timeout_(timeout) {
    shared_->fn = fn ? std::move(fn) : Fn(system_store_info);
}

StoreLookup::~StoreLookup() = default;  // a stuck lookup keeps its thread and state (shared_ptr), nothing else

std::optional<StoreInfo> StoreLookup::info(const fs::path& root) {
    std::shared_ptr<Lookup> lookup;
    {
        const std::lock_guard lock(shared_->mutex);
        auto& slot = shared_->lookups[root];
        if (!slot) {
            slot = std::make_shared<Lookup>();
            ++shared_->started;
            ++shared_->running;
            // One thread per stuck volume at most: a later poll finds this slot and waits on it again.
            std::thread([shared = shared_, lookup = slot, root] {
                std::optional<StoreInfo> result;
                try {
                    result = shared->fn(root);
                } catch (...) {
                    // unknown space
                }
                {
                    const std::lock_guard guard(lookup->mutex);
                    lookup->result = std::move(result);
                    lookup->done = true;
                }
                lookup->done_cv.notify_all();
                --shared->running;
            }).detach();
        }
        lookup = slot;
    }
    std::unique_lock lock(lookup->mutex);
    if (!lookup->done_cv.wait_for(lock, timeout_, [&] { return lookup->done; })) {
        return std::nullopt;  // still hanging: the next poll waits on the same lookup
    }
    auto result = lookup->result;
    lock.unlock();
    const std::lock_guard guard(shared_->mutex);
    const auto it = shared_->lookups.find(root);
    if (it != shared_->lookups.end() && it->second == lookup) {
        shared_->lookups.erase(it);
    }
    return result;
}

std::size_t StoreLookup::started() const {
    return shared_->started.load();
}

std::size_t StoreLookup::running() const {
    return shared_->running.load();
}

// ---- listing ----

std::vector<Volume> list(StoreLookup& lookup) {
    try {
        return list_system(lookup);
    } catch (...) {
        std::vector<Volume> out;
        const fs::path root = os::is_windows() ? fs::path("C:\\") : fs::path("/");
        out.emplace_back(root, os::is_windows() ? "Local Disk (C:)" : "File System", VolumeKind::System, -1, -1);
        return out;
    }
}

std::vector<Volume> list() {
    static StoreLookup lookup;
    return list(lookup);
}

std::string section_title(bool windows) {
    return windows ? "This PC" : "Computer";
}

VolumeKind windows_kind(const std::string& letter, bool removable) {
    if (text::to_lower(letter) == "c:") {
        return VolumeKind::System;
    }
    return removable ? VolumeKind::Removable : VolumeKind::Local;
}

std::string windows_label(const std::string& letter, const std::optional<StoreInfo>& info) {
    if (!info) {
        return "Drive (" + letter + ")";
    }
    return (text::is_blank(info->name) ? std::string("Local Disk") : info->name) + " (" + letter + ")";
}

// ---- mount table ----

namespace {

const std::set<std::string>& network_types() {
    static const std::set<std::string> types = {"nfs",    "nfs4",  "cifs",       "smb3",  "smbfs",      "afpfs",
                                                "webdav", "davfs", "fuse.sshfs", "sshfs", "fuse.rclone"};
    return types;
}

std::vector<std::string> split_spaces(const std::string& line) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= line.size()) {
        auto end = line.find(' ', start);
        if (end == std::string::npos) {
            end = line.size();
        }
        out.push_back(line.substr(start, end - start));
        start = end + 1;
    }
    return out;
}

bool starts_with(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

bool ignored_mount(const std::string& mp) {
    return starts_with(mp, "/boot") || starts_with(mp, "/efi") || starts_with(mp, "/snap") ||
           starts_with(mp, "/var/") || starts_with(mp, "/sys") || starts_with(mp, "/proc") || starts_with(mp, "/dev") ||
           starts_with(mp, "/tmp") || (starts_with(mp, "/run/") && !starts_with(mp, "/run/media/")) ||
           starts_with(mp, "/usr");
}

}  // namespace

std::string unescape_mount_field(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 3 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7' && s[i + 2] >= '0' &&
            s[i + 2] <= '7' && s[i + 3] >= '0' && s[i + 3] <= '7') {
            out.push_back(static_cast<char>(((s[i + 1] - '0') << 6) | ((s[i + 2] - '0') << 3) | (s[i + 3] - '0')));
            i += 3;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

bool sys_path_is_hotplug(const std::string& sys_path) {
    return sys_path.find("/usb") != std::string::npos || sys_path.find("/mmc") != std::string::npos ||
           sys_path.find("/memstick") != std::string::npos;
}

std::vector<MountInfo> linux_mounts(const std::vector<std::string>& mount_lines,
                                    const std::function<bool(const std::string&)>& is_hotplug) {
    std::vector<MountInfo> out;
    std::set<std::string> seen;
    out.push_back({"/", VolumeKind::System, false});
    seen.insert("/");
    for (const auto& line : mount_lines) {
        const auto f = split_spaces(line);
        if (f.size() < 3) {
            continue;
        }
        const std::string& dev = f[0];
        const std::string mp = unescape_mount_field(f[1]);
        const std::string& type = f[2];
        const bool network = network_types().count(type) != 0;
        const bool block =
            starts_with(dev, "/dev/") && !starts_with(dev, "/dev/loop") && !starts_with(dev, "/dev/zram");
        if ((!network && !block) || mp == "/" || ignored_mount(mp)) {
            continue;
        }
        const bool hotplug = block && is_hotplug(dev);
        const bool media = starts_with(mp, "/media/") || starts_with(mp, "/run/media/");
        const VolumeKind kind = network                                          ? VolumeKind::Network
                                : (hotplug || media || starts_with(mp, "/mnt/")) ? VolumeKind::Removable
                                                                                 : VolumeKind::Local;
        // what the desktop mounts for plugged-in drives, or a drive on a hot-pluggable bus; not
        // internal disks mounted below /mnt
        const bool ejectable = block && (hotplug || media);
        if (seen.insert(mp).second) {
            out.push_back({mp, kind, ejectable});
        }
    }
    return out;
}

std::optional<std::string> device_for(const std::vector<std::string>& mount_lines, const fs::path& root) {
    std::optional<std::string> device;
    for (const auto& line : mount_lines) {
        const auto f = split_spaces(line);
        if (f.size() >= 2 && fs_util::from_utf8(unescape_mount_field(f[1])) == root) {
            device = unescape_mount_field(f[0]);  // the last mount on a path is the visible one
        }
    }
    return device;
}

std::vector<fs::path> same_drive_mounts(const std::vector<std::string>& mount_lines, const fs::path& root,
                                        const std::function<std::optional<std::string>(const std::string&)>& disk_of) {
    std::vector<fs::path> out{root};
    const auto device = device_for(mount_lines, root);
    const auto disk = device ? disk_of(*device) : std::nullopt;
    if (!disk) {
        return out;
    }
    for (const auto& line : mount_lines) {
        const auto f = split_spaces(line);
        if (f.size() < 2 || !starts_with(f[0], "/dev/")) {
            continue;
        }
        const fs::path mp = fs_util::from_utf8(unescape_mount_field(f[1]));
        const std::string dev = unescape_mount_field(f[0]);
        if (std::find(out.begin(), out.end(), mp) == out.end() && disk_of(dev) == disk &&
            device_for(mount_lines, mp) == dev) {
            out.push_back(mp);
        }
    }
    return out;
}

// ---- macOS ----

std::vector<Volume> mac_volumes(std::vector<MacVolumeEntry> entries,
                                const std::function<std::optional<StoreInfo>(const fs::path&)>& info) {
    std::sort(entries.begin(), entries.end(),
              [](const MacVolumeEntry& a, const MacVolumeEntry& b) { return a.name < b.name; });
    std::string boot_name = "Macintosh HD";
    std::vector<Volume> others;
    for (const auto& e : entries) {
        if (e.name.empty() || e.name[0] == '.') {
            continue;
        }
        if (e.boot) {
            boot_name = e.name;  // /Volumes/Macintosh HD -> /: shown once, as the system volume
            continue;
        }
        const VolumeKind kind = network_types().count(e.fs_type) != 0 ? VolumeKind::Network : VolumeKind::Removable;
        const fs::path root = fs::path("/Volumes") / fs_util::from_utf8(e.name);
        const auto i = info(root);
        others.emplace_back(root, e.name, kind, i ? i->free : -1, i ? i->total : -1);
    }
    std::vector<Volume> out;
    const auto i = info(fs::path("/"));
    out.emplace_back(fs::path("/"), boot_name, VolumeKind::System, i ? i->free : -1, i ? i->total : -1);
    out.insert(out.end(), others.begin(), others.end());
    return out;
}

// ---- eject ----

std::vector<std::vector<std::string>> linux_eject_commands(const fs::path& root,
                                                           const std::vector<std::string>& devices,
                                                           const std::string& disk,
                                                           const std::function<bool(const std::string&)>& installed) {
    const bool all_devices = !devices.empty() && std::all_of(devices.begin(), devices.end(), [](const std::string& d) {
        return starts_with(d, "/dev/");
    });
    if (all_devices && installed("udisksctl")) {
        std::vector<std::vector<std::string>> steps;
        for (const auto& d : devices) {
            steps.push_back({"udisksctl", "unmount", "--no-user-interaction", "-b", d});
        }
        steps.push_back({"udisksctl", "power-off", "--no-user-interaction", "-b", disk.empty() ? devices[0] : disk});
        return steps;
    }
    const std::string path = fs_util::to_utf8(root);
    if (installed("gio")) {
        return {{"gio", "mount", "--eject", path}};
    }
    if (installed("umount")) {
        return {{"umount", path}};
    }
    return {};
}

std::string eject_error(const std::string& output) {
    const std::string stripped = text::strip(output);
    const std::string lower = text::to_lower(stripped);
    const auto has = [&](const char* needle) { return lower.find(needle) != std::string::npos; };
    if (has("busy") || has("in use")) {
        return "The drive is in use. Close any files, programs or terminals using it and try again.";
    }
    if (has("not authorized") || has("permission") || has("not permitted")) {
        return "You are not allowed to eject this drive.";
    }
    return stripped.empty() ? "The drive could not be ejected." : stripped;
}

namespace {

class LinuxEjector final : public Ejector {
public:
    LinuxEjector(Launcher& launcher, LinuxEjectorEnvironment environment, std::chrono::milliseconds timeout)
        : launcher_(launcher), env_(std::move(environment)), timeout_(timeout) {}

    void eject(const std::vector<fs::path>& roots) override {
        const fs::path root = roots.at(0);
        const auto mounts = env_.mount_lines();
        std::vector<std::string> devices;
        for (const auto& r : roots) {
            if (auto dev = device_for(mounts, r)) {
                devices.push_back(*dev);
            }
        }
        std::string disk;
        if (!devices.empty()) {
            disk = env_.disk_of(devices[0]).value_or("");
        }
        const auto steps = linux_eject_commands(root, devices, disk, env_.installed);
        if (steps.empty()) {
            throw EjectError("No tool to eject drives was found (udisksctl, gio or umount).");
        }
        run_eject_steps(launcher_, steps, timeout_);
    }

private:
    Launcher& launcher_;
    LinuxEjectorEnvironment env_;
    std::chrono::milliseconds timeout_;
};

/// macOS: diskutil ejects the whole disk the volume is on (Java's Volumes.eject).
class MacEjector final : public Ejector {
public:
    MacEjector(Launcher& launcher, std::chrono::milliseconds timeout) : launcher_(launcher), timeout_(timeout) {}

    void eject(const std::vector<fs::path>& roots) override {
        run_eject_steps(launcher_, mac_eject_commands(roots.at(0)), timeout_);
    }

private:
    Launcher& launcher_;
    std::chrono::milliseconds timeout_;
};

}  // namespace

void run_eject_steps(Launcher& launcher, const std::vector<std::vector<std::string>>& steps,
                     std::chrono::milliseconds timeout) {
    for (const auto& step : steps) {
        const auto result = launcher.run(step, timeout);
        std::string failure;
        if (!result.started) {
            failure = result.error;
        } else if (result.timed_out) {
            failure = "The drive did not respond.";
        } else if (result.exit_code != 0) {
            failure = eject_error(result.output);
        }
        if (failure.empty()) {
            continue;
        }
        if (std::find(step.begin(), step.end(), "power-off") == step.end()) {
            throw EjectError(failure);
        }
        // everything is unmounted, so the data is safe; the drive just stays powered
    }
}

std::vector<std::vector<std::string>> mac_eject_commands(const fs::path& root) {
    return {{"diskutil", "eject", fs_util::to_utf8(root)}};
}

std::unique_ptr<Ejector> make_mac_ejector(Launcher& launcher, std::chrono::milliseconds command_timeout) {
    return std::make_unique<MacEjector>(launcher, command_timeout);
}

std::unique_ptr<Ejector> make_linux_ejector(Launcher& launcher, LinuxEjectorEnvironment environment,
                                            std::chrono::milliseconds command_timeout) {
    return std::make_unique<LinuxEjector>(launcher, std::move(environment), command_timeout);
}

// ---- polling ----

struct VolumeMonitor::Shared {
    std::mutex mutex;
    std::condition_variable_any cv;
    bool requested = false;
    std::atomic<bool> alive{true};
    std::atomic<std::size_t> polls{0};
};

VolumeMonitor::VolumeMonitor(Jobs& jobs, Lister lister, std::chrono::milliseconds interval)
    : jobs_(jobs),
      lister_(lister ? std::move(lister) : Lister([] { return list(); })),
      interval_(interval),
      shared_(std::make_shared<Shared>()) {}

VolumeMonitor::~VolumeMonitor() {
    shared_->alive = false;  // posted results that arrive later are ignored (same thread as this)
    job_.cancel();
    job_.wait(std::chrono::seconds(10));
}

void VolumeMonitor::start(ChangeCallback on_change) {
    if (started_) {
        return;
    }
    started_ = true;
    on_change_ = std::move(on_change);
    job_ = jobs_.io(
        [shared = shared_, lister = lister_, interval = interval_, dispatcher = jobs_.dispatcher(),
         this](std::stop_token token) {
            while (!token.stop_requested()) {
                std::vector<Volume> list;
                try {
                    list = lister();
                } catch (...) {
                    // keep the old list until the next poll
                }
                ++shared->polls;
                if (token.stop_requested()) {
                    return;
                }
                dispatcher->post([shared, this, list = std::move(list)]() mutable {
                    if (!shared->alive || list.empty()) {
                        return;
                    }
                    if (!reported_ || list != current_) {
                        reported_ = true;
                        current_ = std::move(list);
                        if (on_change_) {
                            on_change_(current_);
                        }
                    }
                });
                std::unique_lock lock(shared->mutex);
                shared->cv.wait_for(lock, token, interval, [&] { return shared->requested; });
                shared->requested = false;
            }
        },
        [] {});
}

void VolumeMonitor::poll_now() {
    {
        const std::lock_guard lock(shared_->mutex);
        shared_->requested = true;
    }
    shared_->cv.notify_all();
}

std::size_t VolumeMonitor::polls() const {
    return shared_->polls.load();
}

}  // namespace fileem::platform::volumes
