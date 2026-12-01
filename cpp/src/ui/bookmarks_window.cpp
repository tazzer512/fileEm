#include "ui/bookmarks_window.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QStyle>
#include <QPointer>
#include <QVBoxLayout>
#include <algorithm>
#include <system_error>
#include <utility>
#include <vector>

#include "core/fs_util.h"
#include "ui/dialogs.h"
#include "ui/keep_above.h"
#include "ui/main_window.h"
#include "ui/qt_text.h"
#include "ui/services.h"
#include "ui/mdi.h"

namespace fileem::ui {

namespace fs = std::filesystem;

namespace {
BookmarksWindow::CheckHook g_check_hook;  // set by tests only (UI thread)
}  // namespace

namespace {

constexpr int kPathRole = Qt::UserRole + 1;

QPushButton* action_button(const QString& text, QWidget* parent) {
    auto* b = new QPushButton(text, parent);
    b->setObjectName(QStringLiteral("bookmarks-") + text.toLower().remove(QChar(0x2026)).replace(QLatin1Char(' '), QLatin1Char('-')));
    b->setAutoDefault(false);
    return b;
}

}  // namespace

BookmarksWindow::BookmarksWindow(MainWindow& main, Services& services, Bookmarks& bookmarks)
    : QWidget(nullptr), main_(main), services_(services), bookmarks_(bookmarks) {
    setObjectName(QStringLiteral("bookmarks-window"));
    setWindowTitle(QStringLiteral("Manage bookmarks"));
    setWindowIcon(main.windowIcon());
    setAttribute(Qt::WA_QuitOnClose, false);
    setAttribute(Qt::WA_DeleteOnClose);
    new KeepAbove(&main, this);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("bookmark-list"));
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setMinimumSize(520, 320);
    list_->setIconSize(QSize(18, 18));
    list_->setWordWrap(false);
    auto* placeholder = new QLabel(QStringLiteral("No bookmarks yet.\nOpen a folder and press Ctrl+D to add one."), list_);
    placeholder->setAlignment(Qt::AlignCenter);
    placeholder->setEnabled(false);  // muted
    placeholder_ = placeholder;

    open_ = action_button(QStringLiteral("Open"), this);
    rename_ = action_button(QStringLiteral("Rename…"), this);
    remove_ = action_button(QStringLiteral("Remove"), this);
    up_ = action_button(QStringLiteral("Move up"), this);
    down_ = action_button(QStringLiteral("Move down"), this);
    auto* close = action_button(QStringLiteral("Close"), this);
    // Java's BookmarksDialog buttons: icon and text (Close has none)
    const auto with_icon = [](QPushButton* b, mdi::Name icon) {
        b->setIcon(mdi::icon(icon));
        b->setProperty("icon-id", mdi::id(icon));
    };
    with_icon(open_, "mdi2f-folder-open");
    with_icon(rename_, "mdi2p-pencil");
    with_icon(remove_, "mdi2b-bookmark-remove");
    with_icon(up_, "mdi2a-arrow-up");
    with_icon(down_, "mdi2a-arrow-down");

    auto* buttons = new QVBoxLayout;
    buttons->setSpacing(6);
    for (QPushButton* b : {open_, rename_, remove_, up_, down_}) {
        buttons->addWidget(b);
    }
    buttons->addStretch(1);
    buttons->addWidget(close);
    auto* content = new QHBoxLayout(this);
    content->setContentsMargins(10, 10, 10, 10);
    content->setSpacing(10);
    content->addWidget(list_, 1);
    content->addLayout(buttons);

    connect(open_, &QPushButton::clicked, this, [this] { open_selected(); });
    connect(rename_, &QPushButton::clicked, this, [this] { rename_selected(); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove_selected(); });
    connect(up_, &QPushButton::clicked, this, [this] { move_selected(-1); });
    connect(down_, &QPushButton::clicked, this, [this] { move_selected(1); });
    connect(close, &QPushButton::clicked, this, &QWidget::close);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] { open_selected(); });
    connect(list_, &QListWidget::currentRowChanged, this, [this] { update_buttons(); });
    list_->installEventFilter(this);

    reload();
    if (list_->count() > 0) {
        select_row(0);
    }
    list_->setFocus();
}

BookmarksWindow::~BookmarksWindow() {
    check_job_.cancel();  // its callback uses this window
}

void BookmarksWindow::closeEvent(QCloseEvent* event) {
    check_job_.cancel();  // a cancelled job never calls back: the next reload checks afresh
    checking_ = false;
    check_pending_ = false;
    QWidget::closeEvent(event);
}

void BookmarksWindow::set_check_hook_for_tests(CheckHook hook) {
    g_check_hook = std::move(hook);
}

fs::path BookmarksWindow::selected_path() const {
    const QListWidgetItem* item = list_->currentItem();
    return item == nullptr || !item->isSelected() ? fs::path() : fs::path(item->data(kPathRole).value<QString>().toStdU16String());
}

void BookmarksWindow::select_row(int row) {
    if (row >= 0 && row < list_->count()) {
        list_->setCurrentRow(row, QItemSelectionModel::ClearAndSelect);
        list_->scrollToItem(list_->item(row));
    }
    update_buttons();
}

bool BookmarksWindow::select(const fs::path& dir) {
    for (int i = 0; i < list_->count(); ++i) {
        if (fs::path(list_->item(i)->data(kPathRole).value<QString>().toStdU16String()) == dir) {
            select_row(i);
            return true;
        }
    }
    return false;
}

QString BookmarksWindow::row_text(int row) const {
    return row >= 0 && row < list_->count() ? list_->item(row)->text() : QString();
}

QPushButton* BookmarksWindow::button(const QString& text) const {
    for (QPushButton* b : findChildren<QPushButton*>()) {
        if (b->text() == text || b->text() == text + QChar(0x2026)) {
            return b;
        }
    }
    return nullptr;
}

void BookmarksWindow::reload() {
    const fs::path keep = selected_path();
    const QSignalBlocker block(list_);
    list_->clear();
    for (const Bookmark& b : bookmarks_.items()) {
        const bool exists = missing_.count(b.path) == 0;
        const std::string where = fs_util::to_utf8(b.path) + (exists ? "" : "  (not found)");
        auto* item = new QListWidgetItem(exists ? mdi::icon("mdi2b-bookmark", "icon-bookmark")
                                                : mdi::icon("mdi2b-bookmark-remove", "icon-missing"),
                                         qstr(b.name + "\n" + where), list_);
        item->setData(kPathRole, QString::fromStdU16String(b.path.u16string()));
        item->setToolTip(plain_tooltip(qstr(fs_util::to_utf8(b.path))));
    }
    placeholder_->setVisible(list_->count() == 0);
    placeholder_->setGeometry(list_->rect());
    if (!keep.empty()) {
        select(keep);
    }
    update_buttons();
    check_missing();
}

void BookmarksWindow::check_missing() {
    // One check at a time: on a dead mount a check hangs, and starting one per reload would pile up threads.
    // A reload while one runs asks for another check after it.
    if (checking_) {
        check_pending_ = true;
        return;
    }
    checking_ = true;
    check_pending_ = false;
    std::vector<fs::path> paths;
    for (const Bookmark& b : bookmarks_.items()) {
        paths.push_back(b.path);
    }
    CheckHook hook = g_check_hook;
    check_job_ = services_.jobs.io(
        [paths, hook = std::move(hook)](std::stop_token stop) {
            if (hook) {
                hook(stop);
            }
            std::set<fs::path> gone;
            for (const fs::path& p : paths) {
                std::error_code ec;
                if (!fs::is_directory(p, ec)) {
                    gone.insert(p);
                }
            }
            return gone;
        },
        [this](std::set<fs::path> gone) {
            checking_ = false;
            const bool again = check_pending_;
            check_pending_ = false;
            if (gone != missing_) {
                missing_ = std::move(gone);
                reload();  // checks again, finds the same and stops there
            } else if (again) {
                check_missing();
            }
        },
        [this](const std::string&) {
            checking_ = false;
            if (std::exchange(check_pending_, false)) {
                check_missing();
            }
        });
}

void BookmarksWindow::update_buttons() {
    const int row = list_->currentItem() != nullptr && list_->currentItem()->isSelected() ? list_->currentRow() : -1;
    const bool none = row < 0;
    open_->setEnabled(!none);
    rename_->setEnabled(!none);
    remove_->setEnabled(!none);
    up_->setEnabled(!none && row > 0);
    down_->setEnabled(!none && row < list_->count() - 1);
}

void BookmarksWindow::open_selected() {
    const fs::path dir = selected_path();
    if (!dir.empty()) {
        main_.open_bookmark(dir);
        close();
    }
}

void BookmarksWindow::rename_selected() {
    const fs::path dir = selected_path();
    const auto b = bookmarks_.find(dir);
    if (!b) {
        return;
    }
    QPointer<BookmarksWindow> self(this);
    dialogs::ask_text(this, "Rename bookmark", "Name:", b->name, [self, dir](const std::string& name) {
        if (self) {
            self->bookmarks_.rename(dir, name);  // the list reloads through the main window and keeps it selected
        }
    });
}

void BookmarksWindow::remove_selected() {
    const fs::path dir = selected_path();
    if (dir.empty()) {
        return;
    }
    const int row = list_->currentRow();
    bookmarks_.remove(dir);
    if (list_->count() > 0) {
        select_row(std::min(row, list_->count() - 1));
    }
}

void BookmarksWindow::move_selected(int delta) {
    const fs::path dir = selected_path();
    if (!dir.empty()) {
        bookmarks_.move(dir, delta);
        select(dir);
    }
}

bool BookmarksWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_ && event->type() == QEvent::Resize) {
        placeholder_->setGeometry(list_->rect());
    }
    if (watched == list_ && event->type() == QEvent::KeyPress && handle_key(static_cast<QKeyEvent*>(event))) {
        return true;  // before the list's own handling (Alt+Up would move the selection)
    }
    return QWidget::eventFilter(watched, event);
}

void BookmarksWindow::keyPressEvent(QKeyEvent* event) {
    if (!handle_key(event)) {
        QWidget::keyPressEvent(event);
    }
}

bool BookmarksWindow::handle_key(QKeyEvent* event) {
    const int key = event->key();
    const bool alt = event->modifiers() & Qt::AltModifier;
    if (key == Qt::Key_Escape) {
        close();
    } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        open_selected();
    } else if (key == Qt::Key_Delete) {
        remove_selected();
    } else if (key == Qt::Key_F2) {
        rename_selected();
    } else if (alt && key == Qt::Key_Up) {
        move_selected(-1);
    } else if (alt && key == Qt::Key_Down) {
        move_selected(1);
    } else {
        return false;
    }
    event->accept();
    return true;
}

}  // namespace fileem::ui
