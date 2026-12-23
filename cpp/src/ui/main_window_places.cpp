// MainWindow's bookmarks, recent files and drives (ejecting them too).
#include "ui/main_window.h"

#include <QTimer>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <utility>

#include "core/fs_util.h"
#include "core/os.h"
#include "core/theme.h"
#include "platform/recent_system.h"
#include "ui/base64_window.h"
#include "ui/bookmarks_window.h"
#include "ui/dialogs.h"
#include "ui/dnd.h"
#include "ui/main_window_helpers.h"
#include "ui/mdi.h"

namespace fileem::ui {

namespace fs = std::filesystem;

namespace {

bool on_any(const fs::path& dir, const std::vector<fs::path>& roots) {
    return !dir.empty() && std::any_of(roots.begin(), roots.end(),
                                       [&](const fs::path& r) { return fs_util::is_same_or_inside(dir, r); });
}

}  // namespace

// ---- bookmarks and tools ----

void MainWindow::toggle_bookmark(const fs::path& dir) {
    if (dir.empty()) {
        return;
    }
    if (bookmarks_->contains(dir)) {
        bookmarks_->remove(dir);
    } else {
        bookmarks_->add(dir);
    }
}

void MainWindow::rename_bookmark(const fs::path& dir, QWidget* owner) {
    const auto b = bookmarks_->find(dir);
    if (!b) {
        return;
    }
    dialogs::ask_text(owner != nullptr ? owner : this, "Rename bookmark", "Name:", b->name,
                      [this, dir](const std::string& name) { bookmarks_->rename(dir, name); });
}

void MainWindow::open_bookmark(const fs::path& dir) {
    FileTab* t = tab();
    t->navigate_to(dir);
    activateWindow();
    t->focus_table();
}

BookmarksWindow* MainWindow::bookmarks_window() const {
    return bookmarks_window_.data();
}

Base64Window* MainWindow::base64_window() const {
    return base64_window_.data();
}

Base64Window* MainWindow::open_base64() {
    if (!base64_window_) {
        base64_window_ = new Base64Window(this);
    }
    base64_window_->show();
    base64_window_->raise();
    base64_window_->activateWindow();
    return base64_window_;
}

BookmarksWindow* MainWindow::manage_bookmarks() {
    if (!bookmarks_window_) {
        bookmarks_window_ = new BookmarksWindow(*this, *services_, *bookmarks_);
    }
    bookmarks_window_->show();
    bookmarks_window_->raise();
    bookmarks_window_->activateWindow();
    return bookmarks_window_;
}

void MainWindow::update_bookmark_button() {
    QAction* a = toolbar_action(QStringLiteral("bookmark"));
    if (a == nullptr) {
        return;
    }
    const FileTab* t = tab();
    const bool marked = t != nullptr && !t->current_dir().empty() && bookmarks_ != nullptr &&
                        bookmarks_->contains(t->current_dir());
    const mdi::Name icon = marked ? mdi::Name("mdi2b-bookmark") : mdi::Name("mdi2b-bookmark-outline");
    a->setIcon(mdi::toolbar_icon(icon));
    a->setToolTip(marked ? QStringLiteral("Remove bookmark (Ctrl+D)") : QStringLiteral("Bookmark this folder (Ctrl+D)"));
    mark_icon(toolbar_, a, icon);
}

void MainWindow::bookmarks_changed() {
    if (left_ == nullptr) {
        return;  // going away
    }
    update_bookmark_button();
    std::vector<std::pair<fs::path, std::string>> items;
    for (const Bookmark& b : bookmarks_->items()) {
        items.emplace_back(b.path, b.name);
    }
    left_->tree().sync_bookmarks(items);
    right_->tree().sync_bookmarks(items);
    if (bookmarks_window_) {
        bookmarks_window_->reload();
    }
}

namespace {
std::int64_t now_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
}  // namespace

void MainWindow::run_recent_command(const std::string& id, ExplorerSide* side, const fs::path& file) {
    if (id == "recent-clear") {
        recent_->clear(now_seconds());
        recent_changed();
        return;
    }
    if (file.empty()) {
        return;
    }
    if (side != nullptr) {
        set_active_side(side);
    }
    if (id == "recent-open") {
        open_file(file, [this, file](const std::string& m) {
            dialogs::error(this, "Open", "Cannot open " + fs_util::to_utf8(file.filename()) + ":\n" + m);
        });
    } else if (id == "recent-show") {
        tab()->show_item(file);
    } else if (id == "terminal") {
        open_terminal(file.parent_path());
    } else if (id == "recent-remove") {
        recent_->remove(file);
        recent_changed();
    } else {
        run_common_command(id, {file});  // Copy path, Properties
    }
}

void MainWindow::recent_changed() {
    if (left_ == nullptr) {
        return;  // going away
    }
    const std::vector<fs::path> shown = recent_->merged(system_recent_);
    left_->tree().sync_recent(shown);
    right_->tree().sync_recent(shown);
}

void MainWindow::load_system_recent() {
    if (recent_reading_) {
        return;  // one read at a time
    }
    recent_reading_ = true;
    QPointer<MainWindow> self(this);
    recent_job_ = services_->jobs.io([](std::stop_token) { return platform::recent_system::read(); },
                                     [self](std::vector<RecentEntry> entries) {
                                         if (!self) {
                                             return;
                                         }
                                         self->recent_reading_ = false;
                                         if (entries != self->system_recent_) {
                                             self->system_recent_ = std::move(entries);
                                             self->recent_changed();
                                         }
                                     },
                                     [self](const std::string&) {  // no list: the section keeps fileEm's own
                                         if (self) {
                                             self->recent_reading_ = false;
                                         }
                                     });
}

void MainWindow::open_file(const fs::path& file, std::function<void(const std::string&)> on_error) {
    services_->shell.open(file, std::move(on_error));
    recent_->add(file, now_seconds());
    recent_changed();
}

// ---- drives ----

void MainWindow::start_volumes(platform::volumes::VolumeMonitor::Lister lister, std::chrono::milliseconds interval) {
    volumes_.reset();  // a poll in flight never reports
    volumes_ = std::make_unique<platform::volumes::VolumeMonitor>(services_->jobs, std::move(lister), interval);
    volumes_->start([this](const std::vector<platform::Volume>& vols) {
        left_->tree().sync_volumes(vols);
        right_->tree().sync_volumes(vols);
    });
}

void MainWindow::set_volume_lister(platform::volumes::VolumeMonitor::Lister lister, std::chrono::milliseconds interval) {
    start_volumes(std::move(lister), interval);
}

bool MainWindow::is_ejecting(const fs::path& root) const {
    return ejecting_.count(root) > 0;
}

bool MainWindow::on_ejecting_drive(const fs::path& dir) const {
    return on_any(dir, std::vector<fs::path>(ejecting_.begin(), ejecting_.end()));
}

void MainWindow::ejecting_changed() {
    if (left_ != nullptr) {
        left_->tree().ejecting_changed();
        right_->tree().ejecting_changed();
    }
}

void MainWindow::eject_finished(const std::vector<fs::path>& roots) {
    for (const fs::path& r : roots) {
        ejecting_.erase(r);
    }
    ejecting_changed();
}

void MainWindow::eject(const fs::path& root, const std::string& label) {
    if (root.empty() || is_ejecting(root)) {
        return;
    }
    ejecting_.insert(root);
    ejecting_changed();
    eject_jobs_.erase(std::remove_if(eject_jobs_.begin(), eject_jobs_.end(), [](const JobHandle& j) { return j.finished(); }),
                      eject_jobs_.end());
    const std::shared_ptr<DriveEjector> ejector = ejector_;
    const auto failed = [this, label](const std::vector<fs::path>& roots, const std::string& reason) {
        eject_finished(roots);
        dialogs::error(this, "Eject", "Cannot eject \"" + label + "\":\n" + reason);
    };
    eject_jobs_.push_back(services_->jobs.io(
        [ejector, root](std::stop_token) {
            std::vector<fs::path> roots = ejector->drive(root);
            if (roots.empty()) {
                roots.push_back(root);
            }
            return roots;
        },
        [this, root, label, ejector, failed](std::vector<fs::path> roots) {
            for (const ops::Handle& op : operations_->running()) {
                bool uses = on_any(op.target_dir(), roots);
                for (const fs::path& src : op.sources()) {
                    uses = uses || on_any(src, roots);
                }
                if (uses) {
                    eject_finished({root});
                    dialogs::error(this, "Eject",
                                   "\"" + label +
                                       "\" is in use by a running file operation.\nWait for it to finish or cancel it, "
                                       "then try again.");
                    return;
                }
            }
            ejecting_.insert(roots.begin(), roots.end());
            ejecting_changed();  // the trees stop watching there
            std::vector<QPointer<FileTab>> leaving;
            for (ExplorerSide* side : {left_, right_}) {
                for (FileTab* t : side->tabs()) {
                    if (on_any(t->current_dir(), roots)) {
                        t->navigate_to(os::home());  // an open folder (its listing, its watch) keeps the drive busy
                        leaving.emplace_back(t);
                    }
                }
            }
            when_left(std::move(leaving), roots, 50, [this, roots, label, ejector, failed] {
                eject_jobs_.push_back(services_->jobs.io(
                    [ejector, roots](std::stop_token stop) {
                        ejector->eject(roots, stop);
                        return true;
                    },
                    [this, roots, label](bool) {
                        eject_finished(roots);
                        volumes_->poll_now();
                        std::string what;
                        if (roots.size() == 1) {
                            what = "\"" + label + "\"";
                        } else {
                            for (const fs::path& r : roots) {
                                what += (what.empty() ? "" : " and ") + ("\"" + fs_util::display_name(r) + "\"");
                            }
                            what = "The drive with " + what;
                        }
                        dialogs::info(this, "Eject", what + " can now be safely removed.");
                    },
                    [roots, failed](const std::string& reason) { failed(roots, reason); }));
            });
        },
        [root, failed](const std::string& reason) { failed({root}, reason); }));
}

void MainWindow::when_left(std::vector<QPointer<FileTab>> tabs, std::vector<fs::path> roots, int tries,
                           std::function<void()> then) {
    const bool gone = std::none_of(tabs.begin(), tabs.end(),
                                   [&](const QPointer<FileTab>& t) { return t && on_any(t->current_dir(), roots); });
    if (gone || tries <= 0) {
        then();
        return;
    }
    QTimer::singleShot(100, this, [this, tabs = std::move(tabs), roots = std::move(roots), tries, then = std::move(then)] {
        when_left(tabs, roots, tries - 1, then);
    });
}

}  // namespace fileem::ui
