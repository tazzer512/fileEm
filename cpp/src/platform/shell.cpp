#include "platform/shell.h"

#include <atomic>
#include <mutex>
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
    return os == Os::Windows ? "Explorer" : os == Os::Mac ? "Finder" : "file manager";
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

std::optional<std::vector<std::string>> Shell::terminal_command(const fs::path& dir, const std::string& env_terminal,
                                                                const Installed& installed, Os os) {
    const std::string d = fs_util::to_utf8(dir);
    if (os == Os::Windows) {
        if (installed("wt.exe")) {
            return std::vector<std::string>{"wt.exe", "-d", windows_terminal_escape(d)};
        }
        return std::vector<std::string>{"cmd.exe", "/c", "start", "cmd.exe"};
    }
    if (os == Os::Mac) {
        return std::vector<std::string>{"open", "-a", "Terminal", d};  // Java's Shell: always Terminal.app
    }
    if (!env_terminal.empty() && !text::is_blank(env_terminal) && installed(env_terminal)) {
        return std::vector<std::string>{env_terminal};
    }
    const std::vector<std::pair<std::string, std::vector<std::string>>> known = {
        {"x-terminal-emulator", {}},
        {"gnome-terminal", {"--working-directory=" + d}},
        {"konsole", {"--workdir", d}},
        {"xfce4-terminal", {"--working-directory=" + d}},
        {"tilix", {"-w", d}},
        {"kitty", {"--directory", d}},
        {"alacritty", {"--working-directory", d}},
        {"wezterm", {"start", "--cwd", d}},
        {"foot", {"--working-directory=" + d}},
        {"xterm", {}},
    };
    for (const auto& [program, args] : known) {
        if (installed(program)) {
            std::vector<std::string> command{program};
            command.insert(command.end(), args.begin(), args.end());
            return command;
        }
    }
    return std::nullopt;
}

std::string Shell::windows_terminal_escape(const std::string& arg) {
    std::string out;
    for (const char c : arg) {
        if (c == ';') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

std::string Shell::show_items_argument(const fs::path& p) {
    return "['" + file_uri(p) + "']";  // file_uri percent-encodes the apostrophe
}

std::string Shell::reveal_command_line(const fs::path& p) {
    return "explorer.exe /select,\"" + fs_util::to_utf8(p) + "\"";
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
            if (os::is_windows()) {
                const std::string error = launcher->start_command_line(reveal_command_line(p));
                if (!error.empty()) {
                    throw std::runtime_error(error);
                }
                return;
            }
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
