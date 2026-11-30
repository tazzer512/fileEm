#include "ui/address_bar.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QResizeEvent>
#include <algorithm>

#include "core/address.h"
#include "core/fs_util.h"
#include "core/os.h"
#include "ui/mdi.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

/// Lays the crumbs out left to right and hides the leading ones when the path doesn't fit.
class CrumbRow : public QWidget {
public:
    explicit CrumbRow(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("crumbs"));
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

    void add(QWidget* w) {
        w->setParent(this);
        items_.push_back(w);
        w->show();
    }
    void clear() {
        for (QWidget* w : items_) {
            w->deleteLater();
        }
        items_.clear();
    }
    const std::vector<QWidget*>& items() const { return items_; }
    int hidden() const { return hidden_; }
    QSize minimumSizeHint() const override { return {0, 24}; }
    QSize sizeHint() const override {
        int w = 8;
        for (QWidget* i : items_) {
            w += i->sizeHint().width();
        }
        return {w, 28};
    }

    void relayout() {
        const int avail = width() - 8;
        const int n = static_cast<int>(items_.size());
        int first = n;
        int used = 0;
        for (int i = n - 1; i >= 0; --i) {
            const int w = items_[static_cast<std::size_t>(i)]->sizeHint().width();
            if (used + w > avail && i < n - 1) {
                break;
            }
            used += w;
            first = i;
        }
        // a separator never starts the row: it would point at a crumb that is not shown
        while (first < n - 1 && qobject_cast<QLabel*>(items_[static_cast<std::size_t>(first)]) != nullptr) {
            ++first;
        }
        hidden_ = first;
        int x = 4;
        for (int i = 0; i < n; ++i) {
            QWidget* w = items_[static_cast<std::size_t>(i)];
            w->setVisible(i >= first);
            if (i >= first) {
                const int wd = w->sizeHint().width();
                const int h = std::min(height(), w->sizeHint().height());
                w->setGeometry(x, (height() - h) / 2, wd, h);
                x += wd;
            }
        }
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        relayout();
    }

private:
    std::vector<QWidget*> items_;
    int hidden_ = 0;
};

AddressBar::AddressBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("address-bar"));
    setMinimumWidth(0);
    stack_ = new QStackedLayout(this);
    stack_->setContentsMargins(0, 0, 0, 0);
    stack_->setStackingMode(QStackedLayout::StackOne);
    crumbs_ = new CrumbRow(this);
    field_ = new QLineEdit(this);
    field_->setObjectName(QStringLiteral("address-field"));
    stack_->addWidget(crumbs_);
    stack_->addWidget(field_);
    stack_->setCurrentWidget(crumbs_);
    crumbs_->installEventFilter(this);
    field_->installEventFilter(this);
    connect(field_, &QLineEdit::returnPressed, this, [this] { commit(); });
}

void AddressBar::set_path(const fs::path& p) {
    path_ = p;
    crumbs_->clear();
    if (p.empty()) {
        return;
    }
    bool first = true;
    for (const address::Crumb& c : address::crumbs(p)) {
        if (!first) {
            auto* sep = new QLabel(QStringLiteral("›"));
            sep->setObjectName(QStringLiteral("crumb-separator"));
            sep->setContentsMargins(2, 0, 2, 0);
            crumbs_->add(sep);
        }
        auto* b = new QToolButton;
        b->setObjectName(QStringLiteral("crumb"));
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        // "&" starts a mnemonic in Qt; "_" is nothing special and shows as it is
        b->setText(c.label.empty() ? QStringLiteral("/") : plain_text(c.label));
        if (c.label.empty()) {
            // the file system root: Java's drive icon (the text stays the accessible name)
            b->setIcon(mdi::icon("mdi2h-harddisk"));
            b->setProperty("icon-id", mdi::id("mdi2h-harddisk"));
        }
        b->setProperty("crumb-path", qstr(fs_util::to_utf8(c.path)));
        const fs::path target = c.path;
        connect(b, &QToolButton::clicked, this, [this, target] { emit navigate(target); });
        crumbs_->add(b);
        first = false;
    }
    crumbs_->relayout();
}

std::vector<QToolButton*> AddressBar::crumb_buttons() const {
    std::vector<QToolButton*> out;
    for (QWidget* w : crumbs_->items()) {
        if (auto* b = qobject_cast<QToolButton*>(w)) {
            out.push_back(b);
        }
    }
    return out;
}

int AddressBar::hidden_crumbs() const {
    return crumbs_->hidden();
}

bool AddressBar::is_editing() const {
    return stack_->currentWidget() == field_;
}

void AddressBar::edit() {
    field_->setText(qstr(fs_util::to_utf8(path_)));
    stack_->setCurrentWidget(field_);
    field_->setFocus();
    field_->selectAll();
}

void AddressBar::stop_editing() {
    if (is_editing()) {
        stack_->setCurrentWidget(crumbs_);
    }
}

void AddressBar::commit_text(const QString& text) {
    field_->setText(text);
    commit();
}

void AddressBar::commit() {
    const auto target =
        address::resolve(utf8(field_->text()), path_.empty() ? std::nullopt : std::optional(path_), os::home());
    stop_editing();
    emit done();
    if (target) {
        emit navigate(*target);
    }
}

bool AddressBar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == field_) {
        if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            stop_editing();
            emit done();
            return true;
        }
        if (event->type() == QEvent::FocusOut && is_editing()) {
            stop_editing();
        }
    } else if (watched == crumbs_ && event->type() == QEvent::MouseButtonRelease) {
        // a click on the empty part of the bar (not on a crumb) edits the path
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && crumbs_->childAt(me->position().toPoint()) == nullptr) {
            edit();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace fileem::ui
