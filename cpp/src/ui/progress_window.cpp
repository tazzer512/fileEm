#include "ui/progress_window.h"

#include <QCloseEvent>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>

#include "core/progress_line.h"
#include "ui/qt_text.h"
#include "ui/mdi.h"

namespace fileem::ui {

namespace {

std::int64_t steady_nanos() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

QLabel* plain_label(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setTextFormat(Qt::PlainText);  // file names are never markup
    return l;
}

}  // namespace

ProgressWindow::ProgressWindow(const QIcon& icon) : QWidget(nullptr, Qt::Window) {
    setObjectName(QStringLiteral("progress-window"));
    // a top-level window must not keep the application alive (or decide when it quits)
    setAttribute(Qt::WA_QuitOnClose, false);
    setWindowIcon(icon);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    // the size follows the rows (their number, an open question), but every row has the same fixed width: a long
    // path is cut from the left (ElidedLabel), never widening the window while it copies
    layout->setSizeConstraint(QLayout::SetFixedSize);
    ticker_.setInterval(1000);
    connect(&ticker_, &QTimer::timeout, this, [this] { tick(steady_nanos()); });
}

ProgressWindow::~ProgressWindow() {
    // unanswered questions end the operations' waits (they would otherwise wait for a closed window)
    for (auto& [id, row] : rows_) {
        drop_question(*row);
    }
}

ProgressWindow::Row* ProgressWindow::find(int id) const {
    const auto it = rows_.find(id);
    return it == rows_.end() ? nullptr : it->second.get();
}

std::vector<int> ProgressWindow::row_ids() const {
    return order_;
}

void ProgressWindow::add_row(int id, const std::string& title, ops::Handle handle, mdi::Name icon) {
    if (find(id) != nullptr) {
        return;
    }
    auto row = std::make_unique<Row>();
    Row& r = *row;
    r.id = id;
    r.title = title;
    r.handle = handle;
    r.bytes = handle.kind() != ops::Kind::Delete && handle.kind() != ops::Kind::Trash;
    r.box = new QWidget(this);
    r.box->setObjectName(QStringLiteral("progress-row"));
    r.box->setFixedWidth(ROW_WIDTH);
    auto* v = new QVBoxLayout(r.box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(10);
    r.heading = plain_label(qstr(title), r.box);
    QFont bold = r.heading->font();
    bold.setBold(true);
    bold.setPointSizeF(bold.pointSizeF() * 1.15);
    r.heading->setFont(bold);
    r.heading->setObjectName(QStringLiteral("progress-title"));
    r.heading->setWordWrap(true);
    r.current = new ElidedLabel(r.box);
    r.current->setObjectName(QStringLiteral("progress-current"));
    r.current->setEnabled(false);  // muted
    r.bar = new QProgressBar(r.box);
    r.bar->setRange(0, 1000);
    r.bar->setTextVisible(false);
    r.detail = plain_label({}, r.box);
    r.detail->setObjectName(QStringLiteral("progress-detail"));
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    r.pause = new QPushButton(QStringLiteral("Pause"), r.box);
    r.pause->setObjectName(QStringLiteral("progress-pause"));
    r.pause->setIcon(mdi::icon("mdi2p-pause"));
    r.pause->setAutoDefault(false);
    r.cancel = new QPushButton(QStringLiteral("Cancel"), r.box);
    r.cancel->setObjectName(QStringLiteral("progress-cancel"));
    r.cancel->setAutoDefault(false);
    buttons->addWidget(r.pause);
    buttons->addWidget(r.cancel);
    r.icon = new IconLabel(icon, 24, r.box);
    r.icon->setObjectName(QStringLiteral("progress-icon"));
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    top->addWidget(r.icon, 0, Qt::AlignTop);
    top->addWidget(r.heading, 1);
    v->addLayout(top);
    v->addWidget(r.current);
    v->addWidget(r.bar);
    v->addWidget(r.detail);
    v->addLayout(buttons);

    connect(r.pause, &QPushButton::clicked, this, [this, id] {
        Row* row = find(id);
        if (row == nullptr) {
            return;
        }
        if (row->handle.is_paused()) {
            row->handle.resume();
        } else {
            row->handle.pause();
        }
        update_row(*row);
    });
    connect(r.cancel, &QPushButton::clicked, this, [this, id] {
        Row* row = find(id);
        if (row == nullptr) {
            return;
        }
        row->cancelled = true;
        row->cancel->setEnabled(false);
        row->pause->setEnabled(false);
        row->handle.cancel();
    });
    r.separator = nullptr;
    rows_[id] = std::move(row);
    order_.push_back(id);
    layout_rows();
    update_row(r);
    if (!isVisible()) {
        ticker_.start();
        show();
    }
}

void ProgressWindow::layout_rows() {
    auto* layout = static_cast<QVBoxLayout*>(this->layout());
    // rebuild the stack: rows with a separator between them
    while (layout->count() > 0) {
        delete layout->takeAt(0);
    }
    bool first = true;
    for (const int id : order_) {
        Row& r = *rows_.at(id);
        if (r.separator != nullptr) {
            delete r.separator;
            r.separator = nullptr;
        }
        if (!first) {
            auto* line = new QFrame(this);
            line->setFrameShape(QFrame::HLine);
            line->setFrameShadow(QFrame::Sunken);
            r.separator = line;
            layout->addWidget(line);
            line->show();
        }
        layout->addWidget(r.box);
        r.box->show();
        first = false;
    }
    setWindowTitle(order_.size() == 1 ? qstr(rows_.at(order_[0])->title)
                                      : QStringLiteral("%1 operations in progress").arg(order_.size()));
    layout->invalidate();
    adjustSize();
}

void ProgressWindow::remove_row(int id) {
    const auto it = rows_.find(id);
    if (it == rows_.end()) {
        return;
    }
    Row& r = *it->second;
    drop_question(r);
    delete r.separator;
    r.separator = nullptr;
    delete r.box;
    rows_.erase(it);
    order_.erase(std::remove(order_.begin(), order_.end(), id), order_.end());
    if (rows_.empty()) {
        ticker_.stop();
        hide();
    } else {
        layout_rows();
    }
}

void ProgressWindow::ask(int id, const Conflict& c, Answer answer) {
    Row* row = find(id);
    if (row == nullptr || row->handle.is_done()) {
        if (answer) {
            answer(ops::Decision{ops::Resolution::Cancel, false});
        }
        return;
    }
    Row& r = *row;
    drop_question(r);
    r.answer = std::move(answer);
    r.question = new QWidget(r.box);
    r.question->setObjectName(QStringLiteral("conflict-question"));
    auto* v = new QVBoxLayout(r.question);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    QLabel* q = plain_label(qstr(c.question), r.question);
    QFont bold = q->font();
    bold.setBold(true);
    q->setFont(bold);
    q->setWordWrap(true);
    q->setObjectName(QStringLiteral("conflict-text"));
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(4);
    for (int i = 0; i < 2; ++i) {
        QLabel* name = plain_label(i == 0 ? QStringLiteral("Source:") : QStringLiteral("Existing:"), r.question);
        name->setEnabled(false);
        auto* value = new ElidedLabel(r.question);
        value->set_full_text(qstr(i == 0 ? c.source : c.existing));
        value->setObjectName(i == 0 ? QStringLiteral("conflict-source") : QStringLiteral("conflict-existing"));
        grid->addWidget(name, i, 0, Qt::AlignTop);
        grid->addWidget(value, i, 1);
    }
    r.all = new QCheckBox(QStringLiteral("Do this for all remaining conflicts"), r.question);
    r.all->setObjectName(QStringLiteral("conflict-all"));
    r.replace = new QPushButton(QStringLiteral("Replace"), r.question);
    r.replace->setObjectName(QStringLiteral("conflict-replace"));
    r.skip = new QPushButton(QStringLiteral("Skip"), r.question);
    r.skip->setObjectName(QStringLiteral("conflict-skip"));
    r.both = new QPushButton(QStringLiteral("Keep both"), r.question);
    r.both->setObjectName(QStringLiteral("conflict-keep-both"));
    for (QPushButton* b : {r.replace, r.skip, r.both}) {
        b->setAutoDefault(false);
    }
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(r.replace);
    buttons->addWidget(r.skip);
    buttons->addWidget(r.both);
    buttons->addStretch(1);
    v->addWidget(q);
    grid->setColumnStretch(1, 1);  // the paths take the rest of the row's width
    v->addLayout(grid);
    v->addWidget(r.all);
    v->addLayout(buttons);
    const auto decide = [this, id](ops::Resolution res) {
        return [this, id, res] {
            Row* row = find(id);
            if (row != nullptr) {
                answer_question(*row, ops::Decision{res, row->all != nullptr && row->all->isChecked()});
            }
        };
    };
    connect(r.replace, &QPushButton::clicked, this, decide(ops::Resolution::Overwrite));
    connect(r.skip, &QPushButton::clicked, this, decide(ops::Resolution::Skip));
    connect(r.both, &QPushButton::clicked, this, decide(ops::Resolution::KeepBoth));
    // above the buttons row (the box's last item)
    static_cast<QVBoxLayout*>(r.box->layout())->insertWidget(r.box->layout()->count() - 1, r.question);
    r.question->show();
    update_pause_enabled(r);  // the operation is already waiting, for this answer
    layout_rows();
    if (!isVisible()) {
        ticker_.start();
        show();
    }
    setWindowState(windowState() & ~Qt::WindowMinimized);
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        raise();  // (the offscreen platform has no stacking)
    }
    r.replace->setFocus();
}

void ProgressWindow::answer_question(Row& r, ops::Decision d) {
    Answer a = std::move(r.answer);
    r.answer = nullptr;  // answered: drop_question must not turn it into a Cancel
    drop_question(r);
    layout_rows();
    if (a) {
        a(d);
    }
}

void ProgressWindow::drop_question(Row& r) {
    if (r.question != nullptr) {
        delete r.question;
        r.question = nullptr;
        r.replace = r.skip = r.both = nullptr;
        r.all = nullptr;
        update_pause_enabled(r);
    }
    if (r.answer) {
        Answer a = std::move(r.answer);
        r.answer = nullptr;
        a(ops::Decision{ops::Resolution::Cancel, false});
    }
}

void ProgressWindow::update_pause_enabled(Row& r) {
    r.pause->setEnabled(r.question == nullptr && !r.cancelled);
}

void ProgressWindow::update_row(Row& r) {
    const ops::Progress p = r.handle.progress();
    const bool known = p.total_units > 1 || p.bytes_total > 0 || p.items_total > 0;
    const double fraction = known ? p.fraction() : -1;
    r.bar->setValue(known ? static_cast<int>(fraction * 1000) : 0);
    r.current->set_full_text(qstr(r.handle.message()));
    const bool paused = r.handle.is_paused();
    const auto done = static_cast<std::int64_t>(r.bytes ? p.bytes_done : p.items_done);
    const auto total = static_cast<std::int64_t>(r.bytes ? p.bytes_total : p.items_total);
    r.detail->setText(qstr(progress_line::detail_text(fraction, done, total, r.bytes, paused, utf8(r.estimate))));
    r.pause->setText(paused ? QStringLiteral("Resume") : QStringLiteral("Pause"));
    r.pause->setIcon(paused ? mdi::icon("mdi2p-play") : mdi::icon("mdi2p-pause"));
}

void ProgressWindow::refresh() {
    for (auto& [id, row] : rows_) {
        update_row(*row);
    }
}

void ProgressWindow::tick(std::int64_t now_nanos) {
    for (auto& [id, row] : rows_) {
        Row& r = *row;
        // waiting is not slow progress: measure afresh once the operation moves again
        if (r.handle.is_paused() || r.question != nullptr || r.handle.is_done()) {
            r.eta.reset();
            r.estimate.clear();
        } else {
            const ops::Progress p = r.handle.progress();
            r.eta.sample(now_nanos, static_cast<std::int64_t>(p.done_units));
            r.estimate = qstr(progress_line::estimate_text(r.eta, static_cast<std::int64_t>(p.total_units), r.bytes));
        }
        update_row(r);
    }
}

bool ProgressWindow::is_asking(int id) const {
    const Row* r = find(id);
    return r != nullptr && r->question != nullptr;
}

QPushButton* ProgressWindow::pause_button(int id) const {
    const Row* r = find(id);
    return r == nullptr ? nullptr : r->pause;
}

QPushButton* ProgressWindow::cancel_button(int id) const {
    const Row* r = find(id);
    return r == nullptr ? nullptr : r->cancel;
}

QPushButton* ProgressWindow::conflict_button(int id, const QString& text) const {
    const Row* r = find(id);
    if (r == nullptr || r->question == nullptr) {
        return nullptr;
    }
    for (QPushButton* b : {r->replace, r->skip, r->both}) {
        if (b != nullptr && b->text() == text) {
            return b;
        }
    }
    return nullptr;
}

QCheckBox* ProgressWindow::all_check(int id) const {
    const Row* r = find(id);
    return r == nullptr ? nullptr : r->all;
}

QString ProgressWindow::detail_text(int id) const {
    const Row* r = find(id);
    return r == nullptr ? QString() : r->detail->text();
}

QString ProgressWindow::row_icon(int id) const {
    const Row* r = find(id);
    return r != nullptr ? r->icon->icon_id() : QString();
}

QString ProgressWindow::row_title(int id) const {
    const Row* r = find(id);
    return r == nullptr ? QString() : qstr(r->title);
}

QString ProgressWindow::current_text(int id) const {
    const Row* r = find(id);
    return r == nullptr ? QString() : r->current->full_text();
}

QString ProgressWindow::current_shown(int id) const {
    const Row* r = find(id);
    return r == nullptr ? QString() : r->current->text();
}

void ProgressWindow::keyPressEvent(QKeyEvent* event) {
    // Escape cancels only when that can't hit the wrong operation
    if (event->key() == Qt::Key_Escape && order_.size() == 1) {
        Row& r = *rows_.at(order_[0]);
        if (r.cancel->isEnabled()) {
            r.cancel->click();
        }
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void ProgressWindow::closeEvent(QCloseEvent* event) {
    for (auto& [id, row] : rows_) {
        row->cancelled = true;
        row->cancel->setEnabled(false);
        row->pause->setEnabled(false);
        row->handle.cancel();
    }
    QWidget::closeEvent(event);
}

}  // namespace fileem::ui
