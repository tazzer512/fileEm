#pragma once
// Starts file operations for a window (port of ui/OperationUi): the registry of running operations,
// the 350 ms before a progress row appears, and what happens when one ends (the folders it touched
// are handed to the owner, errors are listed). The progress window here is a minimal stand-in
// (a title and a bar per operation); M7b replaces it with rows (Pause/Resume, Cancel, conflicts).
// A name conflict is NOT answered here yet: without a handler the operation cancels itself and
// never overwrites.

#include <QObject>
#include <QTimer>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ops/file_operation.h"
#include "ui/services.h"

class QWidget;

namespace fileem::ui {

class ProgressWindow;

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
    ops::Handle run(ops::Kind kind, std::vector<std::filesystem::path> sources, std::filesystem::path target,
                    Done on_done);
    /// Starts an already built operation (tests pass one with their own seams).
    ops::Handle start(ops::FileOperation& op, Done on_done);

    /// Operations started and not yet finished (UI thread).
    std::size_t running_count() const { return entries_.size(); }
    std::vector<ops::Handle> running() const;
    /// How many operations ever got a row (an operation that finished within 350 ms never does).
    int rows_shown() const { return rows_shown_; }
    ProgressWindow* progress_window() const { return window_; }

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

    Services& services_;
    QWidget* owner_;
    std::vector<Entry> entries_;
    QTimer timer_;
    ProgressWindow* window_ = nullptr;
    int rows_shown_ = 0;
    int next_id_ = 1;
};

/// The title of an operation: "Copying "a.txt" to /x", "Moving 3 items to Trash" ...
std::string operation_title(ops::Kind kind, const std::vector<std::filesystem::path>& sources,
                            const std::filesystem::path& target);

}  // namespace fileem::ui
