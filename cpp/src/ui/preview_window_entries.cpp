// PreviewWindow: showing and unpacking the files inside an archive.
#include "ui/preview_window.h"

#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "core/archive_tree.h"
#include "core/docx.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "core/iwork.h"
#include "core/model3mf.h"
#include "core/outlook_msg.h"
#include "core/preview_lines.h"
#include "core/syntax.h"
#include "core/text.h"
#include "core/x509.h"
#include "ops/archive_formats.h"
#include "ops/archive_listing.h"
#include "ops/zip_entries.h"
#include "ui/archive_view.h"
#include "ui/dialogs.h"
#include "ui/hang_log.h"
#include "ui/icon_label.h"
#include "ui/operation_ui.h"
#include "ui/preview_load.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

using preview_load::EntryLoaded;
using preview_load::kMaxEntryBytes;

namespace {

/// How long an entry's job waits for the stopped one before it. That one ends in no time, unless it is stuck in the
/// kernel (a dead mount): the next entry, maybe of another archive, doesn't wait for that.
constexpr std::chrono::milliseconds kEntryTurnWait{2000};

}  // namespace

// ---- an archive's entries ----

void PreviewWindow::load_entry(std::optional<std::size_t> node, preview::ViewAs view_as) {
    entry_node_ = node;
    entry_load_.cancel();
    entry_load_ = JobHandle();
    entry_loading_ = false;
    entry_progress_.stop();
    const auto gen = entry_generation_.next();
    ArchiveView* view = pane_->archive_view();
    const auto tree = view->tree();
    if (!node || !tree || *node >= tree->nodes.size() || !shown_ || kind_ != preview::Kind::Archive) {
        view->show_entry_message(QStringLiteral("Select a file to preview it."));
        return;
    }
    const archive_tree::Node& n = tree->nodes[*node];
    const std::string size = n.size ? formats::size(*n.size) : std::string();
    if (n.entry.empty() || n.directory) {
        const std::size_t count = n.children.size();
        view->show_entry_message(qstr(n.name + "\nFolder · " + formats::count(static_cast<std::int64_t>(count)) +
                                      (count == 1 ? " item" : " items")));
        return;
    }
    if (n.link) {
        view->show_entry_message(qstr(n.name + "\nA link: it has no content of its own to show."));
        return;
    }
    if (n.encrypted) {
        view->show_entry_message(qstr(n.name + "\nEncrypted: fileEm can't open password-protected entries."));
        return;
    }
    if (n.size && *n.size > static_cast<std::int64_t>(kMaxEntryBytes)) {
        view->show_entry_message(qstr(n.name + "\n" + size + ": too big to preview inside the archive."));
        return;
    }
    view->show_entry_message(QStringLiteral("Loading…"));
    entry_loading_ = true;
    entry_read_ = std::make_shared<std::atomic<std::uint64_t>>(0);
    entry_progress_.start();
    Loader hook = load_hook();
    // the job copies what it needs: never this window
    const fs::path archive = shown_->path();
    const std::string entry = n.entry;
    HangLog::doing("preview " + fs_util::to_utf8(archive) + " : " + entry);
    const std::string name = n.name;
    entry_load_ = services_.jobs.io(
        [archive, entry, name, view_as, count = entry_read_, turn = entry_turn_,
         hook = std::move(hook)](std::stop_token stop) -> EntryLoaded {
            EntryLoaded out;
            // one at a time: walking through a solid archive's files must not unpack it many times at once
            std::unique_lock mine(*turn, std::defer_lock);
            for (const auto until = std::chrono::steady_clock::now() + kEntryTurnWait;
                 !mine.try_lock_for(std::chrono::milliseconds(20)) && std::chrono::steady_clock::now() < until;) {
                check_cancelled(stop);
            }
            check_cancelled(stop);
            if (hook) {
                hook(archive / fs_util::from_utf8(entry), stop);
            }
            const auto bytes = ops::archive_listing::read_entry(archive, entry, kMaxEntryBytes, stop, count.get());
            if (!bytes) {
                out.message = name + "\nToo big to preview inside the archive.";
                return out;
            }
            return preview_load::load_entry(archive, entry, *bytes, view_as, stop);
        },
        [this, gen](EntryLoaded loaded) {
            if (!entry_generation_.is_current(gen)) {
                return;
            }
            entry_loading_ = false;
            entry_progress_.stop();
            ArchiveView* v = pane_->archive_view();
            if (!loaded.image.isNull()) {
                v->show_entry_image(loaded.image);
            } else if (loaded.text) {
                v->show_entry_text(qstr(*loaded.text));
            } else {
                v->show_entry_message(qstr(loaded.message), loaded.offer);
            }
        },
        [this, gen, name](const std::string& error) {
            if (entry_generation_.is_current(gen)) {
                entry_loading_ = false;
                entry_progress_.stop();
                pane_->archive_view()->show_entry_message(qstr(name + "\nCannot read it: " + error));
            }
        });
}

/// The name of the entry shown, or nothing.
std::string PreviewWindow::entry_name() const {
    const auto tree = pane_->archive_view()->tree();
    return tree && entry_node_ && *entry_node_ < tree->nodes.size() ? tree->nodes[*entry_node_].name : std::string();
}

void PreviewWindow::show_entry_progress() {
    if (!entry_loading_ || !entry_read_) {
        entry_progress_.stop();
        return;
    }
    const std::uint64_t read = entry_read_->load();
    std::string text = entry_name() + "\nLoading\xE2\x80\xA6";
    if (read > 0) {
        // everything packed together with it before it has to be unpacked first
        text += " (" + formats::size(static_cast<std::int64_t>(read)) + " of the archive read)";
    }
    pane_->archive_view()->show_entry_progress(qstr(text));
}

void PreviewWindow::stop_entry() {
    if (!entry_loading_) {
        return;
    }
    entry_load_.cancel();
    entry_load_ = JobHandle();
    entry_generation_.next();
    entry_loading_ = false;
    entry_progress_.stop();
    pane_->archive_view()->show_entry_stopped(qstr(entry_name() + "\nCancelled."));
}

void PreviewWindow::extract_entries(const std::vector<std::string>& paths, bool choose) {
    if (!shown_ || kind_ != preview::Kind::Archive || paths.empty() || !host_.extract_entries) {
        return;
    }
    const fs::path archive = shown_->path();
    if (!choose) {
        host_.extract_entries(archive, paths, archive.parent_path());
        return;
    }
    // the window the pane is in: the main window while docked (this window is hidden then)
    QWidget* owner = pane_->window();
    const std::string what = paths.size() == 1 ? "\"" + paths.front() + "\"" : std::to_string(paths.size()) + " items";
    QDialog* d = dialogs::ask_target(
        owner, "Extract", "Extract " + what + " to:", fs_util::to_utf8(archive.parent_path()),
        [this, owner = QPointer<QWidget>(owner), archive, paths](const std::string& typed) {
            const fs::path target = fs_util::from_utf8(typed);
            if (!target.is_absolute()) {
                dialogs::error(owner, "Extract", "Name the folder with its whole path:\n" + typed);
                return;
            }
            // checked, and made when it isn't there yet, in a job: the folder may be on a mount that hangs
            target_job_ = services_.jobs.io(
                [target](std::stop_token) {
                    std::error_code ec;
                    if (!fs::is_directory(target, ec)) {
                        fs::create_directories(target, ec);
                        if (ec) {
                            return ec.message();
                        }
                    }
                    return std::string();
                },
                [this, owner, archive, paths, target](const std::string& problem) {
                    if (!problem.empty()) {
                        dialogs::error(owner, "Extract",
                                       "Cannot make the folder " + fs_util::to_utf8(target) + ":\n" + problem);
                    } else if (host_.extract_entries) {
                        host_.extract_entries(archive, paths, target);
                    }
                },
                [owner, target](const std::string& error) {
                    dialogs::error(owner, "Extract", "Cannot open the folder " + fs_util::to_utf8(target) + ":\n" + error);
                });
        });
    set_dialog_icon(d, operation_icon(ops::Kind::Extract));
}

}  // namespace fileem::ui
