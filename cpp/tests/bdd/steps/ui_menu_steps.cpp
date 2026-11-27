// Steps of spec/features/ui/context_menus.feature (M9) and the file-menu steps of the second-side
// scenario in ui/tabs_and_dual_pane.feature. Menus are read two ways, like the Java tests: the model
// the window would show (`file_menu_items`, `tree_menu_items`: "the file menu offers ...", no popup) and
// the menu a real right click opened (a QMenu).
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <filesystem>
#include <functional>
#include <optional>

#include "../../unit/zip_fixtures.h"
#include "core/bookmarks.h"
#include "ops_state.h"
#include "platform/clipboard.h"
#include "platform/shell.h"
#include "ui/context_menu.h"
#include "ui/file_table.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::FileTable;
using fileem::ui::TreeNode;
using namespace fileem::bdd::ui_steps;

/// A menu as the steps look at it: whether it offers a label path and whether that item is enabled.
struct MenuView {
    std::function<std::optional<bool>(const std::string&)> lookup;
    std::string describe;
};

/// "it": the menu the last step looked at.
struct MenuState {
    MenuView last;
    bool trash_set = false;
};

/// The menus offer "Move to Trash" only where the system has a Trash (the driver's default has none, so
/// that Delete asks to delete for good): these scenarios are about a system that has one.
void ensure_trash(World& w) {
    auto& s = w.state<MenuState>();
    if (!s.trash_set) {
        s.trash_set = true;
        w.app().set_trash(std::make_shared<fileem::bdd::TestTrash>(w.config_dir() / "menutrash"));
    }
}

/// "Show in file manager" names the platform's file manager (Explorer on Windows).
std::string platform_label(std::string label) {
    const std::string generic = "file manager";
    if (const auto i = label.find(generic); i != std::string::npos) {
        label.replace(i, generic.size(), fileem::platform::Shell::file_manager_name());
    }
    return label;
}

MenuView view_of(fileem::ui::menu::Items items) {
    auto shared = std::make_shared<fileem::ui::menu::Items>(std::move(items));
    MenuView v;
    v.lookup = [shared](const std::string& label) -> std::optional<bool> {
        const auto* item = fileem::ui::menu::find(*shared, platform_label(label));
        return item == nullptr ? std::nullopt : std::optional<bool>(item->enabled);
    };
    std::string text;
    for (const std::string& l : fileem::ui::menu::labels(*shared)) {
        text += (text.empty() ? "" : ", ") + l;
    }
    v.describe = text;
    return v;
}

MenuView view_of(QMenu* menu) {
    MenuView v;
    QPointer<QMenu> guard(menu);
    v.lookup = [guard](const std::string& label) -> std::optional<bool> {
        if (!guard) {
            return std::nullopt;
        }
        QAction* a = fileem::ui::find_action(guard, platform_label(label));
        return a == nullptr ? std::nullopt : std::optional<bool>(a->isEnabled());
    };
    std::string text;
    for (const QAction* a : menu->actions()) {
        if (!a->isSeparator()) {
            text += (text.empty() ? "" : ", ") + fileem::ui::action_label(a);
        }
    }
    v.describe = text;
    return v;
}

void offers(World& w, const MenuView& view, const std::vector<std::string>& labels) {
    w.state<MenuState>().last = view;
    for (const std::string& l : labels) {
        expect(view.lookup(l).has_value(), "the menu doesn't offer \"" + l + "\" (it has: " + view.describe + ")");
    }
}

void offers_none(World& w, const MenuView& view, const std::vector<std::string>& labels) {
    w.state<MenuState>().last = view;
    for (const std::string& l : labels) {
        expect(!view.lookup(l).has_value(), "the menu offers \"" + l + "\" (it has: " + view.describe + ")");
    }
}

MenuView file_menu(World& w) {
    Driver& d = w.app();
    ensure_trash(w);
    d.wait_idle();
    return view_of(d.main_window().file_menu_items(&d.tab()));
}

QMenu* wait_open_menu(World& w) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.open_menu() != nullptr; }), "no menu is open");
    return d.open_menu();
}

TreeNode* tree_folder(World& w, const fs::path& p) {
    Driver& d = w.app();
    TreeNode* found = nullptr;
    d.wait_idle();
    if (d.tree_node(p) == nullptr) {
        d.expand_in_tree(p.parent_path());  // open the arrows down to the folder, as a user would
    }
    expect(d.wait_until([&] { return (found = d.tree_node(p)) != nullptr; }), "the tree has no item for " + p.string());
    return found;
}

TreeNode* quick_item(World& w, const std::string& label) {
    Driver& d = w.app();
    for (const auto& n : d.tree().tree_model().quick_header()->children) {
        if (n->label == label) {
            return n.get();
        }
    }
    throw std::runtime_error("Quick access has no \"" + label + "\"");
}

MenuView tree_menu(World& w, TreeNode* n) {
    ensure_trash(w);
    return view_of(w.app().main_window().tree_menu_items(n));
}

void choose(World& w, QMenu* menu, const std::string& label) {
    Driver& d = w.app();
    QAction* a = fileem::ui::find_action(menu, platform_label(label));
    expect(a != nullptr, "the menu has no \"" + label + "\"");
    expect(a->isEnabled(), "\"" + label + "\" is disabled");
    a->trigger();
    menu->close();
    d.wait_idle();
}

// ---- files ----

const fileem::bdd::Step file_zip_folder("a file {string}, a zip {string} and a folder {string}",
                                        [](World& w, const StepArgs& a) {
                                            write_file(w.path(a.str(0)), "x");
                                            write_file(w.path(a.str(1)),
                                                       fileem::testing::build_zip({{"inside.txt", "x"}}));
                                            fs::create_directories(w.path(a.str(2)));
                                        });

const fileem::bdd::Step deleted_outside_cmd("I delete {string} outside fileEm", [](World& w, const StepArgs& a) {
    fs::remove_all(w.path(a.str(0)));
});

const fileem::bdd::Step nothing_selected("nothing is selected", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.selected_names().empty(); }),
           "\"" + join(d.selected_names()) + "\" is selected");
});

const fileem::bdd::Step folder_missing("the folder {string} does not exist", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return !fs::exists(w.path(a.str(0))); }), a.str(0) + " still exists");
});

// ---- right clicks and the menu they open ----

const fileem::bdd::Step right_click_row("I right-click {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.wait_idle();
    d.right_click_row(a.str(0));
});

const fileem::bdd::Step right_click_empty("I right-click empty space in the list", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.wait_idle();
    d.right_click_empty();
});

const fileem::bdd::Step shown_and_offers("the menu is shown and offers {string}", [](World& w, const StepArgs& a) {
    offers(w, view_of(wait_open_menu(w)), split_names(a.str(0)));
});

const fileem::bdd::Step menu_offers("the menu offers {string}", [](World& w, const StepArgs& a) {
    offers(w, view_of(wait_open_menu(w)), split_names(a.str(0)));
});

const fileem::bdd::Step menu_shown_for("the menu is shown for {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    QMenu* menu = wait_open_menu(w);
    expect(d.selected_names() == split_names(a.str(0)), "the menu is for \"" + join(d.selected_names()) + "\"");
    offers(w, view_of(menu), {"Open", "Rename"});
    // popped up at the focused row, not at (0,0) or where the mouse was
    FileTable& t = d.table();
    const QPoint want = t.viewport()->mapToGlobal(t.focused_row_point());
    expect(d.wait_until([&] { return menu->pos() == want; }),
           "the menu is at " + std::to_string(menu->pos().x()) + "," + std::to_string(menu->pos().y()) +
               ", not at the focused row " + std::to_string(want.x()) + "," + std::to_string(want.y()));
});

const fileem::bdd::Step selected_and_menu_offers("{string} is selected and the menu offers {string}",
                                                 [](World& w, const StepArgs& a) {
                                                     Driver& d = w.app();
                                                     QMenu* menu = wait_open_menu(w);
                                                     expect(d.selected_names() == split_names(a.str(0)),
                                                            "\"" + join(d.selected_names()) + "\" is selected");
                                                     offers(w, view_of(menu), split_names(a.str(1)));
                                                 });

const fileem::bdd::Step file_menu_offers("the file menu offers {string}", [](World& w, const StepArgs& a) {
    offers(w, file_menu(w), split_names(a.str(0)));
});
const fileem::bdd::Step file_menu_offers2("the file menu offers {string} and {string}",
                                          [](World& w, const StepArgs& a) {
                                              offers(w, file_menu(w), {a.str(0), a.str(1)});
                                          });
const fileem::bdd::Step file_menu_offers3("the file menu offers {string}, {string} and {string}",
                                          [](World& w, const StepArgs& a) {
                                              offers(w, file_menu(w), {a.str(0), a.str(1), a.str(2)});
                                          });

const fileem::bdd::Step it_offers_neither("it offers neither {string} nor {string}", [](World& w, const StepArgs& a) {
    offers_none(w, w.state<MenuState>().last, {a.str(0), a.str(1)});
});
const fileem::bdd::Step it_doesnt_offer("it doesn't offer {string}", [](World& w, const StepArgs& a) {
    offers_none(w, w.state<MenuState>().last, {a.str(0)});
});
const fileem::bdd::Step it_offers_none_of("it offers none of {string}", [](World& w, const StepArgs& a) {
    offers_none(w, w.state<MenuState>().last, split_names(a.str(0)));
});

const fileem::bdd::Step item_disabled("{string} is disabled", [](World& w, const StepArgs& a) {
    const MenuView view = file_menu(w);
    const auto state = view.lookup(a.str(0));
    expect(state.has_value(), "the menu has no \"" + a.str(0) + "\"");
    expect(!*state, "\"" + a.str(0) + "\" is enabled");
});

const fileem::bdd::Step second_side_disabled("{string} and {string} are disabled in the file menu",
                                             [](World& w, const StepArgs& a) {
                                                 const MenuView view = file_menu(w);
                                                 for (std::size_t i = 0; i < 2; ++i) {
                                                     const auto state = view.lookup(a.str(i));
                                                     expect(state.has_value(), "no \"" + a.str(i) + "\" in the file menu");
                                                     expect(!*state, "\"" + a.str(i) + "\" is enabled");
                                                 }
                                             });
const fileem::bdd::Step second_side_enabled("{string} and {string} are enabled in the file menu",
                                            [](World& w, const StepArgs& a) {
                                                const MenuView view = file_menu(w);
                                                for (std::size_t i = 0; i < 2; ++i) {
                                                    const auto state = view.lookup(a.str(i));
                                                    expect(state.has_value(), "no \"" + a.str(i) + "\" in the file menu");
                                                    expect(*state, "\"" + a.str(i) + "\" is disabled");
                                                }
                                            });

// ---- choosing ----

const fileem::bdd::Step choose_empty("I choose {string} in the menu of empty space", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.wait_idle();
    d.right_click_empty();
    choose(w, wait_open_menu(w), a.str(0));
});

const fileem::bdd::Step choose_row("I choose {string} in the menu of {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.wait_idle();
    d.right_click_row(a.str(1));
    choose(w, wait_open_menu(w), a.str(0));
});

const fileem::bdd::Step choose_tree("I choose {string} in the menu of the tree folder {string}",
                                    [](World& w, const StepArgs& a) {
                                        Driver& d = w.app();
                                        TreeNode* n = tree_folder(w, w.path(a.str(1)));
                                        d.wait_idle();
                                        d.tree().scrollTo(d.tree().tree_model().index_of(n));
                                        d.right_click_in_tree(n);
                                        choose(w, wait_open_menu(w), a.str(0));
                                    });

// ---- the tree's menus ----

const fileem::bdd::Step tree_folder_offers("the menu of the tree folder {string} offers {string}",
                                           [](World& w, const StepArgs& a) {
                                               offers(w, tree_menu(w, tree_folder(w, w.path(a.str(0)))),
                                                      split_names(a.str(1)));
                                           });

const fileem::bdd::Step quick_offers("the menu of Quick access {string} offers {string} and {string}",
                                     [](World& w, const StepArgs& a) {
                                         offers(w, tree_menu(w, quick_item(w, a.str(0))), {a.str(1), a.str(2)});
                                     });

const fileem::bdd::Step drive_offers_none("the menu of the system drive offers none of {string}",
                                          [](World& w, const StepArgs& a) {
                                              Driver& d = w.app();
                                              const fs::path root = w.home().root_path();
                                              TreeNode* drive = nullptr;
                                              expect(d.wait_until([&] {
                                                  for (const auto& n : d.tree().tree_model().volumes_header()->children) {
                                                      if (n->path == root) {
                                                          drive = n.get();
                                                      }
                                                  }
                                                  return drive != nullptr;
                                              }),
                                                     "the tree has no drive " + root.string());
                                              offers_none(w, tree_menu(w, drive), split_names(a.str(0)));
                                          });

// ---- bookmarks (the window's list; the tree section and its menus are M14) ----

const fileem::bdd::Step is_bookmarked("{string} is bookmarked", [](World& w, const StepArgs& a) {
    const fs::path dir = w.path(a.str(0));
    if (!w.app_running()) {  // a Given: the session the app starts from has it
        Driver::edit_session(w.config_dir(), [&](fileem::Session& s) { fileem::Bookmarks(s).add(dir); });
        return;
    }
    expect(w.app().main_window().bookmarks().contains(dir), a.str(0) + " is not bookmarked");
});

const fileem::bdd::Step bookmarked_named("{string} is bookmarked with the name {string}",
                                         [](World& w, const StepArgs& a) {
                                             Driver& d = w.app();
                                             const fs::path dir = w.path(a.str(0));
                                             expect(d.wait_until([&] { return d.main_window().bookmarks().contains(dir); }),
                                                    a.str(0) + " is not bookmarked");
                                             const auto b = d.main_window().bookmarks().find(dir);
                                             expect(b && b->name == a.str(1),
                                                    "the bookmark is named \"" + (b ? b->name : "") + "\"");
                                         });

// ---- the shell and the clipboard ----

bool launched(World& w, const std::string& want) {
    return w.app().wait_until([&] {
        const auto all = fileem::platform::Shell::launched();
        return std::find(all.begin(), all.end(), want) != all.end();
    });
}

const fileem::bdd::Step asked_terminal("the app asked to open a terminal in {string}", [](World& w, const StepArgs& a) {
    const std::string want = "terminal " + fileem::fs_util::to_utf8(w.path(a.str(0)));
    expect(launched(w, want), "the app didn't ask to: " + want);
});

const fileem::bdd::Step asked_reveal("the app asked to reveal {string}", [](World& w, const StepArgs& a) {
    const std::string want = "reveal " + fileem::fs_util::to_utf8(w.path(a.str(0)));
    expect(launched(w, want), "the app didn't ask to: " + want);
});

const fileem::bdd::Step clipboard_text("the clipboard text is the full path of {string}",
                                       [](World& w, const StepArgs& a) {
                                           const std::string want = fileem::fs_util::to_utf8(w.path(a.str(0)));
                                           auto& backend = *w.app().main_window().services().clipboard_backend;
                                           std::string got;
                                           expect(w.app().wait_until([&] {
                                               const auto f = backend.get();
                                               const auto it = f.find(fileem::platform::clipboard::kText);
                                               got = it == f.end() ? "" : it->second;
                                               return got == want;
                                           }),
                                                  "the clipboard text is \"" + got + "\"");
                                       });

}  // namespace
