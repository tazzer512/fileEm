// Steps of spec/features/platform/shell_and_volumes.feature (ShellTest and VolumesTest). Nothing
// here starts a program or ejects a drive: the Shell talks to a recording launcher, ejecting is only
// ever a list of commands, and the drives of the mount-table scenarios are text.
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/dispatcher.h"
#include "core/fs_util.h"
#include "core/jobs.h"
#include "core/os.h"
#include "core/text.h"
#include "platform/process.h"
#include "platform/shell.h"
#include "platform/volumes.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
using namespace fileem::platform;
using namespace fileem::platform::volumes;
using fileem::bdd::SkipScenario;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using namespace std::chrono_literals;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::string join(const std::vector<std::string>& parts, const std::string& sep) {
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        out += (i > 0 ? sep : "") + parts[i];
    }
    return out;
}

std::optional<std::string> strip_digits(const std::string& d) {
    return std::regex_replace(d, std::regex("p?[0-9]+$"), "");
}

// Every quoted piece of `text`.
std::vector<std::string> quoted(const std::string& text) {
    std::vector<std::string> out;
    const std::regex re("\"([^\"]*)\"");
    for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) {
        out.push_back((*it)[1]);
    }
    return out;
}

class RecordingLauncher final : public Launcher {
public:
    std::mutex mutex;
    std::vector<fs::path> opened;
    std::string start(const std::vector<std::string>&, const fs::path&) override { return {}; }
    ProcessResult run(const std::vector<std::string>&, std::chrono::milliseconds) override {
        return ProcessResult{true, false, 0, "", ""};
    }
    std::string open_file(const fs::path& p) override {
        const std::lock_guard lock(mutex);
        opened.push_back(p);
        return {};
    }
};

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

struct State {
    // terminals
    std::string env_terminal;
    std::set<std::string> installed_terminals;
    std::optional<std::vector<std::string>> terminal;

    // ShellExecuteW stand-in
    fileem::QueueDispatcher ui;
    RecordingLauncher launcher;
    bool launching_switched = false;

    // drives
    std::vector<Volume> drives;
    std::vector<std::string> devices;  // eject
    std::string disk;
    fs::path eject_root;
    std::set<std::string> installed_tools;
    std::vector<std::vector<std::string>> commands;
    std::vector<std::string> mount_lines;
    std::function<std::optional<std::string>(const std::string&)> disk_of = strip_digits;

    // the hung drive; shared with the lookup's thread, which StoreLookup leaves behind and which wakes after the
    // scenario's state is gone (a destroyed mutex aborts on macOS)
    std::shared_ptr<Gate> gate = std::make_shared<Gate>();
    std::atomic<long long> longest_poll_ms{0};
    std::unique_ptr<StoreLookup> lookup;
    std::unique_ptr<fileem::Jobs> jobs;
    std::unique_ptr<VolumeMonitor> monitor;

    ~State() {
        monitor.reset();
        gate->open();
        jobs.reset();
        if (launching_switched) {
            Shell::set_no_launch(std::nullopt);
        }
    }
};

State& st(World& w) {
    return w.state<State>();
}

std::function<bool(const std::string&)> installed_fn(const std::set<std::string>& s) {
    return [s](const std::string& p) { return s.count(p) != 0; };
}

// ---- terminals and show in file manager ----

const fileem::bdd::Step s_show_items("the FileManager1 ShowItems argument for {string} is {string}",
                                     [](World&, const StepArgs& a) {
                                         const std::string actual =
                                             Shell::show_items_argument(fileem::fs_util::from_utf8(a.str(0)));
                                         expect(actual == a.str(1), "got " + actual);
                                     });

const fileem::bdd::Step s_env("$TERMINAL is {string} and {string} and {string} are installed",
                              [](World& w, const StepArgs& a) {
                                  auto& s = st(w);
                                  s.env_terminal = a.str(0);
                                  s.installed_terminals = {a.str(1), a.str(2)};
                              });

const fileem::bdd::Step s_only("only {string} is installed", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    s.env_terminal.clear();
    s.installed_terminals = {a.str(0)};
});

const fileem::bdd::Step s_none("no known terminal is installed and $TERMINAL is unset", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.env_terminal.clear();
    s.installed_terminals.clear();
});

const fileem::bdd::Step s_term_is("the terminal command for {string} is {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    s.terminal = Shell::terminal_command(fileem::fs_util::from_utf8(a.str(0)), s.env_terminal,
                                         installed_fn(s.installed_terminals), Os::Linux);  // @linux scenarios
    expect(s.terminal.has_value(), "no terminal command");
    expect(join(*s.terminal, " ") == a.str(1), "got \"" + join(*s.terminal, " ") + "\"");
});

const fileem::bdd::Step s_term_none("there is no terminal command", [](World& w, const StepArgs&) {
    auto& s = st(w);
    const auto cmd =
        Shell::terminal_command("/home/u/dir", s.env_terminal, installed_fn(s.installed_terminals), Os::Linux);
    expect(!cmd.has_value(), "found \"" + (cmd ? join(*cmd, " ") : "") + "\"");
});

const fileem::bdd::Step s_wt("the Windows Terminal folder for {string} is {string}", [](World&, const StepArgs& a) {
    const std::string actual = Shell::windows_terminal_escape(a.str(0));
    expect(actual == a.str(1), "got " + actual);
});

const fileem::bdd::Step s_win_term(
    "the terminal command on Windows is Windows Terminal when installed, else {string}", [](World&, const StepArgs& a) {
        const auto with =
            Shell::terminal_command("C:\\work", "", [](const std::string& p) { return p == "wt.exe"; }, Os::Windows);
        const auto without =
            Shell::terminal_command("C:\\work", "", [](const std::string&) { return false; }, Os::Windows);
        expect(with && (*with)[0] == "wt.exe", "Windows Terminal not chosen when installed");
        expect(without && (*without)[0] == a.str(0), "no fallback to " + a.str(0));
    });

const fileem::bdd::Step s_open_real("fileEm opens {string} for real", [](World& w, const StepArgs& a) {
    // "for real" through the launcher seam: the path reaches the OS call, but no program starts.
    auto& s = st(w);
    s.jobs = std::make_unique<fileem::Jobs>(s.ui);
    Shell::set_no_launch(false);
    s.launching_switched = true;
    Shell shell(*s.jobs, s.launcher);
    shell.open(w.path(a.str(0)), nullptr);
    expect(s.ui.run_until(
               [&] {
                   const std::lock_guard lock(s.launcher.mutex);
                   return !s.launcher.opened.empty();
               },
               10s),
           "nothing was opened");
});

const fileem::bdd::Step s_shell_execute("it calls ShellExecuteW with the path as one argument", [](World& w,
                                                                                                   const StepArgs&) {
    auto& s = st(w);
    expect(s.launcher.opened.size() == 1, "not exactly one open call");
    expect(s.launcher.opened[0].filename() == fs::path("a b&c.txt"), "the name was split or changed");
});

// ---- listing ----

const fileem::bdd::Step s_listed("the drives are listed", [](World& w, const StepArgs&) { st(w).drives = list(); });

const fileem::bdd::Step s_unique("there is at least one drive and no root appears twice",
                                 [](World& w, const StepArgs&) {
                                     const auto& d = st(w).drives;
                                     expect(!d.empty(), "no drives");
                                     std::set<fs::path> roots;
                                     for (const auto& v : d) {
                                         expect(roots.insert(v.root).second, "twice: " + v.root.string());
                                     }
                                 });

const fileem::bdd::Step s_labels("every drive has an absolute root and a non-blank label",
                                 [](World& w, const StepArgs&) {
                                     for (const auto& v : st(w).drives) {
                                         expect(v.root.is_absolute(), "not absolute: " + v.root.string());
                                         expect(!fileem::text::is_blank(v.label), "blank label for " + v.root.string());
                                     }
                                 });

const fileem::bdd::Step s_first(
    "the first is {string} on Linux or the system drive on Windows, an existing folder with a total size above 0",
    [](World& w, const StepArgs& a) {
        const auto& first = st(w).drives.at(0);
        if (fileem::os::is_windows()) {
            expect(first.kind == VolumeKind::System, "the first drive is not the system drive");
        } else {
            expect(first.root == fs::path(a.str(0)), "first is " + first.root.string());
        }
        expect(fs::is_directory(first.root), "not a folder");
        expect(first.total > 0, "no space reported");
    });

// ---- eject commands ----

const fileem::bdd::Step s_eject_drive(
    "the drive {string} is {string} on disk {string} with a second partition {string} at {string}",
    [](World& w, const StepArgs& a) {
        auto& s = st(w);
        s.eject_root = a.str(0);
        s.devices = {a.str(1), a.str(3)};
        s.disk = a.str(2);
    });

std::vector<std::vector<std::string>> eject_commands(State& s, const std::set<std::string>& tools) {
    s.installed_tools = tools;
    s.commands = linux_eject_commands(s.eject_root, s.devices, s.disk, installed_fn(tools));
    return s.commands;
}

const fileem::bdd::Step s_udisks("udisksctl is installed", [](World& w, const StepArgs&) {
    eject_commands(st(w), {"udisksctl", "gio", "umount"});
});
const fileem::bdd::Step s_gio("only gio is installed",
                              [](World& w, const StepArgs&) { eject_commands(st(w), {"gio"}); });
const fileem::bdd::Step s_neither("neither is installed",
                                  [](World& w, const StepArgs&) { eject_commands(st(w), {"umount"}); });

// The scenario writes the commands without udisks' "--no-user-interaction" flag.
const fileem::bdd::Step s_ejecting("ejecting runs {}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    std::vector<std::string> actual;
    for (const auto& cmd : s.commands) {
        std::vector<std::string> words;
        std::copy_if(cmd.begin(), cmd.end(), std::back_inserter(words),
                     [](const std::string& x) { return x != "--no-user-interaction"; });
        actual.push_back(join(words, " "));
    }
    const auto wanted = quoted(a.str(0));
    expect(actual == wanted, "ejecting runs \"" + join(actual, "\", \"") + "\"");
});

const fileem::bdd::Step s_no_device("a drive without a device gives no commands", [](World& w, const StepArgs&) {
    // Without a device there is nothing to unmount through udisks: no udisksctl command (the Java
    // test shows that gio's eject of the mount point takes over).
    auto& s = st(w);
    const auto cmds = linux_eject_commands(s.eject_root, {}, "", installed_fn({"udisksctl", "gio", "umount"}));
    for (const auto& c : cmds) {
        expect(c[0] != "udisksctl", "a udisksctl command without a device");
    }
    expect(cmds.size() == 1 && cmds[0][0] == "gio", "gio did not take over");
});

// ---- the whole drive ----

const fileem::bdd::Step s_mounts("mounts {string} and {string} on disk {string} and {string} on disk {string}",
                                 [](World& w, const StepArgs& a) {
                                     auto& s = st(w);
                                     // photos and other first, storage last, like the Java test's table; partition
                                     // numbers tell them apart
                                     s.mount_lines = {"/dev/nvme0n1p2 / ext4 rw 0 0",
                                                      "/dev/" + a.str(2) + "1 " + a.str(1) + " exfat rw 0 0",
                                                      "/dev/" + a.str(4) + "1 " + a.str(3) + " exfat rw 0 0",
                                                      "/dev/" + a.str(2) + "2 " + a.str(0) + " exfat rw 0 0"};
                                 });

const fileem::bdd::Step s_drive_of("the drive of {string} is {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    std::vector<std::string> names;
    for (const auto& p : same_drive_mounts(s.mount_lines, a.str(0), s.disk_of)) {
        names.push_back(p.string());
    }
    expect(join(names, ", ") == a.str(1), "got " + join(names, ", "));
});

const fileem::bdd::Step s_drive_unknown("the drive of an unknown mount {string} is just {string}",
                                        [](World& w, const StepArgs& a) {
                                            auto& s = st(w);
                                            const auto got = same_drive_mounts(s.mount_lines, a.str(0), s.disk_of);
                                            expect(got.size() == 1 && got[0] == fs::path(a.str(1)),
                                                   "more than the mount itself");
                                        });

// ---- mount table ----

const fileem::bdd::Step s_table(
    "^a mount table with \"([^\"]*)\" on \"([^\"]*)\" and \"([^\"]*)\" then \"([^\"]*)\" on \"([^\"]*)\"$",
    [](World& w, const StepArgs& a) {
        auto& s = st(w);
        s.mount_lines = {"/dev/nvme0n1p2 / ext4 rw 0 0", a.str(0) + " " + a.str(1) + " vfat rw 0 0",
                         a.str(2) + " " + a.str(4) + " ext4 rw 0 0", a.str(3) + " " + a.str(4) + " ext4 rw 0 0"};
    });

const fileem::bdd::Step s_device_of("the device of {string} is {string}", [](World& w, const StepArgs& a) {
    const auto dev = device_for(st(w).mount_lines, a.str(0));
    expect(dev == a.str(1), "got " + dev.value_or("(none)"));
});

const fileem::bdd::Step s_no_dev("{string} has no device", [](World& w, const StepArgs& a) {
    expect(!device_for(st(w).mount_lines, a.str(0)), "has a device");
});

// ---- eject errors ----

const fileem::bdd::Step s_err("the eject error {string} is explained as containing {string}",
                              [](World&, const StepArgs& a) {
                                  const std::string msg = eject_error(a.str(0));
                                  expect(msg.find(a.str(1)) != std::string::npos, "got \"" + msg + "\"");
                              });

const fileem::bdd::Step s_err_empty("an empty eject error gives a non-blank explanation", [](World&, const StepArgs&) {
    expect(!fileem::text::is_blank(eject_error("")), "blank");
});

// ---- ejectable ----

const fileem::bdd::Step s_removable("a removable drive is ejectable", [](World&, const StepArgs&) {
    expect(Volume("/media/x", "x", VolumeKind::Removable, 1, 2).ejectable, "not ejectable");
});

const fileem::bdd::Step s_system("the system drive is not ejectable", [](World&, const StepArgs&) {
    expect(!Volume("/", "/", VolumeKind::System, 1, 2).ejectable, "the system drive is ejectable");
    for (const auto& v : list()) {
        expect(v.kind != VolumeKind::System || !v.ejectable, "a listed system drive is ejectable");
    }
});

const fileem::bdd::Step s_network("a network drive is not ejectable", [](World&, const StepArgs&) {
    expect(!Volume("/net", "n", VolumeKind::Network, 1, 2).ejectable, "ejectable");
});

// ---- what counts as removable on Linux ("removable" = the drive can be ejected) ----

const auto no_hotplug = [](const std::string&) { return false; };

const fileem::bdd::Step s_bus("a drive on a USB or MMC bus is removable", [](World&, const StepArgs&) {
    const auto mounts =
        linux_mounts({"/dev/sdb1 /srv/cam ext4 rw 0 0"}, [](const std::string& d) { return d == "/dev/sdb1"; });
    expect(mounts.size() == 2 && mounts[1].ejectable && mounts[1].kind == VolumeKind::Removable, "not removable");
    expect(sys_path_is_hotplug("/sys/devices/pci0000:00/usb2/2-1/block/sdb/sdb1"), "USB path not recognised");
    expect(sys_path_is_hotplug("/sys/devices/pci0000:00/mmc_host/mmc0/block/mmcblk0"), "MMC path not recognised");
    expect(!sys_path_is_hotplug("/sys/devices/pci0000:00/nvme/nvme0/nvme0n1"), "an NVMe disk counts as pluggable");
});

const fileem::bdd::Step s_desktop("a drive mounted by the desktop under {string} or {string} is removable",
                                  [](World&, const StepArgs& a) {
                                      for (const std::string& base : {a.str(0), a.str(1)}) {
                                          const auto mounts =
                                              linux_mounts({"/dev/sdx1 " + base + "/me/DISK ext4 rw 0 0"}, no_hotplug);
                                          expect(mounts.size() == 2 && mounts[1].ejectable, base + " is not removable");
                                      }
                                  });

const fileem::bdd::Step s_internal("an internal disk under {string} is not", [](World&, const StepArgs& a) {
    const auto mounts = linux_mounts({"/dev/sdx1 " + a.str(0) + "/data ext4 rw 0 0"}, no_hotplug);
    expect(mounts.size() == 2 && !mounts[1].ejectable, "an internal disk is ejectable");
});

// ---- Windows drives ----

const fileem::bdd::Step s_win_eject("removable and CD drives are ejectable", [](World&, const StepArgs&) {
    expect(Volume("E:\\", "x", windows_kind("E:", true), 1, 2).ejectable, "not ejectable");
});
const fileem::bdd::Step s_win_fixed("fixed drives are not", [](World&, const StepArgs&) {
    expect(!Volume("D:\\", "x", windows_kind("D:", false), 1, 2).ejectable, "ejectable");
    expect(!Volume("C:\\", "x", windows_kind("C:", false), 1, 2).ejectable, "the system drive is ejectable");
});
const fileem::bdd::Step s_pc("the tree's drives section is called {string}", [](World&, const StepArgs& a) {
    expect(section_title(true) == a.str(0), "got " + section_title(true));
});

// ---- a hung drive never blocks the poller ----

const fileem::bdd::Step s_hung("a drive whose free-space lookup hangs", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.lookup = std::make_unique<StoreLookup>(
        [gate = s.gate](const fs::path& root) -> StoreInfo {
            if (root == fs::path("/hung")) {
                gate->wait();
            }
            return StoreInfo{"n", 1, 2, false};
        },
        150ms);
});

// Time is scaled: the monitor's interval is 50 ms where the app's is 5 s, and 5 polls stand for 20 s.
const fileem::bdd::Step s_poll("the drives are polled every 5 s for 20 s", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.jobs = std::make_unique<fileem::Jobs>(s.ui);
    s.monitor = std::make_unique<VolumeMonitor>(
        *s.jobs,
        [&s] {
            const auto t0 = std::chrono::steady_clock::now();
            std::vector<Volume> out;
            for (const char* root : {"/", "/hung", "/media/ok"}) {
                const auto info = s.lookup->info(root);
                out.emplace_back(root, root, VolumeKind::Local, info ? info->free : -1, info ? info->total : -1);
            }
            const long long ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            long long old = s.longest_poll_ms;
            while (ms > old && !s.longest_poll_ms.compare_exchange_weak(old, ms)) {
            }
            return out;
        },
        50ms);
    s.monitor->start(nullptr);
    expect(s.ui.run_until([&] { return s.monitor->polls() >= 5; }, 60s), "the polls did not go on");
});

const fileem::bdd::Step s_on_time("every poll finished on time", [](World& w, const StepArgs&) {
    // 3 drives, one of them hung: a poll takes at most one timeout (150 ms) plus slack, never a hang
    expect(st(w).longest_poll_ms < 1500, "a poll took " + std::to_string(st(w).longest_poll_ms.load()) + " ms");
});

const fileem::bdd::Step s_one_stuck("only one lookup for that drive is stuck", [](World& w, const StepArgs&) {
    auto& s = st(w);
    expect(s.lookup->running() == 1, std::to_string(s.lookup->running()) + " lookups are stuck");
});

}  // namespace
