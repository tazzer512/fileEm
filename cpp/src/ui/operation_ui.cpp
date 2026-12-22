#include "ui/operation_ui.h"

#include <QPointer>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <system_error>

#include "core/file_entry.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "ui/dialogs.h"
#include "ui/icon_label.h"
#include "ui/keep_above.h"
#include "ui/wayland_parent.h"
#include "ui/progress_window.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

mdi::Name operation_icon(ops::Kind kind) {
    switch (kind) {
        case ops::Kind::Copy: return "mdi2c-content-copy";
        case ops::Kind::Move: return "mdi2f-file-move";
        case ops::Kind::Delete: return "mdi2d-delete-forever";
        case ops::Kind::Trash: return "mdi2d-delete";
        case ops::Kind::Compress: return "mdi2a-archive-arrow-down-outline";
        case ops::Kind::Extract:
        case ops::Kind::ExtractToFolder: return "mdi2a-archive-arrow-up-outline";
    }
    return "mdi2c-content-copy";
}

std::string operation_title(ops::Kind kind, const std::vector<fs::path>& sources, const fs::path& target) {
    const std::string what = sources.size() == 1 ? "\"" + fs_util::display_name(sources[0]) + "\""
                                                 : std::to_string(sources.size()) + " items";
    const std::string to = fs_util::to_utf8(target);
    switch (kind) {
        case ops::Kind::Copy:
            return "Copying " + what + " to " + to;
        case ops::Kind::Move:
            return "Moving " + what + " to " + to;
        case ops::Kind::Delete:
            return "Deleting " + what;
        case ops::Kind::Trash:
            return "Moving " + what + " to Trash";
        case ops::Kind::Compress:
            return "Compressing " + what;
        case ops::Kind::Extract:
        case ops::Kind::ExtractToFolder:
            return "Extracting " + what;
    }
    return what;
}

namespace {

/// "Folder" or "1.5 KB, modified <date>" and the path, for a conflict question.
std::string describe(const fs::path& p) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(p, ec);
    if (ec || st.type() == fs::file_type::not_found) {
        return fs_util::to_utf8(p);
    }
    const FileEntry e = FileEntry::read(p);
    const std::string size = e.is_directory() ? "Folder" : formats::size(std::max<std::int64_t>(0, e.size()));
    return size + ", modified " + formats::date(e.modified()) + "\n" + fs_util::to_utf8(p);
}

/// The operation's own thread asks here: the question appears
/// in the operation's row of the progress window (not a modal dialog: the rest of the app and the
/// other operations stay usable, and several operations can each wait for an answer independently),
/// and the thread waits, woken by the answer or by the operation being cancelled.
class RowConflictHandler final : public ops::ConflictHandler {
public:
    struct Context {
        QPointer<OperationUi> ui;
        Dispatcher* dispatcher = nullptr;
        std::atomic<int> id{0};
    };
    explicit RowConflictHandler(std::shared_ptr<Context> context) : context_(std::move(context)) {}

    ops::Decision resolve(const fs::path& source, const fs::path& target, std::stop_token stop) override {
        std::error_code ec;
        const bool dir = fs::is_directory(fs::symlink_status(target, ec));
        Conflict c{"The destination already has " + std::string(dir ? "a folder" : "a file") + " named \"" +
                       fs_util::display_name(target) + "\".",
                   describe(source), describe(target)};
        struct Pending {
            std::mutex mutex;
            std::condition_variable_any cv;
            std::optional<ops::Decision> decision;
        };
        auto pending = std::make_shared<Pending>();
        const auto answer = [pending](ops::Decision d) {
            {
                const std::lock_guard lock(pending->mutex);
                pending->decision = d;
            }
            pending->cv.notify_all();
        };
        const int id = context_->id.load();
        context_->dispatcher->post([ui = context_->ui, id, c = std::move(c), answer] {
            if (ui) {
                ui->ask(id, c, answer);
            } else {
                answer(ops::Decision{ops::Resolution::Cancel, false});
            }
        });
        std::unique_lock lock(pending->mutex);
        pending->cv.wait(lock, stop, [&] { return pending->decision.has_value(); });
        return pending->decision.value_or(ops::Decision{ops::Resolution::Cancel, false});
    }

private:
    std::shared_ptr<Context> context_;
};

}  // namespace

OperationUi::OperationUi(Services& services, QWidget* owner) : QObject(owner), services_(services), owner_(owner) {
    timer_.setInterval(30);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
}

OperationUi::~OperationUi() = default;

ops::Handle OperationUi::run(ops::Kind kind, std::vector<fs::path> sources, fs::path target, Done on_done,
                             const std::function<void(ops::FileOperation&)>& configure) {
    auto context = std::make_shared<RowConflictHandler::Context>();
    context->ui = this;
    context->dispatcher = &services_.dispatcher;
    ops::FileOperation op(kind, std::move(sources), std::move(target), std::make_shared<RowConflictHandler>(context));
    op.set_trash_backend(services_.trash);
    if (configure) {
        configure(op);
    }
    // the handler asks for the row of this operation: its id is known once start() registered it
    const int id = next_id_;
    context->id = id;
    return start(op, std::move(on_done));
}

ops::Handle OperationUi::start(ops::FileOperation& op, Done on_done) {
    Entry e;
    e.handle = op.handle();
    e.title = operation_title(e.handle.kind(), e.handle.sources(), e.handle.target_dir());
    e.on_done = std::move(on_done);
    e.started = std::chrono::steady_clock::now();
    e.id = next_id_++;
    entries_.push_back(e);
    op.start(services_.jobs);
    timer_.start();
    return e.handle;
}

std::vector<ops::Handle> OperationUi::running() const {
    std::vector<ops::Handle> out;
    for (const Entry& e : entries_) {
        out.push_back(e.handle);
    }
    return out;
}

void OperationUi::poll() {
    const auto now = std::chrono::steady_clock::now();
    std::vector<Entry> done;
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->handle.is_done()) {
            done.push_back(*it);
            it = entries_.erase(it);
            continue;
        }
        if (!it->shown && now - it->started >= kRowDelay) {
            show_row(*it);
        }
        ++it;
    }
    if (window_) {
        window_->refresh();
    }
    if (entries_.empty()) {
        timer_.stop();
    }
    for (const Entry& e : done) {
        finish(e);
    }
}

void OperationUi::show_row(Entry& e) {
    e.shown = true;
    ++rows_shown_;
    if (!window_) {
        window_ = std::make_unique<ProgressWindow>(owner_ != nullptr ? owner_->windowIcon() : QIcon());
        new KeepAbove(owner_, window_.get());
        new WaylandParent(owner_, window_.get());  // where raising does nothing
    }
    window_->add_row(e.id, e.title, e.handle, operation_icon(e.handle.kind()));
}

int OperationUi::row_id(const ops::Handle& handle) const {
    for (const Entry& e : entries_) {
        if (e.handle == handle) {
            return e.id;
        }
    }
    return 0;
}

void OperationUi::hide_progress() {
    if (window_) {
        window_->hide();
    }
}

bool OperationUi::progress_visible() const {
    return window_ && window_->isVisible();
}

void OperationUi::ask(int id, const Conflict& conflict, std::function<void(ops::Decision)> answer) {
    for (Entry& e : entries_) {
        if (e.id == id && !e.handle.is_done()) {
            if (!e.shown) {
                show_row(e);
            }
            window_->ask(id, conflict, std::move(answer));
            return;
        }
    }
    answer(ops::Decision{ops::Resolution::Cancel, false});
}

bool OperationUi::cancel_all_and_wait(std::chrono::milliseconds timeout) {
    const std::vector<ops::Handle> handles = running();
    for (ops::Handle h : handles) {
        h.cancel();
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (const ops::Handle& h : handles) {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0 || !h.await_stopped(left)) {
            return false;
        }
    }
    return true;
}

void OperationUi::cancel_all(std::chrono::milliseconds timeout, std::function<void(bool)> done) {
    const std::vector<ops::Handle> handles = running();
    for (ops::Handle h : handles) {
        h.cancel();
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    cancel_timer_.stop();
    cancel_timer_.disconnect();
    cancel_timer_.setInterval(20);
    connect(&cancel_timer_, &QTimer::timeout, this, [this, handles, deadline, done = std::move(done)] {
        const bool stopped = std::all_of(handles.begin(), handles.end(), [](const ops::Handle& h) {
            return h.await_stopped(std::chrono::milliseconds(0));
        });
        if (stopped || std::chrono::steady_clock::now() >= deadline) {
            cancel_timer_.stop();
            cancel_timer_.disconnect();
            done(stopped);
        }
    });
    cancel_timer_.start();
}

void OperationUi::finish(const Entry& e) {
    if (e.shown && window_) {
        window_->remove_row(e.id);
    }
    std::set<fs::path> affected;
    if (!e.handle.target_dir().empty()) {
        affected.insert(e.handle.target_dir());
    }
    for (const fs::path& s : e.handle.sources()) {
        if (s.has_parent_path()) {
            affected.insert(s.parent_path());
        }
    }
    if (e.on_done) {
        e.on_done(affected);
    }
    const std::vector<std::string> errors = e.handle.errors();
    if (e.handle.state() == ops::State::Failed) {
        set_dialog_icon(dialogs::error(owner_, e.title, e.handle.failure()), operation_icon(e.handle.kind()));
    } else if (!errors.empty()) {
        QDialog* d = dialogs::error_list(owner_, e.title,
                            errors.size() == 1 ? "1 item could not be processed."
                                               : std::to_string(errors.size()) + " items could not be processed.",
                            errors);
        set_dialog_icon(d, operation_icon(e.handle.kind()));
    }
}

}  // namespace fileem::ui
