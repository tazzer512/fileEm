#pragma once
// One side of the window (port of ExplorerSide): the folder tree and the tab next to it. M6 has one
// tab per side; M8 brings tab strips and the second side.

#include <QSplitter>
#include <QWidget>
#include <functional>

#include "ui/file_tab.h"
#include "ui/folder_tree.h"

namespace fileem::ui {

class ExplorerSide : public QWidget {
    Q_OBJECT

public:
    static constexpr int kDefaultTreeWidth = 240;

    /// `id` is "left" or "right": the prefix of the session keys.
    ExplorerSide(Services& services, std::function<bool()> show_hidden, const std::string& id,
                 QWidget* parent = nullptr);

    FolderTree& tree() { return *tree_; }
    FileTab* active_tab() const { return tab_; }
    QSplitter* splitter() const { return splitter_; }

    void set_tree_width(int width);
    int tree_width() const;
    /// Puts this side's state into the session (the tab's folder, the tree's width).
    void save(Session& session) const;

signals:
    /// The active tab completed a navigation.
    void tab_navigated(FileTab* tab);

private:
    std::string id_;
    FolderTree* tree_ = nullptr;
    FileTab* tab_ = nullptr;
    QSplitter* splitter_ = nullptr;
};

}  // namespace fileem::ui
