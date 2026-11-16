#include "ui/operation_ui.h"

#include <algorithm>

#include "core/fs_util.h"
#include "ui/dialogs.h"
#include "ui/progress_window.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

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

OperationUi::OperationUi(Services& services, QWidget* owner) : QObject(owner), services_(services), owner_(owner) {
    timer_.setInterval(30);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
}

OperationUi::~OperationUi() = default;

ops::Handle OperationUi::run(ops::Kind kind, std::vector<fs::path> sources, fs::path target, Done on_done) {
    ops::FileOperation op(kind, std::move(sources), std::move(target));  // no conflict handler: M7b asks in the row
    op.set_trash_backend(services_.trash);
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
            it->shown = true;
            ++rows_shown_;
            if (window_ == nullptr) {
                window_ = new ProgressWindow(owner_);
            }
            window_->add(it->id, qstr(it->title));
        }
        if (it->shown && window_ != nullptr) {
            window_->update(it->id, it->handle.fraction());
        }
        ++it;
    }
    if (entries_.empty()) {
        timer_.stop();
    }
    for (const Entry& e : done) {
        finish(e);
    }
}

void OperationUi::finish(const Entry& e) {
    if (e.shown && window_ != nullptr) {
        window_->remove(e.id);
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
        dialogs::error(owner_, e.title, e.handle.failure());
    } else if (!errors.empty()) {
        dialogs::error_list(owner_, e.title,
                            errors.size() == 1 ? "1 item could not be processed."
                                               : std::to_string(errors.size()) + " items could not be processed.",
                            errors);
    }
}

}  // namespace fileem::ui
