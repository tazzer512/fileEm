#pragma once
// Starts file operations for a window: the registry of running operations,
// the 350 ms before a progress row appears, and what happens when one ends (the folders it touched
// are handed to the owner, errors are listed). A name conflict is asked inside the operation's row
// of the progress window (askInProgressRow): the operation's thread waits for the answer, the UI
// thread never blocks, no modal dialog.

#include <QObject>
#include <QTimer>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ui/mdi.h"
#include "ops/file_operation.h"
#include "ui/services.h"

class QWidget;

namespace fileem::ui {

class ProgressWindow;
struct Conflict;

class OperationUi : public QObject {
    Q_OBJECT

public:
    /// What an operation changed: the folders whose contents differ (its target and the sources' parents).
    using Done = std::function<void(const std::set<std::filesystem::path>&)>;
    /// An operation still running after this long gets a row in the progress window.
    static constexpr std::chrono::milliseconds kRowDelay{350};

    OperationUi(Services& services, QWidget* owner);
    ~OperationUi() override;

    /// Builds and starts an operation (Trash uses the services' backend). `target` is empty for
    /// Delete and Trash.
    /// `configure` (may be empty) sets the operation up before it starts (the entries of an archive to extract).
    ops::Handle run(ops::Kind kind, std::vector<std::filesystem::path> sources, std::filesystem::path target,
                    Done on_done, const std::function<void(ops::FileOperation&)>& configure = nullptr);
    /// Starts an already built operation (tests pass one with their own seams).
    ops::Handle start(ops::FileOperation& op, Done on_done);

    /// Operations started and not yet finished (UI thread).
    std::size_t running_count() const { return entries_.size(); }
    std::vector<ops::Handle> running() const;
    /// How many operations ever got a row (an operation that finished within 350 ms never does).
    int rows_shown() const { return rows_shown_; }
    /// How many operations were ever started here.
    int started_total() const { return next_id_ - 1; }
    /// The window rows are shown in; null until the first row (it is hidden again when the last one goes).
    ProgressWindow* progress_window() const { return window_.get(); }
    /// The row id of a running operation (0 when it has none: not started here, or finished).
    int row_id(const ops::Handle& handle) const;
    /// Hides the progress window (the main window is closing; rows stay in it for a later show).
    void hide_progress();
    /// Whether the progress window is on screen.
    bool progress_visible() const;

    /// Cancels every running operation and waits up to `timeout` for all of them to stop, including
    /// their cleanup (temp files removed, displaced items restored). Blocks the caller (no event
    /// loop): for shutdown paths and tests; the window's quit flow uses cancel_all().
    bool cancel_all_and_wait(std::chrono::milliseconds timeout);
    /// Cancels every running operation and calls `done(all_stopped)` on the UI thread once they have
    /// stopped or `timeout` passed; the event loop keeps running meanwhile.
    void cancel_all(std::chrono::milliseconds timeout, std::function<void(bool)> done);

    /// Shows a conflict question in the operation's row (adds the row first when it has none yet).
    /// `answer` is called once on the UI thread; Cancel when the operation is not running any more.
    void ask(int id, const Conflict& conflict, std::function<void(ops::Decision)> answer);

private:
    struct Entry {
        ops::Handle handle;
        std::string title;
        Done on_done;
        std::chrono::steady_clock::time_point started;
        bool shown = false;
        int id = 0;
    };
    void poll();
    void finish(const Entry& e);
    void show_row(Entry& e);

    Services& services_;
    QWidget* owner_;
    std::vector<Entry> entries_;
    QTimer timer_;
    std::unique_ptr<ProgressWindow> window_;  // top level, owned here (not in the main window's hierarchy)
    int rows_shown_ = 0;
    int next_id_ = 1;
    QTimer cancel_timer_;
};

/// The operation's icon, in its progress row and its dialogs: copy, move, trash, delete, compress, extract.
mdi::Name operation_icon(ops::Kind kind);

/// The title of an operation: "Copying "a.txt" to /x", "Moving 3 items to Trash" ...
std::string operation_title(ops::Kind kind, const std::vector<std::filesystem::path>& sources,
                            const std::filesystem::path& target);

}  // namespace fileem::ui
