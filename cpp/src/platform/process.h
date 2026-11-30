#pragma once
// Starting programs. Always an argument list, never a shell or `cmd` (a file name with `&` or a
// quote must stay one argument). The Launcher is the seam the tests replace: no test ever starts a
// real program.

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace fileem::platform {

struct ProcessResult {
    bool started = false;    // false: the program could not be started (see `error`)
    bool timed_out = false;  // killed after the timeout
    int exit_code = -1;
    std::string output;  // stdout and stderr together (capped at 1 MB)
    std::string error;   // why it did not start
};

class Launcher {
public:
    virtual ~Launcher() = default;
    /// Starts `argv` detached (no stdin, output discarded) in `cwd` (empty: ours). Returns an error
    /// text when it could not be started, else an empty string. Does not wait for the program.
    virtual std::string start(const std::vector<std::string>& argv, const std::filesystem::path& cwd) = 0;
    /// Runs `argv` to its end (or kills it after `timeout`) and captures its output.
    virtual ProcessResult run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout) = 0;
    /// Opens a file with the OS's default application: `xdg-open <path>` on Linux, ShellExecuteW
    /// ("open", the path as one parameter) on Windows. Error text or empty.
    virtual std::string open_file(const std::filesystem::path& p) = 0;
    /// Windows: starts a program from a command line given as is (UTF-8), for programs that parse their own command
    /// line instead of following CommandLineToArgvW (Explorer's `/select,"<path>"`). Error text or empty; elsewhere
    /// an error.
    virtual std::string start_command_line(const std::string& command_line);
};

/// The real thing.
Launcher& system_launcher();

/// The command line CreateProcessW wants for `argv` (the quoting rules of CommandLineToArgvW). Pure,
/// so it is tested on every OS.
std::wstring windows_command_line(const std::vector<std::string>& argv);

}  // namespace fileem::platform
