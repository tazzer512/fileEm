#pragma once
// Hands files to the operating system (port of fs/Shell): open, terminal, show in file manager.
// Programs are started with argument lists only. With FILEEM_NO_LAUNCH=1 (every test) or
// Shell::set_no_launch(true) nothing is started: the request is only recorded in launched().

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/jobs.h"
#include "platform/process.h"
#include "platform/uri.h"

namespace fileem::platform {

class Shell {
public:
    using ErrorCallback = std::function<void(const std::string&)>;
    using Installed = std::function<bool(const std::string&)>;

    /// The launches run as I/O jobs on `jobs`; `on_error` runs on the UI thread. `jobs` and
    /// `launcher` must outlive the Shell.
    explicit Shell(Jobs& jobs, Launcher& launcher = system_launcher()) : jobs_(jobs), launcher_(&launcher) {}

    /// Tests: launches from now on go to `launcher` (which must outlive the launches started with it).
    void set_launcher(Launcher& launcher) { launcher_ = &launcher; }

    /// Opens the file with its default application.
    void open(const std::filesystem::path& p, ErrorCallback on_error);
    /// Opens a terminal window in `dir`.
    void open_terminal(const std::filesystem::path& dir, ErrorCallback on_error);
    /// Shows the item selected in the OS file manager (falls back to opening its folder).
    void reveal(const std::filesystem::path& p, ErrorCallback on_error);

    /// Whether launching is switched off: set_no_launch(true), or else $FILEEM_NO_LAUNCH == "1".
    static bool no_launch();
    /// Overrides the environment variable (nullopt: back to the variable).
    static void set_no_launch(std::optional<bool> value);
    /// What was requested while launching was off: "open /path", "terminal /path", "reveal /path".
    static std::vector<std::string> launched();
    static void clear_launched();

    /// "Explorer" on Windows, "Finder" on macOS, "file manager" elsewhere.
    static std::string file_manager_name(Os os = current_os());

    /// The command that opens a terminal in `dir`, or nullopt when none is installed.
    /// `env_terminal` is $TERMINAL. The program is also started with `dir` as working directory,
    /// for terminals without a flag.
    static std::optional<std::vector<std::string>> terminal_command(const std::filesystem::path& dir,
                                                                    const std::string& env_terminal,
                                                                    const Installed& installed, Os os = current_os());

    /// Windows Terminal splits its command line into commands at every `;`, also inside quotes: a
    /// folder named `a;calc` would start `calc`. `\;` is its escape for a literal one.
    static std::string windows_terminal_escape(const std::string& arg);

    /// The GVariant array literal for FileManager1.ShowItems: `['file:///home/u/it%27s.txt']`. The
    /// apostrophe is percent-encoded or it would end the quoted string early.
    static std::string show_items_argument(const std::filesystem::path& p);

    /// The command line that shows `p` selected in Explorer: `explorer.exe /select,"<path>"`. Explorer reads its own
    /// command line (not by CommandLineToArgvW's rules): the path is quoted after the comma, so spaces and commas in
    /// it stay part of it. Windows names can't contain `"`. Pure, so it is tested on every OS.
    static std::string reveal_command_line(const std::filesystem::path& p);

    /// The command that shows `p` selected in Finder: `open -R <path>` (an argument list).
    static std::vector<std::string> reveal_mac_command(const std::filesystem::path& p);

private:
    bool suppressed(const char* what, const std::filesystem::path& p) const;
    void run_job(std::function<void()> work, ErrorCallback on_error);

    Jobs& jobs_;
    Launcher* launcher_;
};

}  // namespace fileem::platform
