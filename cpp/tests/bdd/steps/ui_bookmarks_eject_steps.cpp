// Steps of spec/features/ui/bookmarks_and_eject.feature (M14): the trees' Bookmarks section and its menus, the Manage
// bookmarks window, the drives' eject button and the eject flow. Drives are fakes: the window's drive list comes from
// a lister the scenario fills, and ejecting goes to a fake ejector (nothing is ever ejected for real). The fake looks
// at the window (tabs, watches) when it starts, on the UI thread, and is held until a step that needs the outcome
// releases it, so the steps can see the window while the eject runs.
#include <QApplication>
#include <QDialog>
#include <QMenu>
#include <QMetaObject>
#include <QPointer>
#include <QPushButton>
#include <QtTest/QTest>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <stdexcept>

#include "core/fs_util.h"
#include "platform/volumes.h"
#include "ui/bookmarks_window.h"
#include "ui/context_menu.h"
#include "ui/explorer_side.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"
#include "ui/qt_text.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::BookmarksWindow;
using fileem::ui::FolderTree;
using fileem::ui::MainWindow;
using fileem::ui::TreeNode;
using namespace fileem::bdd::ui_steps;
using namespace std::chrono_literals;

// ---- the fakes ----

/// What the window looked like when the ejector started.
struct Snapshot {
    std::vector<fs::path> tab_dirs;
    std::vector<fs::path> watched;
};

struct FakeEjector final : fileem::ui::DriveEjector {
    std::mutex mutex;
    std::condition_variable_any cv;
    bool released = false;
    int calls = 0;
    std::vector<std::vector<fs::path>> asked;
    std::optional<Snapshot> snapshot;
    std::vector<fs::path> partitions;  // the drive's other mount points (after the asked root)
    std::string failure;               // the tool's output when it fails
    std::function<Snapshot()> look;    // runs on the UI thread

    std::vector<fs::path> drive(const fs::path& root) override {
        std::vector<fs::path> out{root};
        const std::lock_guard lock(mutex);
        out.insert(out.end(), partitions.begin(), partitions.end());
        return out;
    }

    void eject(const std::vector<fs::path>& roots, const std::stop_token& stop) override {
        // like Java's asyncFx(...).get(): the window as it is when the eject starts
        auto promise = std::make_shared<std::promise<Snapshot>>();
        std::future<Snapshot> seen = promise->get_future();
        std::function<Snapshot()> what;
        {
            const std::lock_guard lock(mutex);
            what = look;
        }
        QMetaObject::invokeMethod(
            qApp, [promise, what] { promise->set_value(what ? what() : Snapshot{}); }, Qt::QueuedConnection);
        const bool got = seen.wait_for(5s) == std::future_status::ready;
        {
            std::unique_lock lock(mutex);
            if (got) {
                snapshot = seen.get();
            }
            ++calls;
            asked.push_back(roots);
            if (!failure.empty()) {
                throw std::runtime_error(fileem::platform::volumes::eject_error(failure));
            }
            // held until a step wants the outcome (bounded: a forgotten release must not hang the run)
            cv.wait_for(lock, stop, 10s, [&] { return released; });
        }
    }

    void release() {
        {
            const std::lock_guard lock(mutex);
            released = true;
        }
        cv.notify_all();
    }
};

struct DriveState {
    std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
    std::shared_ptr<std::vector<fileem::platform::Volume>> drives =
        std::make_shared<std::vector<fileem::platform::Volume>>();
    std::shared_ptr<FakeEjector> ejector;
    bool installed = false;
    std::string last_plugged;
    std::string last_offered;

    ~DriveState() {
        if (ejector) {
            ejector->release();
        }
    }
};

DriveState& drives(World& w) {
    return w.state<DriveState>();
}

/// Waits for the lists and trees to settle (not for operations: a held copy runs on purpose).
void settle(World& w) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    d.wait_until([&] { return !mw.left().busy() && !mw.right().busy(); });
    for (int i = 0; i < 3; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}


/// The fakes go into the running window (started now when needed).
void install(World& w) {
    DriveState& s = drives(w);
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    if (!s.installed) {
        s.installed = true;
        // the system drive stays, as on every machine (an empty list counts as a failed poll and changes nothing)
        s.drives->emplace_back(w.tmp().root_path(), "System", fileem::platform::VolumeKind::System, -1, -1, false);
        auto mutex = s.mutex;
        auto list = s.drives;
        mw.set_volume_lister([mutex, list] {
            const std::lock_guard lock(*mutex);
            return *list;
        });
        s.ejector = std::make_shared<FakeEjector>();
        QPointer<MainWindow> guard(&mw);
        s.ejector->look = [guard] {
            Snapshot snap;
            if (guard) {
                for (fileem::ui::ExplorerSide* side : {&guard->left(), &guard->right()}) {
                    for (fileem::ui::FileTab* t : side->tabs()) {
                        snap.tab_dirs.push_back(t->current_dir());
                    }
                    for (const fs::path& p : side->tree().tree_model().watched_paths()) {
                        snap.watched.push_back(p);
                    }
                }
            }
            return snap;
        };
        mw.set_ejector(s.ejector);
    }
}

TreeNode* drive_node(World& w, const std::string& name) {
    const fs::path root = w.path(name);
    for (const auto& n : w.app().tree().tree_model().volumes_header()->children) {
        if (n->path == root) {
            return n.get();
        }
    }
    return nullptr;
}

/// Adds a drive at `<tmp>/name` and waits until the tree lists it.
void add_drive(World& w, const std::string& name, bool removable) {
    fs::create_directories(w.path(name));
    install(w);
    DriveState& s = drives(w);
    {
        const std::lock_guard lock(*s.mutex);
        s.drives->emplace_back(w.path(name), name,
                               removable ? fileem::platform::VolumeKind::Removable : fileem::platform::VolumeKind::Local,
                               1000000, 2000000, removable);
    }
    Driver& d = w.app();
    d.main_window().volume_monitor().poll_now();
    expect(d.wait_until([&] { return drive_node(w, name) != nullptr; }), "the tree doesn't list the drive " + name);
    settle(w);
}

FakeEjector& ejector(World& w) {
    expect(drives(w).ejector != nullptr, "no fake drive was set up");
    return *drives(w).ejector;
}

bool inside_any(const std::vector<fs::path>& dirs, const fs::path& root) {
    return std::any_of(dirs.begin(), dirs.end(),
                       [&](const fs::path& p) { return fileem::fs_util::is_same_or_inside(p, root); });
}

/// The ejector's look at the window when it started (waits for it to start).
Snapshot started_snapshot(World& w) {
    FakeEjector& e = ejector(w);
    expect(w.app().wait_until([&] {
        const std::lock_guard lock(e.mutex);
        return e.calls > 0;
    }),
           "the ejector never ran");
    const std::lock_guard lock(e.mutex);
    expect(e.snapshot.has_value(), "the ejector could not look at the window");
    return *e.snapshot;
}

/// The roots of each call once the eject ended (released first).
std::vector<std::vector<fs::path>> asked(World& w) {
    FakeEjector& e = ejector(w);
    e.release();
    Driver& d = w.app();
    d.wait_until([&] { return d.dialog() != nullptr; });  // its message: the eject flow ended
    const std::lock_guard lock(e.mutex);
    return e.asked;
}

// ---- menus ----

QMenu* open_tree_menu(World& w, TreeNode* n) {
    Driver& d = w.app();
    settle(w);
    d.tree().scrollTo(d.tree().tree_model().index_of(n));
    d.right_click_in_tree(n);
    expect(d.wait_until([&] { return d.open_menu() != nullptr; }), "no menu opened");
    return d.open_menu();
}

void choose(World& w, QMenu* menu, const std::string& label) {
    QAction* a = fileem::ui::find_action(menu, label);
    expect(a != nullptr, "the menu has no \"" + label + "\"");
    expect(a->isEnabled(), "\"" + label + "\" is disabled");
    a->trigger();
    menu->close();
    settle(w);
}

/// The item's menu item `label`: nullopt when the menu doesn't have it, else whether it is enabled.
std::optional<bool> tree_item(World& w, TreeNode* n, const std::string& label) {
    QMenu* menu = open_tree_menu(w, n);
    QAction* a = fileem::ui::find_action(menu, label);
    std::optional<bool> out = a == nullptr ? std::nullopt : std::optional<bool>(a->isEnabled());
    menu->close();
    settle(w);
    return out;
}

// ---- bookmarks in the trees ----

std::vector<std::pair<std::string, fs::path>> tree_bookmarks(FolderTree& tree) {
    std::vector<std::pair<std::string, fs::path>> out;
    if (tree.tree_model().bookmarks_shown()) {
        for (const auto& n : tree.tree_model().bookmarks_header()->children) {
            out.emplace_back(n->label, n->path);
        }
    }
    return out;
}

std::string bookmark_labels(FolderTree& tree) {
    std::vector<std::string> names;
    for (const auto& b : tree_bookmarks(tree)) {
        names.push_back(b.first);
    }
    return join(names);
}

TreeNode* bookmark_node(World& w, const std::string& label) {
    FolderTree& tree = w.app().tree();
    if (tree.tree_model().bookmarks_shown()) {
        for (const auto& n : tree.tree_model().bookmarks_header()->children) {
            if (n->label == label) {
                return n.get();
            }
        }
    }
    throw std::runtime_error("the tree has no bookmark \"" + label + "\" (it has: " + bookmark_labels(tree) + ")");
}

/// Bookmarks folders before the app starts (in its session) or in the running app.
void bookmark(World& w, const fs::path& dir, const std::string& name = {}) {
    if (!w.app_running()) {
        Driver::edit_session(w.config_dir(), [&](fileem::Session& s) {
            fileem::Bookmarks b(s);
            name.empty() ? b.add(dir) : b.add(dir, name);
        });
        return;
    }
    fileem::Bookmarks& b = w.app().main_window().bookmarks();
    name.empty() ? b.add(dir) : b.add(dir, name);
}

const fileem::bdd::Step showing_with_second("fileEm is showing {string} with the second side shown",
                                            [](World& w, const StepArgs& a) {
                                                const fs::path dir = w.path(a.str(0));
                                                if (!w.app_running()) {
                                                    Driver::edit_session(w.config_dir(), [](fileem::Session& s) {
                                                        s.put_bool("dual", true);
                                                    });
                                                }
                                                show_folder(w, dir);
                                                w.app().main_window().set_dual(true);
                                                settle(w);
                                            });

const fileem::bdd::Step no_section("neither tree has a Bookmarks section", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    expect(d.wait_until([&] {
        return !mw.left().tree().tree_model().bookmarks_shown() && !mw.right().tree().tree_model().bookmarks_shown();
    }),
           "a tree shows a Bookmarks section");
});

const fileem::bdd::Step both_list("both trees list the bookmark {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    const std::vector<std::pair<std::string, fs::path>> want{{a.str(0), w.path(a.str(0))}};
    for (fileem::ui::ExplorerSide* side : {&mw.left(), &mw.right()}) {
        FolderTree& tree = side->tree();
        expect(d.wait_until([&] { return tree_bookmarks(tree) == want; }),
               "a tree lists the bookmarks \"" + bookmark_labels(tree) + "\"");
        // the section sits right below Quick access, opened
        // (the C++ app's Recent files section is above Quick access: count from Quick access)
        expect(tree.tree_model().bookmarks_shown() &&
                   tree.tree_model().bookmarks_header()->row() == tree.tree_model().quick_header()->row() + 1,
               "the Bookmarks section is not right below Quick access");
        expect(tree.isExpanded(tree.tree_model().index_of(tree.tree_model().bookmarks_header())),
               "the Bookmarks section is folded");
    }
});

const fileem::bdd::Step click_bookmark("I click the bookmark {string} in the tree", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    settle(w);
    FolderTree& tree = d.tree();
    TreeNode* n = nullptr;
    expect(d.wait_until([&] {
        try {
            n = bookmark_node(w, a.str(0));
        } catch (const std::runtime_error&) {
            n = nullptr;
        }
        return n != nullptr;
    }),
           "the tree has no bookmark \"" + a.str(0) + "\"");
    const QModelIndex i = tree.tree_model().index_of(n);
    tree.scrollTo(i);
    const QRect r = tree.visualRect(i);
    d.click_at(tree.viewport(), QPoint(r.left() + 12, r.center().y()));
    settle(w);
});

const fileem::bdd::Step two_bookmarked("the folders {string} and {string}, bookmarked in that order",
                                       [](World& w, const StepArgs& a) {
                                           for (int i = 0; i < 2; ++i) {
                                               fs::create_directories(w.path(a.str(i)));
                                               bookmark(w, w.path(a.str(i)));
                                           }
                                       });

const fileem::bdd::Step choose_bookmark("I choose {string} in the menu of the bookmark {string}",
                                        [](World& w, const StepArgs& a) {
                                            settle(w);
                                            choose(w, open_tree_menu(w, bookmark_node(w, a.str(1))), a.str(0));
                                        });

const fileem::bdd::Step tree_lists("the tree lists the bookmarks {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return bookmark_labels(d.tree()) == a.str(0); }),
           "the tree lists the bookmarks \"" + bookmark_labels(d.tree()) + "\"");
});

const fileem::bdd::Step still_exists("the folder {string} still exists", [](World& w, const StepArgs& a) {
    expect(fs::is_directory(w.path(a.str(0))), "the folder \"" + a.str(0) + "\" is gone");
});

const fileem::bdd::Step now_offers("the menu of {string} now offers {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    settle(w);
    d.right_click_row(a.str(0));
    expect(d.wait_until([&] { return d.open_menu() != nullptr; }), "no menu opened");
    QMenu* menu = d.open_menu();
    const bool has = fileem::ui::find_action(menu, a.str(1)) != nullptr;
    menu->close();
    settle(w);
    expect(has, "the menu of \"" + a.str(0) + "\" doesn't offer \"" + a.str(1) + "\"");
});

const fileem::bdd::Step bookmarked_as("a folder {string} bookmarked as {string}", [](World& w, const StepArgs& a) {
    fs::create_directories(w.path(a.str(0)));
    bookmark(w, w.path(a.str(0)), a.str(1));
});

const fileem::bdd::Step lists_for("the tree lists the bookmark {string} for {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const std::vector<std::pair<std::string, fs::path>> want{{a.str(0), w.path(a.str(1))}};
    expect(d.wait_until([&] { return tree_bookmarks(d.tree()) == want; }),
           "the tree lists the bookmarks \"" + bookmark_labels(d.tree()) + "\"");
});

// ---- the Manage bookmarks window ----

BookmarksWindow& manage_window(World& w) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.main_window().bookmarks_window() != nullptr; }),
           "the Manage bookmarks window is not open");
    BookmarksWindow* bw = d.main_window().bookmarks_window();
    expect(d.wait_until([&] { return bw->isVisible(); }), "the Manage bookmarks window is not shown");
    return *bw;
}

void click_there(World& w, const std::string& folder, const QString& button) {
    BookmarksWindow& bw = manage_window(w);
    expect(bw.select(w.path(folder)), "the window doesn't list \"" + folder + "\"");
    QPushButton* b = bw.button(button);
    expect(b != nullptr && b->isEnabled(), "no enabled " + fileem::ui::utf8(button) + " button");
    QTest::mouseClick(b, Qt::LeftButton);
    settle(w);
}

const fileem::bdd::Step window_lists("the Manage bookmarks window lists {int} bookmarks", [](World& w, const StepArgs& a) {
    BookmarksWindow& bw = manage_window(w);
    expect(w.app().wait_until([&] { return bw.list()->count() == a.integer(0); }),
           "the window lists " + std::to_string(bw.list()->count()));
});

const fileem::bdd::Step move_down_there("I move {string} down there",
                                        [](World& w, const StepArgs& a) { click_there(w, a.str(0), "Move down"); });

const fileem::bdd::Step remove_there("I remove {string} there",
                                     [](World& w, const StepArgs& a) { click_there(w, a.str(0), "Remove"); });

const fileem::bdd::Step left_and_shows("{int} bookmark is left and the window's list shows {int}",
                                       [](World& w, const StepArgs& a) {
                                           Driver& d = w.app();
                                           BookmarksWindow& bw = manage_window(w);
                                           expect(d.wait_until([&] {
                                               return static_cast<int>(d.main_window().bookmarks().items().size()) ==
                                                          a.integer(0) &&
                                                      bw.list()->count() == a.integer(1);
                                           }),
                                                  "the window's list shows " + std::to_string(bw.list()->count()));
                                       });

const fileem::bdd::Step bookmarks_open("fileEm is showing <tmp> with the bookmarks window open",
                                       [](World& w, const StepArgs&) {
                                           show_folder(w, w.tmp());
                                           w.app().main_window().manage_bookmarks();
                                           manage_window(w);
                                       });

// ---- drives ----

const fileem::bdd::Step removable_and_fixed("a removable drive {string} and a fixed drive {string}",
                                            [](World& w, const StepArgs& a) {
                                                add_drive(w, a.str(0), true);
                                                add_drive(w, a.str(1), false);
                                            });

const fileem::bdd::Step removable("a removable drive {string}",
                                  [](World& w, const StepArgs& a) { add_drive(w, a.str(0), true); });

const fileem::bdd::Step removable_with_folder("a removable drive {string} with a folder {string}",
                                              [](World& w, const StepArgs& a) {
                                                  add_drive(w, a.str(0), true);
                                                  fs::create_directories(w.path(a.str(1)));
                                              });

const fileem::bdd::Step removable_expanded("a removable drive {string} expanded in the tree",
                                           [](World& w, const StepArgs& a) {
                                               fs::create_directories(w.path(a.str(0) + "/photos"));
                                               add_drive(w, a.str(0), true);
                                               Driver& d = w.app();
                                               TreeNode* n = drive_node(w, a.str(0));
                                               d.tree().set_node_expanded(n, true);  // what the arrow does
                                               expect(d.wait_until([&] { return n->loaded; }), "the drive didn't load");
                                               settle(w);
                                           });

const fileem::bdd::Step partitions("a removable drive with partitions {string} and {string}",
                                   [](World& w, const StepArgs& a) {
                                       fs::create_directories(w.path(a.str(1)));
                                       add_drive(w, a.str(0), true);
                                       const std::lock_guard lock(ejector(w).mutex);
                                       ejector(w).partitions = {w.path(a.str(1))};
                                   });

const fileem::bdd::Step failing("a removable drive {string} whose ejector fails with {string}",
                                [](World& w, const StepArgs& a) {
                                    add_drive(w, a.str(0), true);
                                    const std::lock_guard lock(ejector(w).mutex);
                                    ejector(w).failure = a.str(1);
                                });

const fileem::bdd::Step tab_on("a tab showing a folder on {string}", [](World& w, const StepArgs& a) {
    fs::create_directories(w.path(a.str(0) + "/sub"));
    show_folder(w, w.path(a.str(0) + "/sub"));
});

const fileem::bdd::Step drive_offers("the menu of the drive {string} offers {string}", [](World& w, const StepArgs& a) {
    TreeNode* n = drive_node(w, a.str(0));
    expect(n != nullptr, "the tree doesn't list the drive " + a.str(0));
    expect(tree_item(w, n, a.str(1)).value_or(false), "the drive's menu doesn't offer an enabled \"" + a.str(1) + "\"");
    drives(w).last_offered = a.str(1);
});

const fileem::bdd::Step others_dont("the menus of the drive {string} and of a plain folder don't",
                                    [](World& w, const StepArgs& a) {
                                        const std::string label = drives(w).last_offered;
                                        TreeNode* disk = drive_node(w, a.str(0));
                                        expect(disk != nullptr, "the tree doesn't list the drive " + a.str(0));
                                        expect(!tree_item(w, disk, label).has_value(),
                                               "the fixed drive's menu offers \"" + label + "\"");
                                        // a plain folder of the same path (Java: TreeNode.folder(root))
                                        const TreeNode folder(TreeNode::Kind::Folder, disk->path, a.str(0));
                                        const auto items = w.app().main_window().tree_menu_items(&folder);
                                        expect(fileem::ui::menu::find(items, label) == nullptr,
                                               "a plain folder's menu offers \"" + label + "\"");
                                    });

const fileem::bdd::Step has_button("the tree row of {string} has an eject button", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* n = drive_node(w, a.str(0));
    expect(n != nullptr, "the tree doesn't list the drive " + a.str(0));
    d.tree().scrollTo(d.tree().tree_model().index_of(n));
    settle(w);
    const QRect r = d.tree().eject_button_rect(n);
    expect(!r.isEmpty() && d.tree().viewport()->rect().intersects(r), "the drive's row has no eject button in view");
    for (const auto& v : d.tree().tree_model().volumes_header()->children) {
        if (!v->ejectable) {
            expect(d.tree().eject_button_rect(v.get()).isEmpty(), "a fixed drive's row has an eject button");
        }
    }
});

const fileem::bdd::Step click_eject("I click the eject button of {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    settle(w);
    TreeNode* n = drive_node(w, a.str(0));
    expect(n != nullptr, "the tree doesn't list the drive " + a.str(0));
    FolderTree& tree = d.tree();
    tree.scrollTo(tree.tree_model().index_of(n));
    const QRect r = tree.eject_button_rect(n);
    expect(!r.isEmpty(), "the drive's row has no eject button");
    const TreeNode* selected_before = tree.selected_node();
    QTest::mouseClick(tree.viewport(), Qt::LeftButton, Qt::NoModifier, r.center());
    QCoreApplication::processEvents();
    expect(tree.selected_node() == selected_before, "the click on the eject button selected the drive");
});

const fileem::bdd::Step eject_it("I eject {string}", [](World& w, const StepArgs& a) {
    TreeNode* n = drive_node(w, a.str(0));
    expect(n != nullptr, "the tree doesn't list the drive " + a.str(0));
    choose(w, open_tree_menu(w, n), "Eject");
});

const fileem::bdd::Step tab_left("the tab has left the drive before the ejector runs", [](World& w, const StepArgs&) {
    const Snapshot snap = started_snapshot(w);
    for (const auto& v : w.app().tree().tree_model().volumes_header()->children) {
        expect(!v->ejectable || !inside_any(snap.tab_dirs, v->path), "a tab was still on the drive when the ejector ran");
    }
});

const fileem::bdd::Step menu_disabled("while ejecting the drive's menu shows Eject disabled",
                                      [](World& w, const StepArgs&) {
                                          started_snapshot(w);  // it is running (held)
                                          TreeNode* n = nullptr;
                                          for (const auto& v : w.app().tree().tree_model().volumes_header()->children) {
                                              n = v->ejectable && n == nullptr ? v.get() : n;
                                          }
                                          expect(n != nullptr, "no removable drive");
                                          expect(w.app().main_window().is_ejecting(n->path), "the drive is not being ejected");
                                          expect(tree_item(w, n, "Eject") == std::optional<bool>(false),
                                                 "Eject is not shown disabled");
                                          // nor does its button start a second one (shown disabled)
                                          expect(w.app().tree().tree_model().data(
                                                     w.app().tree().tree_model().index_of(n), fileem::ui::EjectingRole)
                                                     .toBool(),
                                                 "the drive's row doesn't show it is being ejected");
                                      });

const fileem::bdd::Step asked_once("the ejector was asked for {string} once", [](World& w, const StepArgs& a) {
    const auto calls = asked(w);
    expect(calls.size() == 1, "the ejector was asked " + std::to_string(calls.size()) + " times");
    expect(calls[0] == std::vector<fs::path>{w.path(a.str(0))}, "the ejector was asked for other drives");
    expect(w.app().wait_until([&] { return !w.app().main_window().is_ejecting(w.path(a.str(0))); }),
           "the drive is still marked as being ejected");
});

const fileem::bdd::Step asked_together("the ejector was asked for {string} together", [](World& w, const StepArgs& a) {
    const auto calls = asked(w);
    std::vector<fs::path> want;
    for (const std::string& n : split_names(a.str(0))) {
        want.push_back(w.path(n));
    }
    expect(calls.size() == 1 && calls[0] == want, "the ejector was not asked for exactly those, once");
});

const fileem::bdd::Step tab_left_named("the tab left {string} before the ejector ran", [](World& w, const StepArgs& a) {
    const Snapshot snap = started_snapshot(w);
    expect(!inside_any(snap.tab_dirs, w.path(a.str(0))), "a tab was still on " + a.str(0) + " when the ejector ran");
});

const fileem::bdd::Step watches("the tree watches {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path p = w.path(a.str(0));
    expect(d.wait_until([&] {
        const auto watched = d.tree().tree_model().watched_paths();
        return std::find(watched.begin(), watched.end(), p) != watched.end();
    }),
           "the tree doesn't watch " + a.str(0));
});

const fileem::bdd::Step nothing_watched("nothing under {string} is watched when the ejector runs",
                                        [](World& w, const StepArgs& a) {
                                            const Snapshot snap = started_snapshot(w);
                                            expect(!inside_any(snap.watched, w.path(a.str(0))),
                                                   "the tree still watched the drive when the ejector ran");
                                        });

const fileem::bdd::Step nothing_ejected("nothing was ejected", [](World& w, const StepArgs&) {
    FakeEjector& e = ejector(w);
    const std::lock_guard lock(e.mutex);
    expect(e.calls == 0, "the ejector ran");
});

const fileem::bdd::Step not_ejecting("{string} is not being ejected", [](World& w, const StepArgs& a) {
    expect(!w.app().main_window().is_ejecting(w.path(a.str(0))), a.str(0) + " is still being ejected");
});

const fileem::bdd::Step again("{string} can be ejected again", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return !d.main_window().is_ejecting(w.path(a.str(0))); }), "it is still being ejected");
    if (QDialog* dialog = d.dialog()) {
        d.click_dialog_button("OK");
        static_cast<void>(dialog);
    }
    TreeNode* n = drive_node(w, a.str(0));
    expect(n != nullptr, "the tree no longer lists the drive");
    expect(tree_item(w, n, "Eject") == std::optional<bool>(true), "Eject is not offered enabled");
});

const fileem::bdd::Step plugged("a removable drive {string} is plugged in", [](World& w, const StepArgs& a) {
    fs::create_directories(w.path(a.str(0)));
    install(w);
    DriveState& s = drives(w);
    const std::lock_guard lock(*s.mutex);
    s.drives->emplace_back(w.path(a.str(0)), a.str(0), fileem::platform::VolumeKind::Removable, 1000, 2000, true);
    s.last_plugged = a.str(0);  // no poll asked for: the polling finds it
});

const fileem::bdd::Step lists_within("the tree lists {string} within {int} s", [](World& w, const StepArgs& a) {
    // one poll interval, plus the listing's own time
    const auto limit = std::chrono::seconds(a.integer(1)) + 1s;
    expect(w.app().wait_until([&] { return drive_node(w, a.str(0)) != nullptr; },
                              std::chrono::duration_cast<std::chrono::milliseconds>(limit)),
           "the tree doesn't list " + a.str(0));
});

const fileem::bdd::Step removed("it is removed", [](World& w, const StepArgs&) {
    DriveState& s = drives(w);
    const fs::path root = w.path(s.last_plugged);
    const std::lock_guard lock(*s.mutex);
    s.drives->erase(std::remove_if(s.drives->begin(), s.drives->end(),
                                   [&](const fileem::platform::Volume& v) { return v.root == root; }),
                    s.drives->end());
});

const fileem::bdd::Step no_longer("the tree no longer lists it", [](World& w, const StepArgs&) {
    const std::string name = drives(w).last_plugged;
    expect(w.app().wait_until([&] { return drive_node(w, name) == nullptr; }, 6s), "the tree still lists " + name);
});

}  // namespace

namespace fileem::bdd::ui_steps {

void release_ejector(World& w) {
    if (w.state<DriveState>().ejector) {
        w.state<DriveState>().ejector->release();
    }
}

}  // namespace fileem::bdd::ui_steps
