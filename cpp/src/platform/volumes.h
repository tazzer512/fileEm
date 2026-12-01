#pragma once
// Drives / mount points with their free space, kept up to date by polling, and ejecting them (port of
// fs/Volumes). The OS-specific parts (mount table, sysfs, drive letters) are small functions at the
// bottom of this header; everything that can be decided from text (mount table parsing, eject
// commands, error wording) is a pure function, tested on every OS.

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/dispatcher.h"
#include "core/jobs.h"
#include "platform/process.h"

namespace fileem::platform {

enum class VolumeKind { System, Local, Removable, Network };

struct Volume {
    std::filesystem::path root;
    std::string label;
    VolumeKind kind = VolumeKind::Local;
    std::int64_t free = -1;  // -1: unknown
    std::int64_t total = -1;
    /// A drive the user plugs in and removes (USB stick, SD card, external disk).
    bool ejectable = false;

    Volume() = default;
    /// `ejectable` follows the kind: only Removable drives are.
    Volume(std::filesystem::path root_, std::string label_, VolumeKind kind_, std::int64_t free_, std::int64_t total_)
        : root(std::move(root_)),
          label(std::move(label_)),
          kind(kind_),
          free(free_),
          total(total_),
          ejectable(kind_ == VolumeKind::Removable) {}
    Volume(std::filesystem::path root_, std::string label_, VolumeKind kind_, std::int64_t free_, std::int64_t total_,
           bool ejectable_)
        : root(std::move(root_)),
          label(std::move(label_)),
          kind(kind_),
          free(free_),
          total(total_),
          ejectable(ejectable_) {}
    bool operator==(const Volume&) const = default;
};

namespace volumes {

/// What a volume's size lookup finds. `removable`: Windows reports a removable or optical drive.
struct StoreInfo {
    std::string name;
    std::int64_t free = -1;
    std::int64_t total = -1;
    bool removable = false;
};

/// Asks for the name and space of a volume with a timeout. A dead network mount can block those
/// calls for minutes: the poll gives up after `timeout` so the other volumes keep updating, and the
/// next poll waits on the same lookup again (a hung mount has one stuck lookup, never one per poll).
class StoreLookup {
public:
    using Fn = std::function<StoreInfo(const std::filesystem::path&)>;
    static constexpr std::chrono::milliseconds kDefaultTimeout{1500};

    /// `fn` runs on a thread of its own (it may throw: the volume's space is then unknown).
    /// nullptr: the real lookup.
    explicit StoreLookup(Fn fn = nullptr, std::chrono::milliseconds timeout = kDefaultTimeout);
    ~StoreLookup();
    StoreLookup(const StoreLookup&) = delete;
    StoreLookup& operator=(const StoreLookup&) = delete;

    /// The volume's info, or nullopt when unknown or still being looked up.
    std::optional<StoreInfo> info(const std::filesystem::path& root);
    /// Lookups started so far / running right now (tests).
    std::size_t started() const;
    std::size_t running() const;

private:
    struct Lookup;
    struct Shared;
    std::shared_ptr<Shared> shared_;
    std::chrono::milliseconds timeout_;
};

/// The volumes of this machine: the system volume first, then the others in mount order.
std::vector<Volume> list();
std::vector<Volume> list(StoreLookup& lookup);

/// Windows: the kind of the drive `letter` ("C:"): the system drive, else removable (removable and
/// optical drives) or local.
VolumeKind windows_kind(const std::string& letter, bool removable);
/// Windows: "Local Disk (D:)" or "Backup (E:)"; "Drive (D:)" when nothing is known about the drive.
std::string windows_label(const std::string& letter, const std::optional<StoreInfo>& info);

/// The drive section's name in the tree: "This PC" on Windows, "Computer" elsewhere.
std::string section_title(bool windows);

// ---- Linux mount table ----

/// A mount of the table that the volume list shows.
struct MountInfo {
    std::string mount_point;
    VolumeKind kind = VolumeKind::Local;
    bool ejectable = false;
};

/// The volumes of a /proc/self/mounts text: "/" first (the system volume), then network mounts and
/// block devices that are not loop, zram or system folders. `is_hotplug(device)` says whether a block
/// device sits on a bus for pluggable drives. A mount point listed twice counts once.
std::vector<MountInfo> linux_mounts(const std::vector<std::string>& mount_lines,
                                    const std::function<bool(const std::string&)>& is_hotplug);

/// Whether a /sys/class/block/... path is on a USB, SD/MMC or memory stick bus.
bool sys_path_is_hotplug(const std::string& sys_path);

/// The octal escapes of a mount table field ("MY\040STICK" -> "MY STICK").
std::string unescape_mount_field(const std::string& s);

/// The device mounted at `root`, from mount table lines, or nullopt. The last mount on a path is the
/// visible one.
std::optional<std::string> device_for(const std::vector<std::string>& mount_lines, const std::filesystem::path& root);

/// Mount points whose device is on the same disk as `root`'s device, `root` first. `disk_of` maps a
/// device to its whole disk ("/dev/sdc1" -> "/dev/sdc"), nullopt when unknown.
std::vector<std::filesystem::path> same_drive_mounts(
    const std::vector<std::string>& mount_lines, const std::filesystem::path& root,
    const std::function<std::optional<std::string>(const std::string&)>& disk_of);

/// The mount points that go away when the drive holding `root` is ejected (reads the mount table
/// and sysfs: call it off the UI thread). Just `root` where that cannot be known.
std::vector<std::filesystem::path> same_drive(const std::filesystem::path& root);

// ---- macOS ----

/// An entry of /Volumes: its name, whether it is the boot volume (resolves to "/") and its file
/// system type (statfs's f_fstypename).
struct MacVolumeEntry {
    std::string name;
    bool boot = false;
    std::string fs_type;
};

/// macOS's volume list (Java's Volumes.mac()): "/" first, named after the boot volume's entry
/// ("Macintosh HD" when none is found), then the other /Volumes entries by name, network types as
/// network drives and the rest as removable (ejectable). Dot names are skipped. Sizes from `info`.
std::vector<Volume> mac_volumes(std::vector<MacVolumeEntry> entries,
                                const std::function<std::optional<StoreInfo>(const std::filesystem::path&)>& info);

// ---- eject ----

/// The commands that eject a drive on Linux, in order: udisks (unmount each of its `devices`, then
/// power off the `disk`), else GIO's eject (which removes the whole drive), else a plain unmount of
/// `root`. Empty when none of these tools is installed.
std::vector<std::vector<std::string>> linux_eject_commands(const std::filesystem::path& root,
                                                           const std::vector<std::string>& devices,
                                                           const std::string& disk,
                                                           const std::function<bool(const std::string&)>& installed);

/// The commands that eject the drive holding `root` on macOS: `diskutil eject <root>`.
std::vector<std::vector<std::string>> mac_eject_commands(const std::filesystem::path& root);

/// Turns a tool's error output into a message for people (busy drives are the common case).
std::string eject_error(const std::string& output);

/// Thrown by an Ejector with the explanation to show.
class EjectError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// Safely removes a drive. Behind an interface so tests never eject for real.
class Ejector {
public:
    virtual ~Ejector() = default;
    /// Unmounts every one of `roots` (from same_drive; the first is the one asked for) and, where
    /// the system can, powers the drive off. Blocks until done: call it off the UI thread. Throws
    /// EjectError with the system's explanation when the drive is busy or cannot be ejected.
    virtual void eject(const std::vector<std::filesystem::path>& roots) = 0;
};

/// The real ejector: udisksctl / gio / umount on Linux, the Explorer verb on Windows. Runs its
/// commands through `launcher` (a fake in tests).
std::unique_ptr<Ejector> make_system_ejector(Launcher& launcher = system_launcher());

/// The Linux ejector with every outside fact injected (the tests' version of make_system_ejector).
struct LinuxEjectorEnvironment {
    std::function<std::vector<std::string>()> mount_lines;
    std::function<std::optional<std::string>(const std::string&)> disk_of;
    std::function<bool(const std::string&)> installed;
};
std::unique_ptr<Ejector> make_linux_ejector(Launcher& launcher, LinuxEjectorEnvironment environment,
                                            std::chrono::milliseconds command_timeout = std::chrono::minutes(2));

/// The macOS ejector (diskutil), commands through `launcher`.
std::unique_ptr<Ejector> make_mac_ejector(Launcher& launcher,
                                          std::chrono::milliseconds command_timeout = std::chrono::minutes(2));

/// Runs eject commands in order; a failing step throws EjectError, except a failed power-off (the
/// drive is unmounted by then, so the data is safe).
void run_eject_steps(Launcher& launcher, const std::vector<std::vector<std::string>>& steps,
                     std::chrono::milliseconds timeout);

/// Polls the volume list: first at once, then every `interval` and whenever poll_now() asks, on a
/// job of `jobs`. Changes arrive on the UI thread through the jobs' dispatcher. Destroy it on the
/// UI thread before `jobs`.
class VolumeMonitor {
public:
    using Lister = std::function<std::vector<Volume>()>;
    using ChangeCallback = std::function<void(const std::vector<Volume>&)>;
    static constexpr std::chrono::milliseconds kInterval{5000};

    /// `lister` nullptr: volumes::list().
    VolumeMonitor(Jobs& jobs, Lister lister = nullptr,
                  std::chrono::milliseconds interval = kInterval);
    ~VolumeMonitor();
    VolumeMonitor(const VolumeMonitor&) = delete;
    VolumeMonitor& operator=(const VolumeMonitor&) = delete;

    /// Starts polling (a second call does nothing). `on_change` runs on the UI thread whenever the
    /// list differs from the previous one (the first poll always reports).
    void start(ChangeCallback on_change);
    /// The latest list (UI thread). Empty until the first poll arrived.
    const std::vector<Volume>& current() const { return current_; }
    /// Polls now instead of at the next interval (after an eject).
    void poll_now();
    /// Polls finished so far (tests).
    std::size_t polls() const;

private:
    struct Shared;
    Jobs& jobs_;
    Lister lister_;
    std::chrono::milliseconds interval_;
    std::shared_ptr<Shared> shared_;
    JobHandle job_;
    ChangeCallback on_change_;
    std::vector<Volume> current_;
    bool started_ = false;
    bool reported_ = false;
};

}  // namespace volumes

}  // namespace fileem::platform
