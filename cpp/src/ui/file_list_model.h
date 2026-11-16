#pragma once
// The rows of a tab's Details list (port of FileTab's master / filtered / sorted lists): the entries
// read from the folder, the ones that pass the hidden-files switch and the name filter, in the
// order of the chosen sort (folders first, then the column, then the natural name order).

#include <QAbstractTableModel>
#include <filesystem>
#include <string>
#include <vector>

#include "core/columns.h"
#include "core/file_entry.h"
#include "core/fs_util.h"
#include "core/listing.h"

namespace fileem::ui {

enum FileRole {
    PathRole = Qt::UserRole + 1,  // QString of the entry's path
    IsDirRole,
};

class FileListModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit FileListModel(QObject* parent = nullptr) : QAbstractTableModel(parent) {}

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    /// Replaces the entries read from the folder (one reset).
    void set_entries(std::vector<FileEntry> entries);
    /// What shows: hidden entries only when asked for, names matching the filter text, in this order.
    void set_view(bool show_hidden, const std::string& filter, listing::SortKey key, bool ascending);

    /// All the entries read, hidden and filtered ones included.
    std::size_t all_count() const { return master_.size(); }
    std::size_t shown_count() const { return order_.size(); }
    const FileEntry& entry(int row) const { return master_[order_[static_cast<std::size_t>(row)]]; }
    /// The row showing `path`, or -1.
    int row_of(const std::filesystem::path& path) const;
    const std::vector<FileEntry>& master() const { return master_; }

private:
    void rebuild();

    std::vector<FileEntry> master_;
    std::vector<std::size_t> order_;  // indices into master_, in display order
    bool show_hidden_ = false;
    std::string filter_;
    listing::SortKey key_ = listing::SortKey::Name;
    bool ascending_ = true;
};

}  // namespace fileem::ui
