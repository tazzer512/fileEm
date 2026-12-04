// Port of ShellTest, plus the launch recording and the argument-list rules.
#include "platform/shell.h"

#include <catch2/catch_test_macros.hpp>
#include <mutex>
#include <set>

#include "core/dispatcher.h"
#include "core/fs_util.h"
#include "core/jobs.h"
#include "core/os.h"
#include "platform/process.h"
#include "temp_dir.h"

using fileem::testing::TempDir;

using namespace fileem;
using namespace fileem::platform;
namespace fs = std::filesystem;

namespace {

Shell::Installed only(std::set<std::string> programs) {
    return [programs = std::move(programs)](const std::string& p) { return programs.count(p) != 0; };
}

const fs::path kDir = "/work/dir";

class RecordingLauncher final : public Launcher {
public:
    ProcessResult run_result{true, false, 1, "", ""};

    std::string start(const std::vector<std::string>& argv, const fs::path& cwd) override {
        const std::lock_guard lock(mutex_);
        started_.push_back(argv);
        cwds_.push_back(cwd);
        return {};
    }
    ProcessResult run(const std::vector<std::string>& argv, std::chrono::milliseconds) override {
        const std::lock_guard lock(mutex_);
        ran_.push_back(argv);
        return run_result;
    }
    std::string open_file(const fs::path& p) override {
        const std::lock_guard lock(mutex_);
        opened_.push_back(p);
        return {};
    }
    // copies, taken under the lock (the jobs write while the test reads)
    std::vector<std::vector<std::string>> started() {
        const std::lock_guard l(mutex_);
        return started_;
    }
    std::vector<std::vector<std::string>> ran() {
        const std::lock_guard l(mutex_);
        return ran_;
    }
    std::vector<fs::path> opened() {
        const std::lock_guard l(mutex_);
        return opened_;
    }
    std::vector<fs::path> cwds() {
        const std::lock_guard l(mutex_);
        return cwds_;
    }

private:
    std::mutex mutex_;
    std::vector<std::vector<std::string>> started_;
    std::vector<std::vector<std::string>> ran_;
    std::vector<fs::path> opened_;
    std::vector<fs::path> cwds_;
};

struct NoLaunch {
    explicit NoLaunch(std::optional<bool> v) {
        Shell::set_no_launch(v);
        Shell::clear_launched();
    }
    ~NoLaunch() {
        Shell::set_no_launch(std::nullopt);
        Shell::clear_launched();
    }
};

}  // namespace

TEST_CASE("showInFileManagerQuotesApostrophesInTheItemUri", "[platform][shell]") {
    CHECK(Shell::show_items_argument("/home/u/it's here.txt") == "['file:///home/u/it%27s%20here.txt']");
}

TEST_CASE("linuxPrefersTheTerminalEnvironmentVariable", "[platform][shell]") {
    const auto cmd = Shell::terminal_command(kDir, "foot", only({"foot", "xterm"}), Os::Linux);
    REQUIRE(cmd);
    CHECK(*cmd == std::vector<std::string>{"foot"});
}

TEST_CASE("linuxPassesTheFolderToKnownTerminals", "[platform][shell]") {
    CHECK(*Shell::terminal_command(kDir, "", only({"konsole", "xterm"}), Os::Linux) ==
          std::vector<std::string>{"konsole", "--workdir", "/work/dir"});
    CHECK(*Shell::terminal_command(kDir, "not-installed", only({"gnome-terminal"}), Os::Linux) ==
          std::vector<std::string>{"gnome-terminal", "--working-directory=/work/dir"});
    CHECK(*Shell::terminal_command(kDir, "", only({"xterm"}), Os::Linux) == std::vector<std::string>{"xterm"});
    CHECK(*Shell::terminal_command(kDir, "", only({"wezterm"}), Os::Linux) ==
          std::vector<std::string>{"wezterm", "start", "--cwd", "/work/dir"});
    CHECK(!Shell::terminal_command(kDir, "", only({}), Os::Linux));
    CHECK(!Shell::terminal_command(kDir, "   ", only({}), Os::Linux));
}

TEST_CASE("macAlwaysHasTerminalApp", "[platform][shell]") {
    // Java's ShellTest.macAndWindowsAlwaysHaveATerminal (its macOS half): Terminal.app through `open`, nothing to look
    // up
    CHECK(*Shell::terminal_command(kDir, "foot", only({}), Os::Mac) ==
          std::vector<std::string>{"open", "-a", "Terminal", "/work/dir"});
}

TEST_CASE("theFileManagerIsNamedPerSystem", "[platform][shell]") {
    CHECK(Shell::file_manager_name(Os::Mac) == "Finder");
    CHECK(Shell::file_manager_name(Os::Linux) == "file manager");
}

TEST_CASE("finderRevealsTheItemAsOneArgument", "[platform][shell]") {
    CHECK(Shell::reveal_mac_command("/Users/u/a b;c.txt") == std::vector<std::string>{"open", "-R", "/Users/u/a b;c.txt"});
}

TEST_CASE("launchingIsRecordedAndNothingStartsWithNoLaunch", "[platform][shell]") {
    NoLaunch guard(true);
    QueueDispatcher ui;
    Jobs jobs(ui);
    RecordingLauncher launcher;
    Shell shell(jobs, launcher);
    shell.open("/a/b.txt", nullptr);
    shell.open_terminal("/a", nullptr);
    shell.reveal("/a/b.txt", nullptr);
    CHECK(Shell::launched() == std::vector<std::string>{"open /a/b.txt", "terminal /a", "reveal /a/b.txt"});
    CHECK(launcher.started().empty());
    CHECK(launcher.opened().empty());
    CHECK(launcher.ran().empty());
}

TEST_CASE("theNoLaunchSwitchFollowsTheEnvironmentUntilOverridden", "[platform][shell]") {
    NoLaunch guard(std::nullopt);
    const std::string before = os::env("FILEEM_NO_LAUNCH");
    CHECK(Shell::no_launch() == (before == "1"));
    Shell::set_no_launch(true);
    CHECK(Shell::no_launch());
    Shell::set_no_launch(false);
    CHECK(!Shell::no_launch());
}

TEST_CASE("openAndRevealGoThroughArgumentLists", "[platform][shell]") {
    NoLaunch guard(false);
    QueueDispatcher ui;
    Jobs jobs(ui);
    RecordingLauncher launcher;
    Shell shell(jobs, launcher);
    const fs::path odd = "/tmp/a b&c;'q\".txt";
    shell.open(odd, nullptr);
    shell.reveal(odd, nullptr);
    REQUIRE(ui.run_until([&] { return !launcher.opened().empty() && !launcher.started().empty(); },
                         std::chrono::seconds(10)));
    CHECK(launcher.opened() == std::vector<fs::path>{odd});  // one argument, whatever the name holds
    if (os::is_mac()) {
        // Finder selects the item itself: `open -R`, no D-Bus
        CHECK(launcher.ran().empty());
        CHECK(launcher.started()[0] == std::vector<std::string>{"open", "-R", "/tmp/a b&c;'q\".txt"});
        return;
    }
    const auto ran = launcher.ran();
    REQUIRE(ran.size() == 1);
    CHECK(ran[0].back() == "");
    CHECK(ran[0][ran[0].size() - 2] == "['file:///tmp/a%20b%26c%3B%27q%22.txt']");
    // the ShowItems call failed (exit 1): the folder is opened instead
    CHECK(launcher.started()[0] == std::vector<std::string>{"xdg-open", "/tmp"});
}

TEST_CASE("theRealLauncherDoesNotNeedAShellForOddNames", "[platform][shell]") {
    // `echo` runs as a program with one argument: nothing in it is interpreted.
    const auto result = system_launcher().run({"echo", "a b&c;$HOME `x`"}, std::chrono::seconds(10));
    REQUIRE(result.started);
    CHECK(result.exit_code == 0);
    CHECK(result.output == "a b&c;$HOME `x`\n");
    CHECK(!system_launcher().run({"fileem-no-such-program"}, std::chrono::seconds(1)).started);
    CHECK(!system_launcher().start({"fileem-no-such-program"}, {}).empty());
    const auto slow = system_launcher().run({"sleep", "5"}, std::chrono::milliseconds(100));
    CHECK(slow.timed_out);
}

// ---- Run command (C++ only) ----

TEST_CASE("a typed command gets the selection as \"$@\" unless it names its arguments itself", "[platform][shell]") {
    CHECK(Shell::run_script("  gimp ", true) == "gimp \"$@\"");
    CHECK(Shell::run_script("gimp", false) == "gimp");
    CHECK(Shell::run_script("bash", false) == "bash");
    CHECK(Shell::run_script("cp \"$1\" /tmp", true) == "cp \"$1\" /tmp");
    CHECK(Shell::run_script("for f in \"$@\"; do echo \"$f\"; done", true) == "for f in \"$@\"; do echo \"$f\"; done");
    CHECK(Shell::run_script("echo ${2}", true) == "echo ${2}");
    CHECK(Shell::run_script("echo $*", true) == "echo $*");
    CHECK(Shell::run_script("echo $HOME", true) == "echo $HOME \"$@\"");  // $H is no argument
    CHECK(Shell::run_script("echo $0", true) == "echo $0 \"$@\"");
    CHECK(Shell::sh_command("x \"$@\"", {"/a b/c", "/d"}) ==
          std::vector<std::string>{"/bin/sh", "-c", "x \"$@\"", "fileem", "/a b/c", "/d"});
    CHECK(Shell::sh_quote("it's") == "'it'\\''s'");
}

TEST_CASE("file names reach a typed command as arguments, never as shell code", "[platform][shell]") {
    TempDir dir;
    const fs::path trap = dir / "pwned";
    const std::vector<fs::path> files{dir / "a b", dir / ("$(touch " + trap.string() + ")"), dir / "it's;\"x\"`id`"};
    const auto plain = system_launcher().run(Shell::sh_command(Shell::run_script("printf '[%s]'", true), files),
                                             std::chrono::seconds(10));
    REQUIRE(plain.started);
    CHECK(plain.output == "[" + files[0].string() + "][" + files[1].string() + "][" + files[2].string() + "]");
    const auto second = system_launcher().run(
        Shell::sh_command(Shell::run_script("printf '<%s>' \"$2\"", true), files), std::chrono::seconds(10));
    CHECK(second.output == "<" + files[1].string() + ">");
    CHECK(!fs::exists(trap));
}

TEST_CASE("in a terminal the command runs in the folder, then shows its exit status and waits", "[platform][shell]") {
    TempDir dir;
    fs::create_directories(dir / "it's here");
    const fs::path where = dir / "it's here";
    const auto run = system_launcher().run(
        Shell::sh_command(Shell::terminal_script(where, "pwd; printf '%s|' \"$@\"; exit 3", true), {"one", "two"}),
        std::chrono::seconds(10));
    REQUIRE(run.started);
    // `read` meets the end of the input here; in the terminal it waits for Enter
    CHECK(run.output.rfind(where.string() + "\none|two|", 0) == 0);
    CHECK(run.output.find("exit status 3. Press Enter to close.") == std::string::npos);  // `exit` ends it at once
    const auto ok = system_launcher().run(
        Shell::sh_command(Shell::terminal_script(where, "true", false), {}), std::chrono::seconds(10));
    CHECK(ok.output.find("[fileEm: exit status 0. Press Enter to close.]") != std::string::npos);
}

TEST_CASE("each terminal is given the command its own way", "[platform][shell]") {
    const std::vector<std::string> argv{"/bin/sh", "-c", "x", "fileem", "a b"};
    const auto with = [&](std::set<std::string> programs, const std::string& env = "") {
        return Shell::terminal_run_command(kDir, argv, env, only(std::move(programs)), Os::Linux);
    };
    using V = std::vector<std::string>;
    CHECK(*with({"gnome-terminal"}) == V{"gnome-terminal", "--working-directory=/work/dir", "--", "/bin/sh", "-c", "x",
                                         "fileem", "a b"});
    CHECK(*with({"konsole"}) == V{"konsole", "--workdir", "/work/dir", "-e", "/bin/sh", "-c", "x", "fileem", "a b"});
    CHECK(*with({"xfce4-terminal"}) ==
          V{"xfce4-terminal", "--working-directory=/work/dir", "-x", "/bin/sh", "-c", "x", "fileem", "a b"});
    CHECK(*with({"tilix"}) == V{"tilix", "-w", "/work/dir", "-e", "'/bin/sh' '-c' 'x' 'fileem' 'a b'"});
    CHECK(*with({"kitty"}) == V{"kitty", "--directory", "/work/dir", "/bin/sh", "-c", "x", "fileem", "a b"});
    CHECK(*with({"wezterm"}) == V{"wezterm", "start", "--cwd", "/work/dir", "--", "/bin/sh", "-c", "x", "fileem", "a b"});
    CHECK(*with({"xterm"}) == V{"xterm", "-e", "/bin/sh", "-c", "x", "fileem", "a b"});
    CHECK(*with({"foot", "xterm"}, "foot") == V{"foot", "-e", "/bin/sh", "-c", "x", "fileem", "a b"});
    CHECK(!with({}));
}

TEST_CASE("on macOS Terminal runs the command through osascript, quoted for sh and AppleScript", "[platform][shell]") {
    const auto cmd = Shell::terminal_run_command("/Users/u/a \"b\"", {"/bin/sh", "-c", "echo \"hi\"\nread -r _"}, "",
                                                 only({}), Os::Mac);
    REQUIRE(cmd);
    REQUIRE(cmd->size() == 5);
    CHECK((*cmd)[0] == "osascript");
    CHECK((*cmd)[2] == "tell application \"Terminal\" to activate");
    // sh line: cd '/Users/u/a "b"' && '/bin/sh' '-c' 'echo "hi"<newline>read -r _'; then \ and " escaped, the newline as \n
    CHECK((*cmd)[4] == "tell application \"Terminal\" to do script \"cd '/Users/u/a \\\"b\\\"' && '/bin/sh' '-c' "
                       "'echo \\\"hi\\\"\\nread -r _'\"");
}

TEST_CASE("Run command starts sh in the folder, or a terminal; with launching off it is only recorded",
          "[platform][shell]") {
    {
        NoLaunch guard(false);
        QueueDispatcher ui;
        Jobs jobs(ui);
        RecordingLauncher launcher;
        Shell shell(jobs, launcher);
        shell.run_command("/w", "gimp", {"/w/a.png"}, false, nullptr);
        REQUIRE(ui.run_until([&] { return !launcher.started().empty(); }, std::chrono::seconds(10)));
        CHECK(launcher.started()[0] == std::vector<std::string>{"/bin/sh", "-c", "gimp \"$@\"", "fileem", "/w/a.png"});
        CHECK(launcher.cwds()[0] == fs::path("/w"));
    }
    NoLaunch guard(true);
    QueueDispatcher ui;
    Jobs jobs(ui);
    RecordingLauncher launcher;
    Shell shell(jobs, launcher);
    shell.run_command("/w", " htop ", {}, true, nullptr);
    shell.run_command("/w", "wc -l", {"/w/a", "/w/b c"}, false, nullptr);
    CHECK(Shell::launched() == std::vector<std::string>{"run /w: htop [terminal]", "run /w: wc -l (a, b c)"});
    CHECK(launcher.started().empty());
}
