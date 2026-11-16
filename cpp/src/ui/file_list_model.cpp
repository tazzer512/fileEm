#include "ui/file_list_model.h"

#include <QApplication>
#include <QBrush>
#include <QStyle>
#include <algorithm>

#include "core/formats.h"
#include "ui/qt_text.h"

namespace fileem::ui {

using columns::Column;

int FileListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(order_.size());
}

int FileListModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : columns::kCount;
}

Qt::ItemFlags FileListModel::flags(const QModelIndex& index) const {
    return index.isValid() ? Qt::ItemIsEnabled | Qt::ItemIsSelectable : Qt::NoItemFlags;
}

QVariant FileListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation == Qt::Horizontal && section >= 0 && section < columns::kCount) {
        if (role == Qt::DisplayRole) {
            return QString::fromLatin1(columns::info(columns::kAll[section]).title);
        }
        if (role == Qt::TextAlignmentRole && columns::kAll[section] == Column::Size) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
    }
    return {};
}

QVariant FileListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || static_cast<std::size_t>(index.row()) >= order_.size()) {
        return {};
    }
    const FileEntry& e = entry(index.row());
    const Column column = columns::kAll[index.column()];
    switch (role) {
        case Qt::DisplayRole:
            switch (column) {
                case Column::Name:
                    return qstr(e.name());
                case Column::Size:
                    return qstr(formats::size(e.size()));
                case Column::Type:
                    return qstr(e.type());
                case Column::Modified:
                    return qstr(formats::date(e.modified()));
                case Column::Created:
                    return qstr(formats::date(e.created()));
                case Column::Accessed:
                    return qstr(formats::date(e.accessed()));
                case Column::Extension:
                    return qstr(e.extension());
                case Column::Attributes:
                    return qstr(e.attributes());
            }
            return {};
        case Qt::DecorationRole:
            if (column == Column::Name) {
                QStyle* style = QApplication::style();
                return style->standardIcon(e.is_directory() ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
            }
            return {};
        case Qt::TextAlignmentRole:
            return column == Column::Size ? QVariant(static_cast<int>(Qt::AlignRight | Qt::AlignVCenter))
                                          : QVariant(static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter));
        case Qt::ForegroundRole:
            if (e.is_hidden()) {
                return QBrush(QApplication::palette().color(QPalette::Disabled, QPalette::Text));
            }
            return {};
        case PathRole:
            return qstr(fs_util::to_utf8(e.path()));
        case IsDirRole:
            return e.is_directory();
        default:
            return {};
    }
}

void FileListModel::set_entries(std::vector<FileEntry> entries) {
    beginResetModel();
    master_ = std::move(entries);
    rebuild();
    endResetModel();
}

void FileListModel::set_view(bool show_hidden, const std::string& filter, listing::SortKey key, bool ascending) {
    beginResetModel();
    show_hidden_ = show_hidden;
    filter_ = filter;
    key_ = key;
    ascending_ = ascending;
    rebuild();
    endResetModel();
}

void FileListModel::rebuild() {
    const auto matcher = fs_util::name_matcher(filter_);
    order_.clear();
    order_.reserve(master_.size());
    for (std::size_t i = 0; i < master_.size(); ++i) {
        const FileEntry& e = master_[i];
        if ((show_hidden_ || !e.is_hidden()) && matcher(e.name())) {
            order_.push_back(i);
        }
    }
    std::sort(order_.begin(), order_.end(),
              [this](std::size_t a, std::size_t b) { return listing::less(master_[a], master_[b], key_, ascending_); });
}

int FileListModel::row_of(const std::filesystem::path& path) const {
    for (std::size_t i = 0; i < order_.size(); ++i) {
        if (master_[order_[i]].path() == path) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}  // namespace fileem::ui
