// Steps of spec/features/ui/folder_tree_and_watching.feature.
#include <QApplication>
#include <QFontInfo>
#include <QMenu>
#include <QScrollBar>
#include <QtTest/QTest>
#include <chrono>

#include "core/os.h"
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
using fileem::ui::FolderTree;
using fileem::ui::TreeNode;
using namespace fileem::bdd::ui_steps;

struct TreeState {
    std::shared_ptr<fileem::bdd::ListingGate> gate;
    fs::path deepest;
    int scroll_before = 0;
    int count_before = 0;
};

/// The node of a folder, waiting for it to appear.
TreeNode* node_of(World& w, const fs::path& p) {
    Driver& d = w.app();
    TreeNode* found = nullptr;
    expect(d.wait_until([&] {
        found = d.tree_node(p);
        return found != nullptr;
    }),
           "the tree has no item for " + p.string());
    return found;
}

bool in_view(FolderTree& tree, TreeNode* node) {
    const QRect r = tree.visualRect(tree.tree_model().index_of(node));
    return !r.isEmpty() && r.top() >= 0 && r.bottom() <= tree.viewport()->height();
}

std::vector<std::string> child_names(TreeNode* n) {
    std::vector<std::string> out;
    for (const auto& c : n->children) {
        if (c->kind != TreeNode::Kind::Loading) {
            out.push_back(c->label);
        }
    }
    return out;
}

// ---- folders ----

const fileem::bdd::Step folders3("the folders {string}, {string} and {string}", [](World& w, const StepArgs& a) {
    for (std::size_t i = 0; i < 3; ++i) {
        fs::create_directories(w.path(a.str(i)));
    }
});

const fileem::bdd::Step folders2("the folders {string} and {string}", [](World& w, const StepArgs& a) {
    fs::create_directories(w.path(a.str(0)));
    fs::create_directories(w.path(a.str(1)));
});

const fileem::bdd::Step many_folders("{int} folders {string} \xE2\x80\xA6 {string}", [](World& w, const StepArgs& a) {
    for (const std::string& n : expand_range(a.str(1), a.str(2))) {
        fs::create_directories(w.path(n));
    }
});

const fileem::bdd::Step many_folders_inside("{int} folders {string} \xE2\x80\xA6 {string} with {string} inside",
                                            [](World& w, const StepArgs& a) {
                                                for (const std::string& n : expand_range(a.str(1), a.str(2))) {
                                                    fs::create_directories(w.path(n));
                                                }
                                                fs::create_directories(w.path(a.str(3)));
                                            });

const fileem::bdd::Step deep_folder("a folder {int} levels deep", [](World& w, const StepArgs& a) {
    fs::path p = w.tmp();
    for (long i = 1; i <= a.integer(0); ++i) {
        p /= "level" + std::to_string(i);
    }
    fs::create_directories(p);
    w.state<TreeState>().deepest = p;
});

const fileem::bdd::Step holding("a folder {string} holding {string} and {string} holding {string}",
                                [](World& w, const StepArgs& a) {
                                    write_file(w.path(a.str(0)) / a.str(1), "x");
                                    write_file(w.path(a.str(2)) / a.str(3), "x");
                                });

// ---- the tree follows the tab ----

const fileem::bdd::Step selected_folder("the tree's selected folder is {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path want = w.path(a.str(0));
    expect(d.wait_until([&] {
        const TreeNode* n = d.tree().selected_node();
        return n != nullptr && n->path == want;
    }),
           "the tree's selected folder is " +
               (d.tree().selected_node() ? d.tree().selected_node()->path.string() : "none"));
});

const fileem::bdd::Step click_quick("I click {string} in the tree's Quick access", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* target = nullptr;
    expect(d.wait_until([&] {
        for (const auto& c : d.tree().tree_model().quick_header()->children) {
            if (c->label == a.str(0)) {
                target = c.get();
            }
        }
        return target != nullptr;
    }),
           "Quick access has no \"" + a.str(0) + "\"");
    d.tree().scrollTo(d.tree().tree_model().index_of(target));
    // the row can be wider than the view (a deep path): click on its first part
    const QRect r = d.tree().visualRect(d.tree().tree_model().index_of(target));
    d.click_at(d.tree().viewport(), QPoint(r.left() + 12, r.center().y()));
});

const fileem::bdd::Step expanded_by_user("the tree has <tmp> and {string} expanded by the user",
                                         [](World& w, const StepArgs& a) {
                                             Driver& d = w.app();
                                             d.expand_in_tree(w.tmp());
                                             d.expand_in_tree(w.path(a.str(0)));
                                         });

const fileem::bdd::Step marks(
    "the tree marks {string} as current and {string}, {string} as on its path", [](World& w, const StepArgs& a) {
        Driver& d = w.app();
        const fs::path cur = w.path(a.str(0));
        expect(d.wait_until([&] {
            TreeNode* c = d.tree_node(cur);
            return c != nullptr && d.tree().current_node() == c;
        }),
               "the tree doesn't mark " + a.str(0) + " as current");
        for (std::size_t i = 1; i <= 2; ++i) {
            TreeNode* n = node_of(w, w.path(a.str(i)));
            expect(d.tree().tree_model().data(d.tree().tree_model().index_of(n), fileem::ui::OnPathRole).toBool(),
                   a.str(i) + " is not on the path");
        }
    });

const fileem::bdd::Step marks_stay("the marks stay while the file list has the focus", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.tab().focus_table();
    d.wait_idle();
    expect(QApplication::focusWidget() == &d.table(), "the list doesn't have the focus");
    expect(d.tree().current_node() != nullptr, "the tree lost its marks");
    const auto idx = d.tree().tree_model().index_of(d.tree().current_node());
    expect(d.tree().tree_model().data(idx, fileem::ui::CurrentRole).toBool(), "the current mark is gone");
});

const fileem::bdd::Step marks_current("the tree marks {string} as current", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path cur = w.path(a.str(0));
    expect(d.wait_until([&] {
        TreeNode* c = d.tree_node(cur);
        return c != nullptr && d.tree().current_node() == c;
    }),
           "the tree doesn't mark " + a.str(0) + " as current");
});

const fileem::bdd::Step folded("{string} was folded again because the tree opened it", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* n = node_of(w, w.path(a.str(0)));
    expect(d.wait_until([&] { return !d.tree().node_expanded(n); }), a.str(0) + " is still expanded");
});

const fileem::bdd::Step still_expanded("{string} is still expanded", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.wait_idle();
    expect(d.tree().node_expanded(node_of(w, w.path(a.str(0)))), a.str(0) + " is not expanded");
});

const fileem::bdd::Step expand_open_open(
    "I expand {string} myself and open {string} and then {string}", [](World& w, const StepArgs& a) {
        Driver& d = w.app();
        d.tree().set_node_expanded(node_of(w, w.path(a.str(0))), true);
        d.wait_idle();
        for (std::size_t i = 1; i <= 2; ++i) {
            d.tab().navigate_to(w.path(a.str(i)));
            d.wait_until([&] { return d.tab().current_dir() == w.path(a.str(i)) && !d.tab().navigating(); });
            d.wait_idle();
        }
    });

const fileem::bdd::Step stay_expanded("{string} and {string} stay expanded", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.wait_idle();
    for (std::size_t i = 0; i < 2; ++i) {
        expect(d.tree().node_expanded(node_of(w, w.path(a.str(i)))), a.str(i) + " was folded");
    }
});

// ---- scrolling ----

const fileem::bdd::Step session_tab("a session whose tab shows {string}", [](World& w, const StepArgs& a) {
    Driver::edit_session(w.config_dir(), [&](fileem::Session& s) {
        s.put("left.tabs", "1");
        s.put("left.selected", "0");
        s.put("left.tab.0", fileem::fs_util::to_utf8(w.path(a.str(0))));
    });
});

const fileem::bdd::Step row_in_view("the tree row of {string} is in view", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path p = w.path(a.str(0));
    expect(d.wait_until([&] {
        TreeNode* n = d.tree_node(p);
        return n != nullptr && in_view(d.tree(), n);
    }),
           "the tree row of " + a.str(0) + " is not in view");
});

const fileem::bdd::Step scroll_away("I scroll the tree away from {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* n = node_of(w, w.path(a.str(0)));
    d.wait_idle();
    QScrollBar* bar = d.tree().verticalScrollBar();
    bar->setValue(bar->minimum());
    if (in_view(d.tree(), n)) {
        bar->setValue(bar->maximum());
    }
    expect(!in_view(d.tree(), n), "the tree is too small to scroll away from the row");
});

const fileem::bdd::Step open_again("I open {string} again from the file list", [](World& w, const StepArgs& a) {
    w.app().tab().navigate_to(w.path(a.str(0)));
    w.app().wait_idle();
});

const fileem::bdd::Step click_partly("I click the partly shown last row {string} in the tree", [](World& w,
                                                                                                  const StepArgs& a) {
    Driver& d = w.app();
    auto& s = w.state<TreeState>();
    TreeNode* n = node_of(w, w.path(a.str(0)));
    d.wait_idle();
    FolderTree& t = d.tree();
    const QModelIndex idx = t.tree_model().index_of(n);
    // scroll until the row is cut off by the bottom edge (as far as the tree can scroll)
    const QRect r = t.visualRect(idx);
    QScrollBar* bar = t.verticalScrollBar();
    bar->setValue(bar->value() + r.top() - (t.viewport()->height() - r.height() / 2));
    d.wait_idle();
    s.scroll_before = bar->value();
    s.count_before = t.scroll_count();
    const QRect now = t.visualRect(idx);
    const int y = std::min(now.bottom(), t.viewport()->height() - 1) - 1;
    d.click_at(t.viewport(), QPoint(now.left() + 12, y));
});

const fileem::bdd::Step did_not_scroll("the tree did not scroll", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    auto& s = w.state<TreeState>();
    d.wait_idle();
    expect(d.tree().verticalScrollBar()->value() == s.scroll_before, "the tree scrolled");
    expect(d.tree().scroll_count() == s.count_before, "the tree scrolled by itself");
});

const fileem::bdd::Step tree_width("the tree is {int} px wide", [](World& w, const StepArgs& a) {
    w.app().main_window().left().set_tree_width(static_cast<int>(a.integer(0)));
    w.app().wait_idle();
});

const fileem::bdd::Step shows_deepest("fileEm shows the deepest folder",
                                      [](World& w, const StepArgs&) { show_folder(w, w.state<TreeState>().deepest); });

const fileem::bdd::Step name_inside("the deepest folder's name starts inside the tree's visible width",
                                    [](World& w, const StepArgs&) {
                                        Driver& d = w.app();
                                        const fs::path p = w.state<TreeState>().deepest;
                                        std::string seen = "never the current node";
                                        const bool inside = d.wait_until([&] {
                                            TreeNode* n = d.tree_node(p);
                                            if (n == nullptr || d.tree().current_node() != n) {
                                                return false;
                                            }
                                            const QRect r = d.tree().visualRect(d.tree().tree_model().index_of(n));
                                            const QScrollBar* h = d.tree().horizontalScrollBar();
                                            // diagnostics for Windows CI, where this failed after the icon font came in
                                            seen = "rect " + std::to_string(r.left()) + "," + std::to_string(r.top()) + " " +
                                                   std::to_string(r.width()) + "x" + std::to_string(r.height()) +
                                                   ", viewport " + std::to_string(d.tree().viewport()->width()) +
                                                   ", scroll " + std::to_string(h->value()) + "/" + std::to_string(h->maximum()) +
                                                   ", font " + QFontInfo(d.tree().font()).family().toStdString() +
                                                   ", indentation " + std::to_string(d.tree().indentation());
                                            return !r.isEmpty() && r.left() >= 0 &&
                                                   r.left() + 40 <= d.tree().viewport()->width();
                                        });
                                        expect(inside, "the deepest folder starts outside the tree's width: " + seen);
                                    });

// ---- the tree's menu ----

const fileem::bdd::Step right_click("I right-click {string} in the tree", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* n = node_of(w, w.path(a.str(0)));
    d.wait_idle();
    d.tree().scrollTo(d.tree().tree_model().index_of(n));
    d.right_click_in_tree(n);
});

const fileem::bdd::Step outlined("{string} is outlined while the menu is open", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* n = node_of(w, w.path(a.str(0)));
    expect(d.tree().tree_model().data(d.tree().tree_model().index_of(n), fileem::ui::ContextRole).toBool(),
           a.str(0) + " is not outlined");
});

const fileem::bdd::Step menu_closes("the menu closes", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    if (d.tree().context_menu() != nullptr) {
        d.tree().context_menu()->close();
    }
    d.wait_until([&] { return d.tree().context_menu() == nullptr; });
});

const fileem::bdd::Step outline_gone("the outline is gone", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] {
        bool any = false;
        d.tree().tree_model().for_each(d.tree().tree_model().root(), [&](TreeNode& n) {
            any =
                any || d.tree().tree_model().data(d.tree().tree_model().index_of(&n), fileem::ui::ContextRole).toBool();
        });
        return !any;
    }),
           "an item is still outlined");
});

// ---- the disk changes ----

const fileem::bdd::Step held("a folder {string} whose listing is held after it was read",
                             [](World& w, const StepArgs& a) {
                                 fs::create_directories(w.path(a.str(0)));
                                 w.state<TreeState>().gate = w.app().hold_listing(w.path(a.str(0)));
                             });

const fileem::bdd::Step created_while_held("{string} is created while the listing is held", [](World& w,
                                                                                               const StepArgs& a) {
    auto& s = w.state<TreeState>();
    expect(w.app().wait_until([&] { return s.gate->is_reached(); }), "the listing was never read");
    write_file(w.path(a.str(0)), "x");
});

const fileem::bdd::Step released("the listing is released",
                                 [](World& w, const StepArgs&) { w.state<TreeState>().gate->release(); });

const fileem::bdd::Step showing_expanded("fileEm is showing {string} with {string} expanded in the tree",
                                         [](World& w, const StepArgs& a) {
                                             show_folder(w, w.path(a.str(0)));
                                             w.app().expand_in_tree(w.path(a.str(1)));
                                             w.app().wait_idle();
                                         });

const fileem::bdd::Step renamed("{string} is renamed to {string} outside fileEm",
                                [](World& w, const StepArgs& a) { fs::rename(w.path(a.str(0)), w.path(a.str(1))); });

const fileem::bdd::Step tree_shows_under("the tree shows {string} under {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* parent = node_of(w, w.path(a.str(1)));
    const auto want = split_names(a.str(0));
    expect(d.wait_until([&] { return child_names(parent) == want; }),
           "the tree shows \"" + join(child_names(parent)) + "\" under " + a.str(1));
});

const fileem::bdd::Step collapse_create("I collapse {string} and {string} is created", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    TreeNode* n = node_of(w, w.path(a.str(0)));
    d.tree().set_node_expanded(n, false);
    d.wait_until([&] { return !n->watched; });
    fs::create_directories(w.path(a.str(1)));
});

const fileem::bdd::Step expand_again("I expand {string} again", [](World& w, const StepArgs& a) {
    w.app().tree().set_node_expanded(node_of(w, w.path(a.str(0))), true);
});

const fileem::bdd::Step tab_opens_and_refresh(
    "the tab opens {string} and a watcher refresh of {string} arrives in the same moment",
    [](World& w, const StepArgs& a) {
        Driver& d = w.app();
        d.tab().navigate_to(w.path(a.str(0)));
        d.tab().request_refresh();  // the watcher's report for the folder just left
    });

const fileem::bdd::Step showing_while_refreshing(
    "fileEm is showing {string} while a refresh of {string} is still listing", [](World& w, const StepArgs& a) {
        fs::create_directories(w.path(a.str(0)));
        show_folder(w, w.path(a.str(0)));
        auto& s = w.state<TreeState>();
        s.gate = w.app().hold_listing(w.path(a.str(1)));
        w.app().tab().refresh();
        expect(w.app().wait_until([&] { return s.gate->is_reached(); }), "the refresh never started listing");
    });

const fileem::bdd::Step opens_cancelling("the tab opens {string}, cancelling the refresh", [](World& w,
                                                                                              const StepArgs& a) {
    Driver& d = w.app();
    fs::create_directories(w.path(a.str(0)));
    d.tab().navigate_to(w.path(a.str(0)));
    expect(d.wait_until([&] { return d.tab().current_dir() == w.path(a.str(0)) && !d.tab().navigating(); }),
           "the tab doesn't show " + a.str(0));
    d.wait_idle();
});

// ---- Quick access and drives ----

const fileem::bdd::Step xdg("the XDG user dirs name the documents folder {string}", [](World& w, const StepArgs& a) {
    if (!fileem::os::is_linux()) {
        throw fileem::bdd::SkipScenario{"user-dirs.dirs is a Linux file"};
    }
    write_file(w.home() / ".config" / "user-dirs.dirs",
               "XDG_DOCUMENTS_DIR=\"$HOME/" + a.str(0) + "\"\nXDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\n");
    for (const char* n : {"Desktop", "Downloads", "Music", "Pictures", "Videos"}) {
        fs::create_directories(w.home() / n);
    }
    fs::create_directories(w.home() / a.str(0));
});

const fileem::bdd::Step quick_lists("Quick access lists {string} where they exist", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    std::vector<std::string> want;
    for (const std::string& n : split_names(a.str(0))) {
        if (n == "Home" || fs::is_directory(w.home() / n)) {
            want.push_back(n);
        }
    }
    const auto labels = [&] { return child_names(d.tree().tree_model().quick_header()); };
    // Java's order is Desktop, Documents, Downloads, Pictures, Music, Videos; the scenario names Music first
    const auto same = [&] {
        auto got = labels();
        auto exp = want;
        std::sort(got.begin(), got.end());
        std::sort(exp.begin(), exp.end());
        return got == exp && !labels().empty() && labels().front() == "Home";
    };
    expect(d.wait_until(same), "Quick access lists \"" + join(labels()) + "\", not \"" + join(want) + "\"");
});

const fileem::bdd::Step drives_free("every drive in the tree shows its free space", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    auto& model = d.tree().tree_model();
    expect(d.wait_until([&] { return !model.volumes_header()->children.empty(); }), "the tree shows no drive");
    expect(d.wait_until([&] {
        const auto& vols = d.main_window().volume_monitor().current();
        std::size_t known = 0;
        for (const auto& v : vols) {
            if (v.free >= 0 && v.total > 0) {
                TreeNode* n = model.find(v.root);
                // a drive in the tree whose space is known says "x free of y"
                bool ok = false;
                for (const auto& c : model.volumes_header()->children) {
                    ok = ok || (c->path == v.root && c->extra.find(" free of ") != std::string::npos);
                }
                if (!ok || n == nullptr) {
                    return false;
                }
                ++known;
            }
        }
        return known > 0 && vols.size() == model.volumes_header()->children.size();
    }),
           "a drive in the tree doesn't show its free space");
});

}  // namespace
