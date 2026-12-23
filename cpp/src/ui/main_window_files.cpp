// MainWindow's file commands: new, rename, delete, clipboard, copy and move, archives, running programs.
#include "ui/main_window.h"

#include <QDialog>
#include <QTimer>
#include <chrono>
#include <fstream>
#include <mutex>
#include <system_error>
#include <utility>

#include "core/fs_util.h"
#include "core/theme.h"
#include "platform/clipboard.h"
#include "platform/shell.h"
#include "ui/dialogs.h"
#include "ui/dnd.h"
#include "ui/icon_label.h"
#include "ui/mac_keys.h"
#include "ui/main_window_helpers.h"

namespace fileem::ui {

namespace fs = std::filesystem;

// ---- file commands ----

namespace {

bool exists_nofollow(const fs::path& p) {
    std::error_code ec;
    return fs::symlink_status(p, ec).type() != fs::file_type::not_found && !ec;
}

std::mutex g_name_hook_mutex;
MainWindow::NameJobHook g_name_hook;

/// Runs the test hook, first thing in a name job (before any file-system call).
void name_job_started(const fs::path& p) {
    MainWindow::NameJobHook hook;
    {
        const std::lock_guard lock(g_name_hook_mutex);
        hook = g_name_hook;
    }
    if (hook) {
        hook(p);
    }
}

/// What a New folder / New file / Rename job found: the name taken (the dialog stays open) or an error.
struct NameOutcome {
    bool taken = false;
    std::string error;  // empty: done
};

std::string taken_message(const std::string& name) {
    return "An item named \"" + name + "\" already exists.";
}

}  // namespace

void MainWindow::set_name_job_hook_for_tests(NameJobHook hook) {
    const std::lock_guard lock(g_name_hook_mutex);
    g_name_hook = std::move(hook);
}

ops::Handle MainWindow::run_operation(ops::Kind kind, const std::vector<fs::path>& sources, const fs::path& target,
                                      std::function<void(const ops::Handle&)> finished) {
    if (sources.empty()) {
        return {};
    }
    // the operation ends later (the timer polls it), after the handle is stored here
    auto handle = std::make_shared<ops::Handle>();
    *handle = operations_->run(kind, sources, target,
                               [this, handle, finished = std::move(finished)](const std::set<fs::path>& dirs) {
                                   refresh_dirs(dirs);
                                   if (finished && handle->valid()) {
                                       finished(*handle);
                                   }
                               });
    return *handle;
}

// ---- drag and drop ----

void MainWindow::drop(const std::vector<fs::path>& files, const fs::path& target) {
    // never a dialog inside the drop event: ask once the drag is over
    after_drag(drag::current(), [this, files, target] { move_or_copy(files, target); });
}

void MainWindow::after_drag(DragGesture* source, std::function<void()> then) {
    if (source == nullptr || source->finished()) {
        // a drag from another application only needs the current event to end
        QTimer::singleShot(0, this, std::move(then));
        return;
    }
    // Our own drag: its event loop holds the mouse grab until QDrag::exec returned, and a dialog opened
    // before that takes keys but no mouse clicks (pressing Move did nothing). So wait for the source's
    // end, and ask anyway after a timeout in case it never reports it (the source widget may be gone).
    auto once = std::make_shared<std::function<void()>>(std::move(then));
    const auto run = [this, once] {
        if (*once) {
            auto fn = std::move(*once);
            *once = nullptr;
            QTimer::singleShot(0, this, std::move(fn));  // after the drag's event loop has returned
        }
    };
    connect(source, &DragGesture::done, this, run);
    QTimer::singleShot(drag_done_timeout_, Qt::PreciseTimer, this, run);
}

void MainWindow::move_or_copy(const std::vector<fs::path>& files, const fs::path& target) {
    if (files.empty() || target.empty()) {
        return;
    }
    QDialog* d = dialogs::move_or_copy(this, describe(files), target, [this, files, target](bool move) {
        run_operation(move ? ops::Kind::Move : ops::Kind::Copy, files, target);
    });
    set_dialog_icon(d, operation_icon(ops::Kind::Move));
}

void MainWindow::refresh_dirs(const std::set<fs::path>& dirs) {
    // every tab and tree of both sides that shows one of the folders (the watcher is slow on some systems)
    for (const fs::path& d : dirs) {
        left_->refresh_dir(d);
        right_->refresh_dir(d);
    }
}

void MainWindow::show_created(const fs::path& dir, const fs::path& item) {
    FileTab* t = tab();
    if (t != nullptr && t->current_dir() == dir) {
        t->refresh(item);
    }
    for (ExplorerSide* side : {left_, right_}) {
        for (FileTab* other : side->tabs()) {
            if (other != t && !other->current_dir().empty() && other->current_dir() == dir) {
                other->refresh();
            }
        }
        side->tree().refresh_dir(dir);
    }
}

void MainWindow::new_folder() {
    new_folder_in(tab()->current_dir());
}

void MainWindow::new_folder_in(const fs::path& dir) {
    create_in(dir, true);
}

void MainWindow::new_file_in(const fs::path& dir) {
    create_in(dir, false);
}

void MainWindow::create_in(const fs::path& dir, bool folder) {
    if (dir.empty()) {
        return;
    }
    // the free name, the check and the change touch the file system: in jobs (a hung mount must not freeze the window)
    const fs::path proposal = dir / fs_util::from_utf8(folder ? "New folder" : "New text file.txt");
    QPointer<MainWindow> self(this);
    const auto ask = [self, dir, folder](const std::string& initial) {
        if (!self) {
            return;
        }
        --self->name_jobs_;
        self->ask_new_name(dir, folder, initial);
    };
    ++name_jobs_;
    services_->jobs.io(
        [proposal](std::stop_token) {
            name_job_started(proposal);
            return fs_util::display_name(fs_util::unique_name(proposal, false));
        },
        ask, [ask, proposal](const std::string&) { ask(fs_util::display_name(proposal)); });
}

void MainWindow::ask_new_name(const fs::path& dir, bool folder, const std::string& initial) {
    const std::string title = folder ? "New folder" : "New text file";
    QPointer<MainWindow> self(this);
    dialogs::ask_name_async(
        this, title, folder ? "Folder name:" : "File name:", initial,
        [self, dir, folder, title](const std::string& name, const dialogs::NameDone& done) {
            if (!self) {
                done(std::nullopt);
                return;
            }
            const fs::path created = dir / fs_util::from_utf8(name);
            const auto finish = [self, done, dir, created, name, title](const NameOutcome& r) {
                if (self) {
                    --self->name_jobs_;
                }
                done(r.taken ? std::optional<std::string>(taken_message(name)) : std::nullopt);
                if (!self || r.taken) {
                    return;
                }
                if (r.error.empty()) {
                    self->show_created(dir, created);
                } else {
                    dialogs::error(self, title, "Cannot create \"" + name + "\":\n" + r.error);
                }
            };
            ++self->name_jobs_;
            self->services_->jobs.io(
                [created, folder](std::stop_token) {
                    name_job_started(created);
                    NameOutcome r;
                    if (exists_nofollow(created)) {
                        r.taken = true;
                        return r;
                    }
                    std::error_code ec;
                    bool ok = false;
                    if (folder) {
                        ok = fs::create_directory(created, ec);
                    } else {
                        std::ofstream out(created, std::ios::binary | std::ios::app);
                        ok = static_cast<bool>(out);
                        if (!ok) {
                            ec = std::make_error_code(std::errc::permission_denied);
                        }
                    }
                    if (!ok) {
                        r.error = ec ? ec.message() : "it exists";
                    }
                    return r;
                },
                finish, [finish](const std::string& message) { finish(NameOutcome{false, message}); });
        });
}

void MainWindow::rename_selection() {
    const std::vector<fs::path> sel = tab()->selected_paths();
    if (sel.size() == 1) {
        rename(sel[0]);
    }
}

void MainWindow::rename(const fs::path& src, std::function<void(const fs::path&, const fs::path&)> on_renamed,
                        QWidget* owner) {
    const std::string old_name = fs_util::display_name(src);
    QPointer<QWidget> over(owner != nullptr ? owner : this);
    QPointer<MainWindow> self(this);
    dialogs::ask_name_async(
        over, "Rename", "New name:", old_name,
        [self, src, old_name, over, on_renamed = std::move(on_renamed)](const std::string& name,
                                                                         const dialogs::NameDone& done) {
            if (!self || name == old_name) {
                done(std::nullopt);
                return;
            }
            const fs::path target = src.parent_path() / fs_util::from_utf8(name);
            const auto finish = [self, done, src, target, old_name, name, over, on_renamed](const NameOutcome& r) {
                if (self) {
                    --self->name_jobs_;
                }
                done(r.taken ? std::optional<std::string>(taken_message(name)) : std::nullopt);
                if (!self || r.taken) {
                    return;
                }
                self->renamed(src, target, old_name, r.error, over ? over.data() : self.data(), on_renamed);
            };
            ++self->name_jobs_;
            // Windows: a watched folder inside (a tab's, an open tree branch's) blocks the rename; released in the job
            // and given back there (watching the folders again touches the file system too)
            self->services_->jobs.io(
                [src, target, name](std::stop_token) {
                    name_job_started(src);
                    NameOutcome r;
                    std::error_code ec;
                    const bool exists = exists_nofollow(target);
                    const bool same = exists && fs::equivalent(src, target, ec);
                    if (exists && !same) {
                        r.taken = true;
                        return r;
                    }
                    if (same) {
                        // a case-only rename on a case-insensitive file system: through a free name
                        const fs::path tmp =
                            fs_util::unique_name(src.parent_path() / fs_util::from_utf8(name + ".renaming"), false);
                        fs::rename(src, tmp, ec);
                        if (!ec) {
                            fs::rename(tmp, target, ec);
                        }
                    } else {
                        fs::rename(src, target, ec);
                    }
                    if (ec) {
                        r.error = ec.message();
                    }
                    return r;
                },
                finish, [finish](const std::string& message) { finish(NameOutcome{false, message}); });
        });
}

void MainWindow::renamed(const fs::path& src, const fs::path& target, const std::string& old_name,
                         const std::string& error, QWidget* parent,
                         const std::function<void(const fs::path&, const fs::path&)>& on_renamed) {
    services_->watcher.note("rename " + fs_util::to_utf8(src) + ": " + (error.empty() ? "ok" : error));
    if (!error.empty()) {
        dialogs::error(parent, "Rename", "Cannot rename \"" + old_name + "\":\n" + error);
        return;
    }
    // tabs (of both sides) inside a renamed folder follow it, and so do the bookmarks
    for (ExplorerSide* side : {left_, right_}) {
        for (FileTab* t : side->tabs()) {
            const fs::path cur = t->current_dir();
            if (!cur.empty() && fs_util::is_same_or_inside(cur, src)) {
                t->navigate_to(cur == src ? target : target / cur.lexically_relative(src));
            }
        }
    }
    bookmarks_->relocate(src, target);
    show_created(src.parent_path(), target);
    if (on_renamed) {
        on_renamed(src, target);
    }
}

void MainWindow::delete_selection(bool permanent) {
    delete_paths(tab()->selected_paths(), permanent);
}

void MainWindow::delete_paths(const std::vector<fs::path>& paths, bool permanent, QWidget* owner,
                              std::function<void()> ended) {
    if (paths.empty()) {
        return;
    }
    const bool trash = !permanent && services_->trash && services_->trash->supported();
    const std::string what = describe(paths);
    const std::string question =
        trash ? "Move " + what + " to the Trash?" : "Permanently delete " + what + "?\n\nThis cannot be undone.";
    QDialog* d = dialogs::confirm(owner != nullptr ? owner : this, trash ? "Move to Trash" : "Delete permanently", question,
                     trash ? "Move to Trash" : "Delete", [this, paths, trash, ended = std::move(ended)] {
                         run_operation(trash ? ops::Kind::Trash : ops::Kind::Delete, paths, {},
                                       [ended](const ops::Handle&) {
                                           if (ended) {
                                               ended();
                                           }
                                       });
                     });
    set_dialog_icon(d, operation_icon(trash ? ops::Kind::Trash : ops::Kind::Delete));
}

void MainWindow::clipboard_put(bool cut) {
    clipboard_put(tab()->selected_paths(), cut);
}

void MainWindow::clipboard_put(const std::vector<fs::path>& paths, bool cut) {
    if (!paths.empty()) {
        services_->clipboard.put(paths, cut);
    }
}

void MainWindow::paste() {
    paste_into(tab()->current_dir());
}

void MainWindow::paste_into(const fs::path& target) {
    const std::vector<fs::path> files = services_->clipboard.files();
    if (files.empty() || target.empty()) {
        return;
    }
    const bool move = services_->clipboard.is_cut();
    run_operation(move ? ops::Kind::Move : ops::Kind::Copy, files, target);
    if (move) {
        services_->clipboard.clear_after_move();
    }
}

void MainWindow::duplicate(const std::vector<fs::path>& paths) {
    if (!paths.empty() && paths[0].has_parent_path()) {
        run_operation(ops::Kind::Copy, paths, paths[0].parent_path());
    }
}

bool MainWindow::busy() const {
    return left_->busy() || right_->busy() || operations_running() || name_jobs_ > 0;
}

// ---- commands the menus use ----

void MainWindow::compress(const std::vector<fs::path>& paths) {
    if (paths.empty() || !paths[0].has_parent_path()) {
        return;
    }
    const fs::path dir = paths[0].parent_path();
    run_operation(ops::Kind::Compress, paths, dir, [this, dir](const ops::Handle& op) {
        if (op.state() == ops::State::Succeeded && op.result()) {
            show_created(dir, *op.result());
        }
    });
}

void MainWindow::extract(const fs::path& archive, bool to_folder) {
    if (!archive.has_parent_path()) {
        return;
    }
    const fs::path dir = archive.parent_path();
    run_operation(to_folder ? ops::Kind::ExtractToFolder : ops::Kind::Extract, {archive}, dir,
                  [this, dir](const ops::Handle& op) {
                      if (op.state() == ops::State::Succeeded && op.result()) {
                          show_created(dir, *op.result());
                      }
                  });
}

void MainWindow::extract_entries(const fs::path& archive, const std::vector<std::string>& entries,
                                 const fs::path& target) {
    if (entries.empty() || target.empty()) {
        return;
    }
    auto handle = std::make_shared<ops::Handle>();
    *handle = operations_->run(
        ops::Kind::Extract, {archive}, target,
        [this, handle, target](const std::set<fs::path>& dirs) {
            refresh_dirs(dirs);
            if (handle->valid() && handle->state() == ops::State::Succeeded && handle->result()) {
                show_created(target, *handle->result());
            }
        },
        [entries](ops::FileOperation& op) { op.set_archive_entries(entries); });
}

void MainWindow::copy_paths(const std::vector<fs::path>& paths) {
    std::vector<std::string> lines;
    for (const fs::path& p : paths) {
        lines.push_back(fs_util::to_utf8(p));
    }
    services_->clipboard.put_text(platform::clipboard::paths_text(lines));
}

void MainWindow::open_terminal(const fs::path& dir) {
    if (!dir.empty()) {
        services_->shell.open_terminal(dir, [this](const std::string& m) { dialogs::error(this, "Open in terminal", m); });
    }
}

void MainWindow::run_command(const fs::path& dir, const std::vector<fs::path>& files) {
    if (dir.empty()) {
        return;
    }
    std::string message = "Runs in " + fs_util::to_utf8(dir) + " with /bin/sh.";
    if (!files.empty()) {
        message += files.size() == 1 ? " The selected item is passed as \"$@\"" :
                                       " The " + std::to_string(files.size()) + " selected items are passed as \"$@\"";
        message += " (added at the end unless the command uses $@ or $1 …).";
    }
    dialogs::ask_command(this, message, run_history_->items(), services_->session->get_bool("run.terminal", false),
                         [this, dir, files](const std::string& command, bool in_terminal) {
                             run_history_->add(command);
                             services_->session->put_bool("run.terminal", in_terminal);
                             services_->shell.run_command(dir, command, files, in_terminal,
                                                          [this](const std::string& m) {
                                                              dialogs::error(this, "Run command", m);
                                                          });
                         });
}

void MainWindow::reveal(const fs::path& p) {
    services_->shell.reveal(p, [this](const std::string& m) {
        dialogs::error(this, "Show in " + platform::Shell::file_manager_name(), m);
    });
}

}  // namespace fileem::ui
