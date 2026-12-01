// Port of VolumesTest, plus the poller, the size lookup with its timeout and the ejector.
#include "platform/volumes.h"

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <condition_variable>
#include <mutex>
#include <regex>
#include <set>
#include <thread>

#include "core/dispatcher.h"
#include "core/jobs.h"
#include "core/os.h"
#include "core/text.h"
#include "temp_dir.h"

using namespace fileem;
using namespace fileem::platform;
using namespace fileem::platform::volumes;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

std::function<bool(const std::string&)> installed(std::set<std::string> s) {
    return [s = std::move(s)](const std::string& p) { return s.count(p) != 0; };
}

std::optional<std::string> strip_digits(const std::string& d) {
    return std::regex_replace(d, std::regex("p?[0-9]+$"), "");
}

class Gate {
public:
    void wait() {
        std::unique_lock lock(m_);
        cv_.wait(lock, [this] { return open_; });
    }
    void open() {
        {
            const std::lock_guard lock(m_);
            open_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    bool open_ = false;
};

class FakeLauncher final : public Launcher {
public:
    std::vector<std::vector<std::string>> commands;
    std::map<std::string, ProcessResult> results;  // by the second word ("unmount", "power-off" ...)
    std::string start(const std::vector<std::string>&, const fs::path&) override { return {}; }
    std::string open_file(const fs::path&) override { return {}; }
    ProcessResult run(const std::vector<std::string>& argv, std::chrono::milliseconds) override {
        commands.push_back(argv);
        const auto it = results.find(argv.size() > 1 ? argv[1] : argv[0]);
        if (it != results.end()) {
            return it->second;
        }
        return ProcessResult{true, false, 0, "", ""};
    }
};

}  // namespace

TEST_CASE("listsAtLeastTheSystemVolumeWithUniqueExistingRoots", "[platform][volumes]") {
    const auto vols = list();
    REQUIRE(!vols.empty());
    std::set<fs::path> roots;
    for (const auto& v : vols) {
        roots.insert(v.root);
        CHECK(!fileem::text::is_blank(v.label));
        CHECK(v.root.is_absolute());
    }
    CHECK(roots.size() == vols.size());
    if (!os::is_windows()) {
        CHECK(vols[0].root == fs::path("/"));
        CHECK(fs::is_directory(vols[0].root));
        CHECK(vols[0].total > 0);
    }
}

TEST_CASE("linuxEjectUnmountsEveryPartitionThenPowersOffTheDisk", "[platform][volumes]") {
    const fs::path root = "/media/me/STICK";
    const std::vector<std::string> devs{"/dev/sdb1", "/dev/sdb2"};
    using Cmds = std::vector<std::vector<std::string>>;
    CHECK(linux_eject_commands(root, devs, "/dev/sdb", installed({"udisksctl", "gio", "umount"})) ==
          Cmds{{"udisksctl", "unmount", "--no-user-interaction", "-b", "/dev/sdb1"},
               {"udisksctl", "unmount", "--no-user-interaction", "-b", "/dev/sdb2"},
               {"udisksctl", "power-off", "--no-user-interaction", "-b", "/dev/sdb"}});
    CHECK(linux_eject_commands(root, devs, "/dev/sdb", installed({"gio", "umount"})) ==
          Cmds{{"gio", "mount", "--eject", root.string()}});
    CHECK(linux_eject_commands(root, {}, "", installed({"udisksctl", "gio"})) ==
          Cmds{{"gio", "mount", "--eject", root.string()}});  // no device: gio
    CHECK(linux_eject_commands(root, devs, "/dev/sdb", installed({"umount"})) == Cmds{{"umount", root.string()}});
    CHECK(linux_eject_commands(root, devs, "/dev/sdb", installed({})).empty());
}

TEST_CASE("macVolumesNameTheSystemVolumeAfterTheBootEntryAndListTheOthersByName", "[platform][volumes]") {
    // Java's Volumes.mac(): /Volumes' entries, the one that is "/" names the system volume
    std::vector<fs::path> asked;
    const auto info = [&](const fs::path& root) -> std::optional<StoreInfo> {
        asked.push_back(root);
        StoreInfo i;
        i.free = 1;
        i.total = 2;
        return i;
    };
    const auto vols = mac_volumes({{"STICK", false, "msdos"},
                                   {"Macintosh HD", true, "apfs"},
                                   {".timemachine", false, "apfs"},
                                   {"Share", false, "smbfs"}},
                                  info);
    REQUIRE(vols.size() == 3);
    CHECK(vols[0].root == fs::path("/"));
    CHECK(vols[0].label == "Macintosh HD");
    CHECK(vols[0].kind == VolumeKind::System);
    CHECK(!vols[0].ejectable);
    CHECK(vols[1].root == fs::path("/Volumes/STICK"));
    CHECK(vols[1].kind == VolumeKind::Removable);
    CHECK(vols[1].ejectable);
    CHECK(vols[1].total == 2);
    CHECK(vols[2].root == fs::path("/Volumes/Share"));
    CHECK(vols[2].kind == VolumeKind::Network);
    CHECK(std::find(asked.begin(), asked.end(), fs::path("/Volumes/.timemachine")) == asked.end());
    // no boot entry (no /Volumes): the root alone, with macOS's default name
    const auto bare = mac_volumes({}, [](const fs::path&) { return std::optional<StoreInfo>(); });
    REQUIRE(bare.size() == 1);
    CHECK(bare[0].label == "Macintosh HD");
    CHECK(bare[0].free == -1);
}

TEST_CASE("macEjectAsksDiskutilForTheWholeDisk", "[platform][volumes]") {
    using Cmds = std::vector<std::vector<std::string>>;
    CHECK(mac_eject_commands("/Volumes/MY STICK") == Cmds{{"diskutil", "eject", "/Volumes/MY STICK"}});
}

TEST_CASE("sameDriveFindsTheOtherMountedPartitionsOfTheDisk", "[platform][volumes]") {
    const std::vector<std::string> mounts{"/dev/nvme0n1p2 / ext4 rw 0 0", "/dev/sdc1 /media/me/photos exfat rw 0 0",
                                          "/dev/sdd1 /media/me/other exfat rw 0 0",
                                          "/dev/sdc2 /media/me/storage exfat rw 0 0",
                                          "tmpfs /media/me/storage/cache tmpfs rw 0 0"};
    using Paths = std::vector<fs::path>;
    CHECK(same_drive_mounts(mounts, "/media/me/storage", strip_digits) ==
          Paths{"/media/me/storage", "/media/me/photos"});
    CHECK(same_drive_mounts(mounts, "/media/me/other", strip_digits) == Paths{"/media/me/other"});
    CHECK(same_drive_mounts(mounts, "/media/me/gone", strip_digits) == Paths{"/media/me/gone"});
}

TEST_CASE("deviceForReadsEscapedMountPointsAndTakesTheTopMount", "[platform][volumes]") {
    const std::vector<std::string> mounts{"/dev/nvme0n1p2 / ext4 rw 0 0",
                                          "/dev/sdb1 /media/me/MY\\040STICK vfat rw 0 0",
                                          "/dev/sdc1 /mnt/x ext4 rw 0 0", "/dev/sdd1 /mnt/x ext4 rw 0 0"};
    CHECK(device_for(mounts, "/media/me/MY STICK") == "/dev/sdb1");
    CHECK(device_for(mounts, "/mnt/x") == "/dev/sdd1");  // the last mount is the visible one
    CHECK(!device_for(mounts, "/media/me/OTHER"));
}

TEST_CASE("ejectErrorsAreExplainedForPeople", "[platform][volumes]") {
    CHECK(eject_error("Error unmounting /dev/sdb1: target is busy").find("in use") != std::string::npos);
    CHECK(eject_error("Not authorized to perform operation").find("not allowed") != std::string::npos);
    CHECK(eject_error("  something odd\n") == "something odd");
    CHECK(!eject_error("").empty());
}

TEST_CASE("onlyRemovableVolumesAreEjectableByDefault", "[platform][volumes]") {
    CHECK(Volume("/media/x", "x", VolumeKind::Removable, 1, 2).ejectable);
    CHECK(!Volume("/", "/", VolumeKind::System, 1, 2).ejectable);
    CHECK(!Volume("/net", "n", VolumeKind::Network, 1, 2).ejectable);
    for (const auto& v : list()) {
        if (v.kind == VolumeKind::System) {
            CHECK(!v.ejectable);
        }
    }
}

TEST_CASE("theMountTableDecidesWhatIsListedAndEjectable", "[platform][volumes]") {
    const std::vector<std::string> mounts{"/dev/nvme0n1p2 / ext4 rw 0 0",
                                          "/dev/nvme0n1p1 /boot/efi vfat rw 0 0",
                                          "/dev/loop3 /snap/x/1 squashfs ro 0 0",
                                          "/dev/sdb1 /media/me/USB exfat rw 0 0",
                                          "/dev/sdc1 /run/media/me/DESK exfat rw 0 0",
                                          "/dev/sdd1 /mnt/data ext4 rw 0 0",
                                          "/dev/sde1 /srv/cam ext4 rw 0 0",
                                          "server:/x /net/x nfs4 rw 0 0",
                                          "tmpfs /run/user/1000 tmpfs rw 0 0",
                                          "/dev/sdb1 /media/me/USB exfat rw 0 0"};
    const auto hotplug = [](const std::string& d) { return d == "/dev/sdb1" || d == "/dev/sde1"; };
    const auto m = linux_mounts(mounts, hotplug);
    std::map<std::string, MountInfo> by;
    for (const auto& i : m) {
        by[i.mount_point] = i;
    }
    CHECK(m.size() == 6);  // "/", USB (once), DESK, data, cam, x
    CHECK(m[0].mount_point == "/");
    CHECK(m[0].kind == VolumeKind::System);
    CHECK(by["/media/me/USB"].ejectable);
    CHECK(by["/run/media/me/DESK"].ejectable);  // mounted by the desktop
    CHECK(!by["/mnt/data"].ejectable);          // an internal disk
    CHECK(by["/mnt/data"].kind == VolumeKind::Removable);
    CHECK(by["/srv/cam"].ejectable);  // on a USB bus, wherever it is mounted
    CHECK(by["/net/x"].kind == VolumeKind::Network);
    CHECK(!by["/net/x"].ejectable);
    CHECK(sys_path_is_hotplug("/sys/devices/pci0000:00/usb2/2-1/block/sdb/sdb1"));
    CHECK(sys_path_is_hotplug("/sys/devices/pci0000:00/0000:00:14.0/mmc_host/mmc0/block/mmcblk0"));
    CHECK(!sys_path_is_hotplug("/sys/devices/pci0000:00/nvme/nvme0/nvme0n1/nvme0n1p2"));
}

TEST_CASE("windowsDrivesAreNamedAndClassified", "[platform][volumes]") {
    CHECK(windows_kind("C:", false) == VolumeKind::System);
    CHECK(windows_kind("c:", true) == VolumeKind::System);
    CHECK(windows_kind("E:", true) == VolumeKind::Removable);
    CHECK(windows_kind("D:", false) == VolumeKind::Local);
    CHECK(Volume("E:\\", "x", windows_kind("E:", true), 1, 2).ejectable);
    CHECK(!Volume("D:\\", "x", windows_kind("D:", false), 1, 2).ejectable);
    CHECK(windows_label("D:", std::nullopt) == "Drive (D:)");
    CHECK(windows_label("D:", StoreInfo{"", 1, 2, false}) == "Local Disk (D:)");
    CHECK(windows_label("E:", StoreInfo{"Backup", 1, 2, false}) == "Backup (E:)");
    CHECK(section_title(true) == "This PC");
    CHECK(section_title(false) == "Computer");
}

TEST_CASE("aHungLookupKeepsOneStuckThreadAndNeverBlocksThePoll", "[platform][volumes]") {
    Gate gate;
    StoreLookup lookup(
        [&gate](const fs::path& root) -> StoreInfo {
            if (root == fs::path("/hung")) {
                gate.wait();
            }
            return StoreInfo{"n", 5, 10, false};
        },
        100ms);
    for (int poll = 0; poll < 4; ++poll) {
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(!lookup.info("/hung"));
        CHECK(lookup.info("/ok")->total == 10);
        CHECK(std::chrono::steady_clock::now() - t0 < 2s);
    }
    CHECK(lookup.started() == 5);  // /hung once for all four polls, /ok once per poll
    // the last /ok answered, but its thread may still be on its way out (seen under a loaded ctest -j)
    for (int i = 0; i < 200 && lookup.running() != 1; ++i) {
        std::this_thread::sleep_for(10ms);
    }
    CHECK(lookup.running() == 1);
    gate.open();
    // the stuck lookup returned: the next poll gets its answer without starting another
    std::optional<StoreInfo> late;
    for (int i = 0; i < 50 && !late; ++i) {
        late = lookup.info("/hung");
    }
    CHECK(late);
    CHECK(lookup.started() == 5);  // the stuck lookup's answer was reused, none started
}

TEST_CASE("aFailingLookupMeansUnknownSpace", "[platform][volumes]") {
    StoreLookup lookup([](const fs::path&) -> StoreInfo { throw std::runtime_error("gone"); }, 1s);
    CHECK(!lookup.info("/x"));
    CHECK(!lookup.info("/x"));
    CHECK(lookup.started() == 2);
}

TEST_CASE("theMonitorPollsReportsChangesAndPollsOnRequest", "[platform][volumes]") {
    QueueDispatcher ui;
    std::atomic<int> generation{0};
    int reports = 0;
    {
        Jobs jobs(ui);
        VolumeMonitor monitor(
            jobs,
            [&] { return std::vector<Volume>{Volume("/", "File System", VolumeKind::System, generation, 100)}; },
            10min);  // only poll_now() polls again
        monitor.start([&](const std::vector<Volume>&) { ++reports; });
        REQUIRE(ui.run_until([&] { return reports == 1; }, 10s));
        CHECK(monitor.current().size() == 1);
        monitor.poll_now();  // unchanged: no report
        REQUIRE(ui.run_until([&] { return monitor.polls() >= 2; }, 10s));
        ui.run_pending();
        CHECK(reports == 1);
        generation = 7;
        monitor.poll_now();
        REQUIRE(ui.run_until([&] { return reports == 2; }, 10s));
        CHECK(monitor.current()[0].free == 7);
    }
    CHECK(reports == 2);
}

TEST_CASE("theMonitorKeepsPollingOnItsInterval", "[platform][volumes]") {
    QueueDispatcher ui;
    Jobs jobs(ui);
    VolumeMonitor monitor(
        jobs, [] { return std::vector<Volume>{Volume("/", "x", VolumeKind::System, 1, 2)}; }, 20ms);
    monitor.start(nullptr);
    CHECK(ui.run_until([&] { return monitor.polls() >= 4; }, 10s));
}

TEST_CASE("theLinuxEjectorRunsTheCommandsAndExplainsFailures", "[platform][volumes]") {
    LinuxEjectorEnvironment env;
    env.mount_lines = [] {
        return std::vector<std::string>{"/dev/sdb1 /media/me/a vfat rw 0 0", "/dev/sdb2 /media/me/b vfat rw 0 0"};
    };
    env.disk_of = strip_digits;
    env.installed = installed({"udisksctl", "gio"});
    const std::vector<fs::path> roots{"/media/me/a", "/media/me/b"};

    FakeLauncher launcher;
    make_linux_ejector(launcher, env)->eject(roots);
    REQUIRE(launcher.commands.size() == 3);
    CHECK(launcher.commands[2] ==
          std::vector<std::string>{"udisksctl", "power-off", "--no-user-interaction", "-b", "/dev/sdb"});

    // a failed power-off still counts: everything is unmounted, the data is safe
    FakeLauncher power_fails;
    power_fails.results["power-off"] = ProcessResult{true, false, 1, "boom", ""};
    CHECK_NOTHROW(make_linux_ejector(power_fails, env)->eject(roots));

    // a busy drive stops at the first unmount, with words for people
    FakeLauncher busy;
    busy.results["unmount"] = ProcessResult{true, false, 1, "target is busy", ""};
    try {
        make_linux_ejector(busy, env)->eject(roots);
        FAIL("busy drive ejected");
    } catch (const EjectError& e) {
        CHECK(std::string(e.what()).find("in use") != std::string::npos);
    }
    CHECK(busy.commands.size() == 1);

    env.installed = installed({});
    FakeLauncher none;
    CHECK_THROWS_AS(make_linux_ejector(none, env)->eject(roots), EjectError);
    CHECK(none.commands.empty());
}
