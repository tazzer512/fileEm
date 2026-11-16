#include "ui/explorer_side.h"

#include <QHBoxLayout>

#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

ExplorerSide::ExplorerSide(Services& services, std::function<bool()> show_hidden, const std::string& id,
                           QWidget* parent)
    : QWidget(parent), id_(id) {
    setObjectName(QStringLiteral("explorer-side"));
    Session& session = *services.session;

    // the saved folder; the tab finds the nearest existing one in its job (no disk access here)
    const int selected = std::max(0, session.get_int(id + ".selected", 0));
    fs::path start;
    if (const auto saved = session.get(id + ".tab." + std::to_string(selected))) {
        if (!text::is_blank(*saved)) {
            start = fs_util::from_utf8(*saved);
        }
    }
    if (start.empty()) {
        start = os::home();
    }

    tree_ = new FolderTree(services, show_hidden);
    tab_ = new FileTab(services, show_hidden, start);
    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setObjectName(QStringLiteral("sides-split"));
    splitter_->addWidget(tree_);
    splitter_->addWidget(tab_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 1);
    splitter_->setCollapsible(0, false);
    splitter_->setChildrenCollapsible(false);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter_);
    set_tree_width(session.get_int(id + ".treeWidth", kDefaultTreeWidth));

    connect(tree_, &FolderTree::navigate_requested, this, [this](const fs::path& p) { tab_->navigate_to(p); });
    connect(tab_, &FileTab::navigated, this, [this](FileTab* t) {
        tree_->reveal(t->current_dir());
        emit tab_navigated(t);
    });
    connect(tab_, &FileTab::folders_changed, this, [this](const fs::path& dir) { tree_->refresh_dir(dir); });
}

void ExplorerSide::set_tree_width(int width) {
    splitter_->setSizes({std::max(80, width), 800});
}

int ExplorerSide::tree_width() const {
    return splitter_->sizes().value(0);
}

void ExplorerSide::save(Session& s) const {
    // The Java app keeps all tabs of a side under <id>.tab.<i>: only this side's selected tab is
    // known here, so the other tabs' keys stay as they are.
    const int tabs = std::max(1, s.get_int(id_ + ".tabs", 1));
    const int selected = std::max(0, std::min(s.get_int(id_ + ".selected", 0), tabs - 1));
    s.put_int(id_ + ".tabs", tabs);
    s.put_int(id_ + ".selected", selected);
    if (!tab_->current_dir().empty()) {
        s.put(id_ + ".tab." + std::to_string(selected), fs_util::to_utf8(tab_->current_dir()));
    } else if (!s.get(id_ + ".tab." + std::to_string(selected))) {
        s.put(id_ + ".tab." + std::to_string(selected), fs_util::to_utf8(os::home()));
    }
    if (tree_width() > 0) {
        s.put_int(id_ + ".treeWidth", tree_width());
    }
}

}  // namespace fileem::ui
