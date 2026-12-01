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
    std::string start_command_line(const std::string& line) override {  // recorded as one "argument"
        const std::lock_guard lock(mutex_);
        started_.push_back({line});
        cwds_.emplace_back();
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
    if (!os::is_posix()) {
        SKIP("posix paths");
    }
    CHECK(Shell::show_items_argument("/home/u/it's here.txt") == "['file:///home/u/it%27s%20here.txt']");
}

TEST_CASE("explorerGetsTheRevealedPathQuotedAfterSelect", "[platform][shell]") {
    // PLAT-5: "/select,C:\\a b,c.txt" as one CommandLineToArgvW argument came out quoted whole ("/select,...") and
    // Explorer split it at the space and the comma; Explorer wants the path itself quoted
    CHECK(Shell::reveal_command_line("C:\\My Files\\a, b.txt") == "explorer.exe /select,\"C:\\My Files\\a, b.txt\"");
    CHECK(Shell::reveal_command_line("C:\\plain.txt") == "explorer.exe /select,\"C:\\plain.txt\"");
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
    // Java's ShellTest.macAndWindowsAlwaysHaveATerminal: Terminal.app through `open`, nothing to look up
    CHECK(*Shell::terminal_command(kDir, "foot", only({}), Os::Mac) ==
          std::vector<std::string>{"open", "-a", "Terminal", "/work/dir"});
    CHECK(*Shell::terminal_command(kDir, "", only({}), Os::Windows) ==
          std::vector<std::string>{"cmd.exe", "/c", "start", "cmd.exe"});
}

TEST_CASE("theFileManagerIsNamedPerSystem", "[platform][shell]") {
    CHECK(Shell::file_manager_name(Os::Windows) == "Explorer");
    CHECK(Shell::file_manager_name(Os::Mac) == "Finder");
    CHECK(Shell::file_manager_name(Os::Linux) == "file manager");
}

TEST_CASE("finderRevealsTheItemAsOneArgument", "[platform][shell]") {
    CHECK(Shell::reveal_mac_command("/Users/u/a b;c.txt") == std::vector<std::string>{"open", "-R", "/Users/u/a b;c.txt"});
}

TEST_CASE("semicolonsInAFolderForWindowsTerminalAreEscaped", "[platform][shell]") {
    CHECK(Shell::windows_terminal_escape("C:\\a;calc") == "C:\\a\\;calc");
    CHECK(Shell::windows_terminal_escape("C:\\Users\\me") == "C:\\Users\\me");
}

TEST_CASE("macAndWindowsAlwaysHaveATerminal", "[platform][shell]") {
    // C++ has no macOS target; Windows always has one, with or without Windows Terminal.
    CHECK((*Shell::terminal_command("C:\\work", "", only({}), Os::Windows))[0] == "cmd.exe");
    CHECK(*Shell::terminal_command("C:\\a;calc", "", only({"wt.exe"}), Os::Windows) ==
          std::vector<std::string>{"wt.exe", "-d", "C:\\a\\;calc"});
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
    if (os::is_windows()) {
        // Explorer selects the item itself, from its own command line
        CHECK(launcher.ran().empty());
        CHECK(launcher.started()[0] == std::vector<std::string>{Shell::reveal_command_line(odd)});
        return;
    }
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
    if (!os::is_posix()) {
        SKIP("posix");
    }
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

TEST_CASE("windowsCommandLinesQuoteEveryArgument", "[platform][shell]") {
    CHECK(fileem::platform::windows_command_line({"wt.exe", "-d", "C:\\a b\\"}) == L"wt.exe -d \"C:\\a b\\\\\"");
    CHECK(fileem::platform::windows_command_line({"x", "say \"hi\"", ""}) == L"x \"say \\\"hi\\\"\" \"\"");
}
