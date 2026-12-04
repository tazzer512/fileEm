#include "platform/shell.h"

#include <atomic>
#include <mutex>
#include <regex>
#include <stdexcept>

#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"

namespace fileem::platform {

namespace fs = std::filesystem;

namespace {

std::mutex g_mutex;
std::vector<std::string> g_launched;
std::atomic<int> g_override{-1};  // -1: use the environment variable

}  // namespace

bool Shell::no_launch() {
    const int forced = g_override.load();
    if (forced >= 0) {
        return forced == 1;
    }
    return os::env("FILEEM_NO_LAUNCH") == "1";
}

void Shell::set_no_launch(std::optional<bool> value) {
    g_override = value ? (*value ? 1 : 0) : -1;
}

std::vector<std::string> Shell::launched() {
    const std::lock_guard lock(g_mutex);
    return g_launched;
}

void Shell::clear_launched() {
    const std::lock_guard lock(g_mutex);
    g_launched.clear();
}

bool Shell::suppressed(const char* what, const fs::path& p) const {
    if (!no_launch()) {
        return false;
    }
    const std::lock_guard lock(g_mutex);
    g_launched.push_back(std::string(what) + " " + fs_util::to_utf8(p));
    return true;
}

void Shell::run_job(std::function<void()> work, ErrorCallback on_error) {
    jobs_.io([work = std::move(work)](std::stop_token) { work(); }, [] {},
             [on_error = std::move(on_error)](const std::string& message) {
                 if (on_error) {
                     on_error(message);
                 }
             });
}

void Shell::open(const fs::path& p, ErrorCallback on_error) {
    if (suppressed("open", p)) {
        return;
    }
    run_job(
        [launcher = launcher_, p] {
            const std::string error = launcher->open_file(p);
            if (!error.empty()) {
                throw std::runtime_error(error);
            }
        },
        std::move(on_error));
}

std::string Shell::file_manager_name(Os os) {
    return os == Os::Mac ? "Finder" : "file manager";
}

void Shell::open_terminal(const fs::path& dir, ErrorCallback on_error) {
    if (suppressed("terminal", dir)) {
        return;
    }
    run_job(
        [launcher = launcher_, dir] {
            const auto command = terminal_command(dir, os::env("TERMINAL"),
                                                  [](const std::string& program) { return os::on_path(program); });
            if (!command) {
                throw std::runtime_error("No terminal application was found. Set the TERMINAL environment variable.");
            }
            const std::string error = launcher->start(*command, dir);
            if (!error.empty()) {
                throw std::runtime_error(error);
            }
        },
        std::move(on_error));
}

namespace {

/// A terminal fileEm knows: how it is told its folder, and how it is given a command to run.
struct KnownTerminal {
    std::string program;
    std::vector<std::string> dir_args;
    /// Put before the command's arguments ("-e", "--"; none for terminals that take them as they are).
    std::vector<std::string> exec_args;
    /// The command as one string (tilix's -e parses it like a shell).
    bool one_string = false;
};

std::vector<KnownTerminal> known_terminals(const std::string& d) {
    return {
        {"x-terminal-emulator", {}, {"-e"}},
        {"gnome-terminal", {"--working-directory=" + d}, {"--"}},
        {"konsole", {"--workdir", d}, {"-e"}},
        {"xfce4-terminal", {"--working-directory=" + d}, {"-x"}},
        {"tilix", {"-w", d}, {"-e"}, true},
        {"kitty", {"--directory", d}, {}},
        {"alacritty", {"--working-directory", d}, {"-e"}},
        {"wezterm", {"start", "--cwd", d}, {"--"}},
        {"foot", {"--working-directory=" + d}, {}},
        {"xterm", {}, {"-e"}},
    };
}

std::string joined_quoted(const std::vector<std::string>& argv) {
    std::string out;
    for (const auto& a : argv) {
        if (!out.empty()) {
            out += ' ';
        }
        out += Shell::sh_quote(a);
    }
    return out;
}

/// An AppleScript string literal's contents.
std::string applescript_escape(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '\\' || c == '"') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else {
            out += c;
        }
    }
    return out;
}

}  // namespace

std::optional<std::vector<std::string>> Shell::terminal_command(const fs::path& dir, const std::string& env_terminal,
                                                                const Installed& installed, Os os) {
    const std::string d = fs_util::to_utf8(dir);
    if (os == Os::Mac) {
        return std::vector<std::string>{"open", "-a", "Terminal", d};  // Java's Shell: always Terminal.app
    }
    if (!env_terminal.empty() && !text::is_blank(env_terminal) && installed(env_terminal)) {
        return std::vector<std::string>{env_terminal};
    }
    for (const auto& t : known_terminals(d)) {
        if (installed(t.program)) {
            std::vector<std::string> command{t.program};
            command.insert(command.end(), t.dir_args.begin(), t.dir_args.end());
            return command;
        }
    }
    return std::nullopt;
}

std::optional<std::vector<std::string>> Shell::terminal_run_command(const fs::path& dir,
                                                                    const std::vector<std::string>& argv,
                                                                    const std::string& env_terminal,
                                                                    const Installed& installed, Os os) {
    const std::string d = fs_util::to_utf8(dir);
    if (os == Os::Mac) {
        // `open -a Terminal` can't pass a command: Terminal's own `do script` types it into a new window's shell
        const std::string line = "cd " + sh_quote(d) + " && " + joined_quoted(argv);
        return std::vector<std::string>{"osascript", "-e", "tell application \"Terminal\" to activate", "-e",
                                        "tell application \"Terminal\" to do script \"" + applescript_escape(line) +
                                            "\""};
    }
    if (!env_terminal.empty() && !text::is_blank(env_terminal) && installed(env_terminal)) {
        std::vector<std::string> command{env_terminal, "-e"};  // the common convention ($TERMINAL -e program args)
        command.insert(command.end(), argv.begin(), argv.end());
        return command;
    }
    for (const auto& t : known_terminals(d)) {
        if (!installed(t.program)) {
            continue;
        }
        std::vector<std::string> command{t.program};
        command.insert(command.end(), t.dir_args.begin(), t.dir_args.end());
        command.insert(command.end(), t.exec_args.begin(), t.exec_args.end());
        if (t.one_string) {
            command.push_back(joined_quoted(argv));
        } else {
            command.insert(command.end(), argv.begin(), argv.end());
        }
        return command;
    }
    return std::nullopt;
}

std::string Shell::sh_quote(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out += c;
        }
    }
    return out + "'";
}

std::string Shell::run_script(const std::string& command, bool has_files) {
    static const std::regex names_arguments(R"(\$\{?([@*]|[1-9]))");
    std::string script = text::strip(command);
    if (has_files && !std::regex_search(script, names_arguments)) {
        script += " \"$@\"";
    }
    return script;
}

std::vector<std::string> Shell::sh_command(const std::string& script, const std::vector<fs::path>& files) {
    std::vector<std::string> argv{"/bin/sh", "-c", script, "fileem"};  // "fileem" is $0, the files $1 …
    for (const auto& f : files) {
        argv.push_back(fs_util::to_utf8(f));
    }
    return argv;
}

std::string Shell::terminal_script(const fs::path& dir, const std::string& command, bool has_files) {
    return "cd -- " + sh_quote(fs_util::to_utf8(dir)) + " || exit 1\n" + run_script(command, has_files) +
           "\nstatus=$?\nprintf '\\n[%s: exit status %s. Press Enter to close.]' fileEm \"$status\"\nread -r _\n";
}

void Shell::run_command(const fs::path& dir, const std::string& command, const std::vector<fs::path>& files,
                        bool in_terminal, ErrorCallback on_error) {
    if (no_launch()) {
        const std::lock_guard lock(g_mutex);
        std::string names;
        for (const auto& f : files) {
            names += (names.empty() ? "" : ", ") + fs_util::to_utf8(f.filename());
        }
        g_launched.push_back("run " + fs_util::to_utf8(dir) + ": " + text::strip(command) +
                             (names.empty() ? "" : " (" + names + ")") + (in_terminal ? " [terminal]" : ""));
        return;
    }
    run_job(
        [launcher = launcher_, dir, command, files, in_terminal] {
            std::vector<std::string> argv;
            if (in_terminal) {
                const auto terminal =
                    terminal_run_command(dir, sh_command(terminal_script(dir, command, !files.empty()), files),
                                         os::env("TERMINAL"), [](const std::string& p) { return os::on_path(p); });
                if (!terminal) {
                    throw std::runtime_error(
                        "No terminal application was found. Set the TERMINAL environment variable.");
                }
                argv = *terminal;
            } else {
                argv = sh_command(run_script(command, !files.empty()), files);
            }
            const std::string error = launcher->start(argv, dir);
            if (!error.empty()) {
                throw std::runtime_error(error);
            }
        },
        std::move(on_error));
}

std::string Shell::show_items_argument(const fs::path& p) {
    return "['" + file_uri(p) + "']";  // file_uri percent-encodes the apostrophe
}

std::vector<std::string> Shell::reveal_mac_command(const fs::path& p) {
    return {"open", "-R", fs_util::to_utf8(p)};
}

void Shell::reveal(const fs::path& p, ErrorCallback on_error) {
    if (suppressed("reveal", p)) {
        return;
    }
    run_job(
        [launcher = launcher_, p] {
            if (os::is_mac()) {
                const std::string error = launcher->start(reveal_mac_command(p), {});
                if (!error.empty()) {
                    throw std::runtime_error(error);
                }
                return;
            }
            const auto shown = launcher->run({"gdbus", "call", "--session", "--dest", "org.freedesktop.FileManager1",
                                              "--object-path", "/org/freedesktop/FileManager1", "--method",
                                              "org.freedesktop.FileManager1.ShowItems", show_items_argument(p), ""},
                                             std::chrono::seconds(5));
            if (shown.started && !shown.timed_out && shown.exit_code == 0) {
                return;
            }
            const fs::path folder = p.has_parent_path() ? p.parent_path() : p;
            const std::string error = launcher->start({"xdg-open", fs_util::to_utf8(folder)}, {});
            if (!error.empty()) {
                throw std::runtime_error(error);
            }
        },
        std::move(on_error));
}

}  // namespace fileem::platform
