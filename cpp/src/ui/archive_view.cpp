#include "ui/archive_view.h"

#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QStackedWidget>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <utility>

#include "core/file_types.h"
#include "core/formats.h"
#include "core/text.h"
#include "ui/mdi.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace {

constexpr int kNodeRole = Qt::UserRole + 1;

/// "photo.JPG" -> "jpg"; "" without a dot (or a name that only starts with one).
std::string extension_of(const std::string& name) {
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 == name.size()) {
        return {};
    }
    return text::to_lower(name.substr(dot + 1));
}

}  // namespace

ArchiveView::ArchiveView(QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    summary_ = new QLabel(this);
    summary_->setObjectName(QStringLiteral("archive-summary"));
    summary_->setContentsMargins(6, 4, 6, 0);
    summary_->setTextFormat(Qt::PlainText);
    column->addWidget(summary_);

    split_ = new QSplitter(Qt::Vertical, this);
    split_->setChildrenCollapsible(false);
    tree_ = new QTreeWidget(split_);
    tree_->setObjectName(QStringLiteral("archive-tree"));
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({QStringLiteral("Name"), QStringLiteral("Size"), QStringLiteral("Modified")});
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setUniformRowHeights(true);
    tree_->setContextMenuPolicy(Qt::DefaultContextMenu);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    tree_->viewport()->installEventFilter(this);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] { selection_changed(); });

    entry_stack_ = new QStackedWidget(split_);
    entry_stack_->setObjectName(QStringLiteral("archive-entry-preview"));
    entry_message_ = new QLabel(entry_stack_);
    entry_message_->setAlignment(Qt::AlignCenter);
    entry_message_->setWordWrap(true);
    entry_message_->setTextFormat(Qt::PlainText);
    entry_text_ = new QPlainTextEdit(entry_stack_);
    entry_text_->setReadOnly(true);
    entry_text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    entry_text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    entry_image_ = new QLabel(entry_stack_);
    entry_image_->setAlignment(Qt::AlignCenter);
    entry_image_->setMinimumSize(1, 1);
    entry_image_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    entry_image_->installEventFilter(this);
    entry_stack_->addWidget(entry_message_);
    entry_stack_->addWidget(entry_text_);
    entry_stack_->addWidget(entry_image_);
    split_->addWidget(tree_);
    split_->addWidget(entry_stack_);
    split_->setStretchFactor(0, 3);
    split_->setStretchFactor(1, 2);
    column->addWidget(split_, 1);
    show_entry_message(QStringLiteral("Select a file to preview it."));
}

void ArchiveView::set_tree(std::shared_ptr<const archive_tree::Tree> tree, const QString& text,
                           const QString& extract_why_not) {
    tree_data_ = std::move(tree);
    text_ = text;
    extract_why_not_ = extract_why_not;
    summary_->setText(tree_data_ ? qstr(tree_data_->summary) : QString());
    fill();
    show_entry_message(QStringLiteral("Select a file to preview it."));
}

void ArchiveView::clear() {
    tree_data_.reset();
    text_.clear();
    summary_->clear();
    {
        const QSignalBlocker block(tree_);
        tree_->clear();
    }
    image_ = QImage();
    entry_image_->clear();
    show_entry_message(QString());
}

void ArchiveView::fill() {
    const QSignalBlocker block(tree_);
    tree_->clear();
    if (!tree_data_ || tree_data_->nodes.empty()) {
        return;
    }
    const auto& nodes = tree_data_->nodes;
    // without recursion: (node, its item) pairs still to fill in
    std::vector<std::pair<std::size_t, QTreeWidgetItem*>> todo;
    todo.emplace_back(0, tree_->invisibleRootItem());
    while (!todo.empty()) {
        const auto [index, parent] = todo.back();
        todo.pop_back();
        QList<QTreeWidgetItem*> items;
        items.reserve(static_cast<qsizetype>(nodes[index].children.size()));
        for (const std::size_t child : nodes[index].children) {
            const archive_tree::Node& n = nodes[child];
            QString name = qstr(n.name);
            if (n.link) {
                name += QStringLiteral(" (link)");
            }
            if (n.encrypted) {
                name += QStringLiteral(" (encrypted)");
            }
            auto* item = new QTreeWidgetItem;
            item->setText(0, name);
            item->setToolTip(0, plain_tooltip(qstr(n.path)));
            if (!n.directory && !n.link && n.size) {
                item->setText(1, qstr(formats::size(*n.size)));
                item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            }
            item->setText(2, qstr(formats::date(n.modified)));
            item->setData(0, kNodeRole, QVariant::fromValue(static_cast<qulonglong>(child)));
            item->setIcon(0, mdi::for_category(file_types::category(extension_of(n.name), n.directory)));
            items.push_back(item);
            if (n.directory) {
                todo.emplace_back(child, item);
            }
        }
        parent->addChildren(items);
    }
    // one level of folders shows open when the archive holds a single folder at the top (the usual "name/..." layout)
    if (tree_->topLevelItemCount() == 1 && tree_->topLevelItem(0)->childCount() > 0) {
        tree_->topLevelItem(0)->setExpanded(true);
    }
}

void ArchiveView::selection_changed() {
    const archive_tree::Node* node = current_node();
    if (node == nullptr) {
        emit entry_selected(std::nullopt);
        return;
    }
    emit entry_selected(static_cast<std::size_t>(node - tree_data_->nodes.data()));
}

const archive_tree::Node* ArchiveView::current_node() const {
    if (!tree_data_) {
        return nullptr;
    }
    const QList<QTreeWidgetItem*> selected = tree_->selectedItems();
    if (selected.size() != 1) {
        return nullptr;  // several rows: nothing to preview
    }
    const auto index = static_cast<std::size_t>(selected.front()->data(0, kNodeRole).toULongLong());
    return index < tree_data_->nodes.size() ? &tree_data_->nodes[index] : nullptr;
}

std::vector<std::string> ArchiveView::selected_paths() const {
    std::vector<std::string> out;
    if (!tree_data_) {
        return out;
    }
    for (QTreeWidgetItem* item : tree_->selectedItems()) {
        const auto index = static_cast<std::size_t>(item->data(0, kNodeRole).toULongLong());
        if (index < tree_data_->nodes.size()) {
            out.push_back(tree_data_->nodes[index].path);
        }
    }
    return out;
}

bool ArchiveView::select_path(const std::string& path) {
    if (!tree_data_) {
        return false;
    }
    for (QTreeWidgetItemIterator it(tree_); *it != nullptr; ++it) {
        const auto index = static_cast<std::size_t>((*it)->data(0, kNodeRole).toULongLong());
        if (index < tree_data_->nodes.size() && tree_data_->nodes[index].path == path) {
            for (QTreeWidgetItem* up = (*it)->parent(); up != nullptr; up = up->parent()) {
                up->setExpanded(true);
            }
            tree_->setCurrentItem(*it, 0, QItemSelectionModel::ClearAndSelect);
            tree_->scrollToItem(*it);
            return true;
        }
    }
    return false;
}

std::unique_ptr<QMenu> ArchiveView::make_menu() {
    auto menu = std::make_unique<QMenu>();
    const std::vector<std::string> paths = selected_paths();
    QAction* here = menu->addAction(mdi::icon("mdi2a-archive-arrow-up-outline"), QStringLiteral("Extract here"));
    here->setObjectName(QStringLiteral("archive-extract-here"));
    QAction* to = menu->addAction(mdi::icon("mdi2f-folder-zip-outline"), QStringLiteral("Extract to…"));
    to->setObjectName(QStringLiteral("archive-extract-to"));
    for (QAction* a : {here, to}) {
        a->setEnabled(!paths.empty() && extract_why_not_.isEmpty());
        if (!extract_why_not_.isEmpty()) {
            a->setToolTip(extract_why_not_);
        }
    }
    menu->setToolTipsVisible(true);
    connect(here, &QAction::triggered, this, [this, paths] { emit extract_requested(paths, false); });
    connect(to, &QAction::triggered, this, [this, paths] { emit extract_requested(paths, true); });
    return menu;
}

bool ArchiveView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tree_->viewport() && event->type() == QEvent::ContextMenu) {
        auto* e = static_cast<QContextMenuEvent*>(event);
        // a right-click on a row that isn't selected selects it alone, as in the file list
        if (QTreeWidgetItem* item = tree_->itemAt(e->pos()); item != nullptr && !item->isSelected()) {
            tree_->setCurrentItem(item, 0, QItemSelectionModel::ClearAndSelect);
        }
        if (tree_->selectedItems().isEmpty()) {
            return true;
        }
        const std::unique_ptr<QMenu> menu = make_menu();
        menu->exec(e->globalPos());
        return true;
    }
    if (watched == entry_image_ && event->type() == QEvent::Resize) {
        show_image_scaled();
    }
    return QWidget::eventFilter(watched, event);
}

void ArchiveView::show_entry_message(const QString& message) {
    image_ = QImage();
    entry_image_->clear();
    entry_text_->clear();
    entry_message_->setText(message);
    entry_stack_->setCurrentWidget(entry_message_);
}

void ArchiveView::show_entry_text(const QString& text) {
    image_ = QImage();
    entry_image_->clear();
    entry_text_->setPlainText(text);
    entry_stack_->setCurrentWidget(entry_text_);
}

void ArchiveView::show_entry_image(const QImage& image) {
    entry_text_->clear();
    image_ = image;
    entry_stack_->setCurrentWidget(entry_image_);
    show_image_scaled();
}

void ArchiveView::show_image_scaled() {
    if (image_.isNull()) {
        return;
    }
    const QSize room = entry_image_->size();
    const qreal dpr = devicePixelRatioF();
    QImage shown = image_;
    const QSize device(static_cast<int>(room.width() * dpr), static_cast<int>(room.height() * dpr));
    // fitted, never enlarged
    if (device.width() > 0 && device.height() > 0 &&
        (image_.width() > device.width() || image_.height() > device.height())) {
        shown = image_.scaled(device, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    QPixmap pixmap = QPixmap::fromImage(shown);
    pixmap.setDevicePixelRatio(dpr);
    entry_image_->setPixmap(pixmap);
}

QString ArchiveView::entry_message() const {
    return entry_stack_->currentWidget() == entry_message_ ? entry_message_->text() : QString();
}

QString ArchiveView::entry_text() const {
    return entry_stack_->currentWidget() == entry_text_ ? entry_text_->toPlainText() : QString();
}

bool ArchiveView::shows_entry_image() const {
    return entry_stack_->currentWidget() == entry_image_ && !image_.isNull();
}

QSize ArchiveView::entry_image_size() const {
    return image_.size();
}

}  // namespace fileem::ui
