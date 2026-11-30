// Tests of the models behind the file list and the folder tree (the Java FileTab lists and
// FolderItem.syncChildren). They run on the offscreen Qt application; widgets are covered by the
// BDD scenarios.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <catch2/catch_test_macros.hpp>

#include "qt_app.h"
#include "temp_dir.h"
#include "ui/file_list_model.h"
#include "ui/qt_text.h"
#include "ui/tree_model.h"

using namespace fileem;
using fileem::testing::TempDir;
using fileem::testing::write_file;
namespace fs = std::filesystem;

namespace {

std::vector<FileEntry> read_all(const fs::path& dir) {
    std::vector<FileEntry> out;
    for (const auto& e : fs::directory_iterator(dir)) {
        out.push_back(FileEntry::read(e.path()));
    }
    return out;
}

std::vector<std::string> shown(const ui::FileListModel& m) {
    std::vector<std::string> out;
    for (int r = 0; r < m.rowCount(); ++r) {
        out.push_back(m.entry(r).name());
    }
    return out;
}

bool wait_for(const std::function<bool()>& condition) {
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > 10000) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

std::vector<std::string> child_labels(const ui::TreeNode* n) {
    std::vector<std::string> out;
    for (const auto& c : n->children) {
        if (c->kind != ui::TreeNode::Kind::Loading) {
            out.push_back(c->label);
        }
    }
    return out;
}

}  // namespace

TEST_CASE("the file list model shows folders first in natural order", "[qt][ui]") {
    TempDir dir;
    fs::create_directories(dir / "zdir");
    fs::create_directories(dir / "adir");
    write_file(dir / "b10.txt", "x");
    write_file(dir / "A.txt", "x");
    write_file(dir / "b2.txt", "x");
    ui::FileListModel m;
    m.set_entries(read_all(dir.path()));
    m.set_view(false, "", listing::SortKey::Name, true);
    CHECK(shown(m) == std::vector<std::string>{"adir", "zdir", "A.txt", "b2.txt", "b10.txt"});
    CHECK(m.data(m.index(2, 0), Qt::DisplayRole).toString() == "A.txt");
    CHECK(m.row_of(dir / "b2.txt") == 3);
    CHECK(m.row_of(dir / "nothing") == -1);
}

TEST_CASE("hidden entries stay in the model and show without a reload", "[qt][ui]") {
    TempDir dir;
    write_file(dir / "visible", "x");
    write_file(dir / ".hidden", "x");
    testing::make_hidden(dir / ".hidden");
    ui::FileListModel m;
    m.set_entries(read_all(dir.path()));
    m.set_view(false, "", listing::SortKey::Name, true);
    CHECK(shown(m) == std::vector<std::string>{"visible"});
    CHECK(m.all_count() == 2);
    m.set_view(true, "", listing::SortKey::Name, true);
    CHECK(shown(m) == std::vector<std::string>{".hidden", "visible"});
}

TEST_CASE("the filter takes wildcards; the sort keeps folders on top", "[qt][ui]") {
    TempDir dir;
    fs::create_directories(dir / "dir.txt");
    write_file(dir / "a.txt", "1");
    write_file(dir / "b.log", "22");
    write_file(dir / "c.txt", "333");
    ui::FileListModel m;
    m.set_entries(read_all(dir.path()));
    m.set_view(false, "*.txt", listing::SortKey::Size, false);
    CHECK(shown(m) == std::vector<std::string>{"dir.txt", "c.txt", "a.txt"});
    m.set_view(false, "ban", listing::SortKey::Name, true);
    CHECK(m.rowCount() == 0);
    CHECK(m.all_count() == 4);
}

TEST_CASE("the tree model keeps its nodes when the drives change", "[qt][ui]") {
    testing::qt_app();
    TempDir dir;
    ui::Services services(Session::load(dir / "s.properties"));
    ui::TreeModel model(services, [] { return false; });
    const std::vector<platform::Volume> two = {{"/aaa", "A", platform::VolumeKind::System, 5, 10},
                                               {"/bbb", "B", platform::VolumeKind::Local, 5, 10}};
    model.set_volumes(two);
    REQUIRE(model.volumes_header()->children.size() == 2);
    const ui::TreeNode* a = model.volumes_header()->children[0].get();
    CHECK(a->extra == "5 bytes free of 10 bytes");

    // B leaves, C comes, A's space changes: A stays the same node
    model.set_volumes(
        {{"/aaa", "A", platform::VolumeKind::System, 2, 10}, {"/ccc", "C", platform::VolumeKind::Local, 1, 2}});
    REQUIRE(model.volumes_header()->children.size() == 2);
    CHECK(model.volumes_header()->children[0].get() == a);
    CHECK(a->extra == "2 bytes free of 10 bytes");
    CHECK(model.volumes_header()->children[1]->label == "C");
}

TEST_CASE("the tree loads folders lazily and updates them with minimal changes", "[qt][ui]") {
    testing::qt_app();
    TempDir dir;
    fs::create_directories(dir / "root" / "b");
    fs::create_directories(dir / "root" / "a10");
    fs::create_directories(dir / "root" / "a2");
    write_file(dir / "root" / "file.txt", "x");
    ui::Services services(Session::load(dir / "s.properties"));
    ui::TreeModel model(services, [] { return false; });
    model.set_volumes({{dir / "root", "R", platform::VolumeKind::Local, 1, 2}});
    ui::TreeNode* root = model.volumes_header()->children[0].get();

    CHECK(root->children.size() == 1);  // the "Loading..." row
    CHECK(root->children[0]->kind == ui::TreeNode::Kind::Loading);
    bool called = false;
    model.load(root, [&] { called = true; });
    REQUIRE(wait_for([&] { return called; }));
    CHECK(child_labels(root) == std::vector<std::string>{"a2", "a10", "b"});  // folders only, natural order
    const ui::TreeNode* b = root->children[2].get();

    fs::create_directories(dir / "root" / "a5");
    fs::remove(dir / "root" / "a2");
    model.reload(root);
    REQUIRE(wait_for([&] { return child_labels(root) == std::vector<std::string>{"a5", "a10", "b"}; }));
    CHECK(root->children[2].get() == b);  // the untouched folder keeps its node (expansion, selection)

    // loading again once loaded calls back at once
    called = false;
    model.load(root, [&] { called = true; });
    CHECK(called);
}

TEST_CASE("the tree's tooltip shows a folder name that looks like markup as it is", "[qt][ui]") {
    testing::qt_app();
    TempDir dir;
    ui::Services services(Session::load(dir / "s.properties"));
    ui::TreeModel model(services, [] { return false; });
    const fs::path odd = dir / "<img src=x>";
    model.set_volumes({{odd, "odd", platform::VolumeKind::Local, 1, 2}});
    const QModelIndex i = model.index_of(model.volumes_header()->children[0].get());
    CHECK(testing::tooltip_shows(model.data(i, Qt::ToolTipRole).toString()).toStdString() == odd.string());
}

TEST_CASE("the tree marks the current folder and its path", "[qt][ui]") {
    testing::qt_app();
    TempDir dir;
    fs::create_directories(dir / "root" / "x" / "y");
    ui::Services services(Session::load(dir / "s.properties"));
    ui::TreeModel model(services, [] { return false; });
    model.set_volumes({{dir / "root", "R", platform::VolumeKind::Local, 1, 2}});
    ui::TreeNode* root = model.volumes_header()->children[0].get();
    model.load(root, nullptr);
    REQUIRE(wait_for([&] { return root->loaded; }));
    ui::TreeNode* x = root->children[0].get();
    model.load(x, nullptr);
    REQUIRE(wait_for([&] { return x->loaded; }));
    ui::TreeNode* y = x->children[0].get();

    model.set_current(y);
    const auto flag = [&](const ui::TreeNode* n, int role) { return model.data(model.index_of(n), role).toBool(); };
    CHECK(flag(y, ui::CurrentRole));
    CHECK_FALSE(flag(x, ui::CurrentRole));
    CHECK(flag(x, ui::OnPathRole));
    CHECK(flag(root, ui::OnPathRole));
    CHECK_FALSE(flag(model.quick_header(), ui::OnPathRole));

    model.set_current(nullptr);
    CHECK_FALSE(flag(x, ui::OnPathRole));
}
