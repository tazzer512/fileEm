// MainWindow's session, closing its windows and ending the process.
#include "ui/main_window.h"

#include <QCloseEvent>
#include <QDialog>
#include <algorithm>
#include <chrono>

#include "ui/base64_window.h"
#include "ui/bookmarks_window.h"
#include "ui/dialogs.h"
#include "ui/dnd.h"
#include "ui/mac_keys.h"
#include "ui/preview_window.h"
#include "ui/properties_window.h"
#include "ui/search_window.h"

namespace fileem::ui {

namespace fs = std::filesystem;

// ---- session ----

void MainWindow::collect_session() {
    Session& s = *services_->session;
    s.put_bool("window.maximized", isMaximized());
    if (!isMaximized() && !isMinimized()) {
        s.put_double("window.x", x());
        s.put_double("window.y", y());
        s.put_double("window.w", width());
        s.put_double("window.h", height());
    }
    s.put_bool("showHidden", show_hidden_);
    s.put_bool("dual", dual_);
    remember_theme();
    if (dual_ && !sides_split_pending_) {
        const QList<int> sizes = sides_->sizes();
        if (sizes.size() == 2 && sizes[0] + sizes[1] > 0) {
            s.put_double("split.sides", static_cast<double>(sizes[0]) / (sizes[0] + sizes[1]));
        }
    }
    preview_->save(s);
    if (outer_->count() > 1 && !preview_split_pending_) {
        const QList<int> sizes = outer_->sizes();
        if (sizes.size() == 2 && sizes[0] + sizes[1] > 0) {
            s.put_double("split.preview", static_cast<double>(sizes[0]) / (sizes[0] + sizes[1]));
        }
    }
    left_->save(s);
    right_->save(s);
}

void MainWindow::save_session() {
    collect_session();
    services_->session->save();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!discard_edits_confirmed_ && preview_->has_unsaved_edits()) {
        // the quick edit in the preview is never dropped without asking
        event->ignore();
        dialogs::confirm(this, "Unsaved changes",
                         "Your changes to " + (preview_->shown() ? preview_->shown()->name() : std::string("a file")) +
                             " in the preview are not saved.\n\nDiscard them and quit?",
                         "Discard and quit", [this] {
                             discard_edits_confirmed_ = true;
                             preview_->pane().discard_edit();
                             close();
                         });
        return;
    }
    if (!quit_confirmed_ && operations_running()) {
        event->ignore();
        if (!stopping_) {
            ask_quit_with_operations();
        }
        return;
    }
    save_session();
    close_satellite_windows();
    QMainWindow::closeEvent(event);
}

void MainWindow::close_satellite_windows() {
    // top-level windows of their own (so dialogs on this window never block them): they go with it
    for (const QPointer<PropertiesWindow>& p : properties_) {
        if (p) {
            p->close();
        }
    }
    for (const QPointer<SearchWindow>& w : searches_) {
        if (w) {
            w->close();
        }
    }
    if (bookmarks_window_) {
        bookmarks_window_->close();
    }
    if (base64_window_) {
        base64_window_->close();
    }
    operations_->hide_progress();
    preview_->hide_for_exit();
}

void MainWindow::prepare_abandon() {
    autosave_->stop();
    autosave_->wait_for_tick_write();
}

void MainWindow::ask_quit_with_operations() {
    const std::size_t n = operations_->running_count();
    const std::string what = n == 1 ? "An operation is" : std::to_string(n) + " operations are";
    quit_dialog_ = dialogs::confirm(
        this, "Operations running",
        what + " still running.\n\nStop " + (n == 1 ? "it" : "them") +
            " and quit? Files already copied or moved stay where they are; nothing is left half-written.",
        "Stop and quit", [this] {
            stopping_ = true;
            centralWidget()->setEnabled(false);
            setWindowTitle(QStringLiteral("Stopping operations\u2026 \u2014 fileEm"));
            operations_->cancel_all(quit_timeout_, [this](bool all_stopped) {
                // an operation that ignored the cancel is left behind (see operations_abandoned)
                abandoned_ = !all_stopped;
                quit_confirmed_ = true;
                close();
            });
        });
}

// ---- ending the process ----

void MainWindow::terminate() {
    if (quit_confirmed_) {
        return;
    }
    save_session();  // first, whatever happens next
    if (quit_dialog_) {
        quit_dialog_->reject();  // the question is moot; a "Stop and quit" after it must not stretch the bound
    }
    const auto finish = [this](bool all_stopped) {
        abandoned_ = !all_stopped;
        quit_confirmed_ = true;
        close();
    };
    if (operations_running()) {
        stopping_ = true;
        centralWidget()->setEnabled(false);
        // they clean their temp files up first; also while the user's own "Stop and quit" waits (re-armed: 3 s)
        // one bound for all signals: a later one re-arms with what is left of the first deadline
        const auto now = std::chrono::steady_clock::now();
        if (!terminate_deadline_) {
            terminate_deadline_ = now + terminate_timeout_;
        }
        operations_->cancel_all(
            std::max(std::chrono::milliseconds(0),
                     std::chrono::duration_cast<std::chrono::milliseconds>(*terminate_deadline_ - now)),
            finish);
    } else {
        finish(true);
    }
}

void MainWindow::end_session() {
    save_session();  // only: the session end can still be cancelled by the user or another program
}

}  // namespace fileem::ui
