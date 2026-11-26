// Steps of spec/features/ui/tabs_and_dual_pane.feature and the session scenarios of
// ui/themes_session_properties.feature (M8): tabs, the second side, the F-key bar, F5/F6, and the
// session coming back after a restart or a kill.
//
// A scenario that starts with the state it wants ("fileEm shows ...") writes it into the session
// before the window exists (the way a user's last session would), and drives the open window when
// the app is already running.
#include <QApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QTabBar>
#include <QWindow>
#include <QtTest/QTest>
#include <algorithm>
#include <fstream>

#include "core/fs_util.h"
#include "core/properties.h"
#include "ui/explorer_side.h"
#include "ui/main_window.h"
#include "ui/qt_text.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::ExplorerSide;
using fileem::ui::FileTab;
using fileem::ui::MainWindow;
using namespace fileem::bdd::ui_steps;

struct TabsState {
    int width = 0;
    int height = 0;
    int tree_width = 0;
    std::string saved_file;  // what a killed app leaves behind
};

fs::path make_folder(World& w, const std::string& name) {
    const fs::path p = w.path(name);
    fs::create_directories(p);
    return p;
}

std::string u8(const fs::path& p) {
    return fileem::fs_util::to_utf8(p);
}

MainWindow& window(World& w) {
    return w.app().main_window();
}

ExplorerSide& side_named(World& w, const std::string& name) {
    return name == "left" ? window(w).left() : window(w).right();
}

int ordinal(const std::string& word) {
    if (word == "first") {
        return 0;
    }
    if (word == "second") {
        return 1;
    }
    if (word == "third") {
        return 2;
    }
    throw std::runtime_error("unknown ordinal \"" + word + "\"");
}

/// The state of a scenario's start: tabs of the left side (the selected one), the right side's folder.
void start_with(World& w, const std::vector<fs::path>& left_tabs, int selected, const std::optional<fs::path>& right,
                bool dual) {
    if (!w.app_running()) {
        Driver::edit_session(w.config_dir(), [&](fileem::Session& s) {
            s.put_int("left.tabs", static_cast<long long>(left_tabs.size()));
            s.put_int("left.selected", selected);
            for (std::size_t i = 0; i < left_tabs.size(); ++i) {
                s.put("left.tab." + std::to_string(i), u8(left_tabs[i]));
            }
            if (right) {
                s.put("right.tabs", "1");
                s.put("right.selected", "0");
                s.put("right.tab.0", u8(*right));
            }
            s.put_bool("dual", dual);
        });
    }
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    // an app that already runs is driven like a user would
    ExplorerSide& left = mw.left();
    while (left.tab_count() < static_cast<int>(left_tabs.size())) {
        left.new_tab(left_tabs[static_cast<std::size_t>(left.tab_count())], false);
    }
    const auto shown = left.tabs();
    for (std::size_t i = 0; i < left_tabs.size(); ++i) {
        if (shown[i]->saved_dir() != left_tabs[i]) {
            shown[i]->navigate_to(left_tabs[i]);
        }
    }
    left.select_tab(shown[static_cast<std::size_t>(selected)]);
    if (right && mw.right().active_tab()->saved_dir() != *right) {
        mw.right().active_tab()->navigate_to(*right);
    }
    mw.set_dual(dual);
    expect(d.wait_until([&] {
        for (std::size_t i = 0; i < left_tabs.size(); ++i) {
            if (left.tabs()[i]->current_dir() != left_tabs[i] || left.tabs()[i]->navigating()) {
                return false;
            }
        }
        return !right || (mw.right().active_tab()->current_dir() == *right && !mw.right().active_tab()->navigating());
    }),
           "the tabs don't show the folders");
    d.wait_idle();
    mw.left().active_tab()->focus_table();
}

std::vector<std::string> titles(ExplorerSide& s) {
    std::vector<std::string> out;
    for (int i = 0; i < s.tab_count(); ++i) {
        out.push_back(fileem::ui::utf8(s.tab_title(i)));
    }
    return out;
}

/// A mouse drag on a widget: press, a series of moves with the button held, release (the events a user's
/// hand makes; QTabBar starts a tab's drag only from moves that carry the pressed button).
void drag_in_widget(Driver& d, QWidget* widget, const QPoint& from, const QPoint& to) {
    const auto send = [&](QEvent::Type type, const QPoint& pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent e(type, pos, widget->mapToGlobal(pos), button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(widget, &e);
    };
    send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    const int steps = 12;
    for (int i = 1; i <= steps; ++i) {
        send(QEvent::MouseMove, from + (to - from) * i / steps, Qt::NoButton, Qt::LeftButton);
        QCoreApplication::processEvents();
    }
    send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    d.wait_until([] { return false; }, std::chrono::milliseconds(300));  // the tab slides into place
}

// ---- tabs ----

const fileem::bdd::Step has_tabs("^the left side has (\\d+) tabs?$", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const int want = std::stoi(a.str(0));
    expect(d.wait_until([&] { return d.main_window().left().tab_count() == want; }),
           "the left side has " + std::to_string(d.main_window().left().tab_count()) + " tabs, not " + a.str(0));
});

const fileem::bdd::Step showing_in_tabs("fileEm is showing <tmp> in {int} tabs", [](World& w, const StepArgs& a) {
    const std::vector<fs::path> tabs(static_cast<std::size_t>(a.integer(0)), w.tmp());
    start_with(w, tabs, 0, std::nullopt, false);
});

const fileem::bdd::Step showing_tabs_on("fileEm is showing tabs on {string}", [](World& w, const StepArgs& a) {
    std::vector<fs::path> tabs;
    for (const std::string& n : split_names(a.str(0))) {
        tabs.push_back(make_folder(w, n));
    }
    start_with(w, tabs, 0, std::nullopt, false);
});

const fileem::bdd::Step middle_click("I middle-click the {word} tab", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    QTabBar* bar = d.main_window().active_side().tab_bar();
    const int i = ordinal(a.str(0));
    QWindow* win = bar->window()->windowHandle();
    QTest::mouseClick(win, Qt::MiddleButton, Qt::NoModifier, bar->mapTo(bar->window(), bar->tabRect(i).center()));
    d.wait_until([] { return false; }, std::chrono::milliseconds(50));
});

const fileem::bdd::Step choose_in_tab_menu("I choose {string} in the tab menu of the {word} tab",
                                           [](World& w, const StepArgs& a) {
                                               Driver& d = w.app();
                                               ExplorerSide& side = d.main_window().active_side();
                                               FileTab* tab =
                                                   side.tabs().at(static_cast<std::size_t>(ordinal(a.str(1))));
                                               const auto menu = side.tab_menu(tab);
                                               for (QAction* act : menu->actions()) {
                                                   if (act->text() == fileem::ui::qstr(a.str(0))) {
                                                       expect(act->isEnabled(),
                                                              "\"" + a.str(0) + "\" is disabled in the tab menu");
                                                       act->trigger();
                                                       d.wait_idle();
                                                       return;
                                                   }
                                               }
                                               throw std::runtime_error("the tab menu has no \"" + a.str(0) + "\"");
                                           });

const fileem::bdd::Step second_with_tab("the second side is shown with a tab on <tmp>", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    expect(d.wait_until([&] {
        return mw.is_dual() && mw.right().isVisible() && mw.right().active_tab()->current_dir() == w.tmp();
    }),
           "the second side doesn't show a tab on <tmp>");
});

const fileem::bdd::Step drag_tab("I drag the tab {string} before {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    ExplorerSide& side = d.main_window().active_side();
    const auto names = titles(side);
    const auto from = std::find(names.begin(), names.end(), a.str(0));
    const auto to = std::find(names.begin(), names.end(), a.str(1));
    expect(from != names.end() && to != names.end(), "no such tabs");
    QTabBar* bar = side.tab_bar();
    const QRect target = bar->tabRect(static_cast<int>(to - names.begin()));
    drag_in_widget(d, bar, bar->tabRect(static_cast<int>(from - names.begin())).center(),
                   QPoint(target.left() + 3, target.center().y()));
});

const fileem::bdd::Step tabs_are("the tabs are {string} and {string} is still the shown tab", [](World& w,
                                                                                                 const StepArgs& a) {
    Driver& d = w.app();
    ExplorerSide& side = d.main_window().active_side();
    expect(d.wait_until([&] { return join(titles(side)) == a.str(0); }),
           "the tabs are \"" + join(titles(side)) + "\", not \"" + a.str(0) + "\"");
    FileTab* shown = side.active_tab();
    expect(fileem::ui::utf8(side.tab_title(side.tab_widget()->indexOf(shown))) == a.str(1),
           "the shown tab is another one");
});

// ---- the second side ----

const fileem::bdd::Step second_shown("the second side is shown", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.main_window().is_dual() && d.main_window().right().isVisible(); }),
           "the second side is hidden");
});

const fileem::bdd::Step left_active("the left side is active", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return &d.main_window().active_side() == &d.main_window().left(); }),
           "the right side is active");
});

const fileem::bdd::Step right_active("the right side is active", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return &d.main_window().active_side() == &d.main_window().right(); }),
           "the left side is active");
});

void shows_both(World& w, const StepArgs& a) {
    start_with(w, {make_folder(w, a.str(0))}, 0, make_folder(w, a.str(1)), true);
}

const fileem::bdd::Step shows_left_right("fileEm shows {string} on the left and {string} on the right", shows_both);
const fileem::bdd::Step is_showing_left_right("fileEm is showing {string} on the left and {string} on the right",
                                              shows_both);

const fileem::bdd::Step with_second("fileEm is showing <tmp> with the second side shown",
                                    [](World& w, const StepArgs&) { start_with(w, {w.tmp()}, 0, std::nullopt, true); });

const fileem::bdd::Step side_list("the {word} list shows {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    ExplorerSide& side = side_named(w, a.str(0));
    const std::vector<std::string> want = split_names(a.str(1));
    expect(
        d.wait_until([&] { return side.active_tab()->shown_names() == want; }),
        "the " + a.str(0) + " list shows \"" + join(side.active_tab()->shown_names()) + "\", not \"" + a.str(1) + "\"");
});

const fileem::bdd::Step full_path_answer("I answer the dialog with the full path of {string}",
                                         [](World& w, const StepArgs& a) {
                                             w.app().answer_dialog(u8(w.path(a.str(0))));
                                         });

const fileem::bdd::Step no_dialog("no dialog opens", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.wait_idle();
    d.wait_until([&] { return d.dialog() != nullptr; }, std::chrono::milliseconds(150));
    expect(d.dialog() == nullptr, "a dialog opened: " + d.dialog_text());
});

const fileem::bdd::Step window_width("the window is made {int} px wide", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    mw.resize(static_cast<int>(a.integer(0)), mw.height());
    d.wait_until([&] { return mw.width() == a.integer(0); }, std::chrono::milliseconds(500));
    d.wait_until([] { return false; }, std::chrono::milliseconds(80));
});

const fileem::bdd::Step lists_wide("each side's file list is at least {int} px wide", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    const auto narrowest = [&] { return std::min(mw.left().active_tab()->width(), mw.right().active_tab()->width()); };
    expect(d.wait_until([&] { return narrowest() >= a.integer(0); }),
           "a file list is only " + std::to_string(narrowest()) + " px wide");
});

const fileem::bdd::Step click_empty("I click empty space in the right list", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    QWidget* viewport = d.main_window().right().active_tab()->table()->viewport();
    QWindow* win = viewport->window()->windowHandle();
    const QPoint p(viewport->width() - 6, viewport->height() - 6);
    QTest::mouseClick(win, Qt::LeftButton, Qt::NoModifier, viewport->mapTo(viewport->window(), p));
    d.wait_idle();
});

const fileem::bdd::Step commands_act_on("commands act on {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.main_window().tab()->current_dir() == w.path(a.str(0)); }),
           "commands act on " + d.main_window().tab()->current_dir().string());
});

// ---- the F-key bar ----

bool fkeys_enabled(Driver& d, bool want) {
    MainWindow& mw = d.main_window();
    return mw.fkey_button(QStringLiteral("F5"))->isEnabled() == want &&
           mw.fkey_button(QStringLiteral("F6"))->isEnabled() == want;
}

const fileem::bdd::Step fkeys_disabled("the F-key bar's F5 and F6 are disabled", [](World& w, const StepArgs&) {
    expect(w.app().wait_until([&] { return fkeys_enabled(w.app(), false); }), "F5 or F6 is enabled");
});

const fileem::bdd::Step fkeys_enabled_step("the F-key bar's F5 and F6 are enabled", [](World& w, const StepArgs&) {
    expect(w.app().wait_until([&] { return fkeys_enabled(w.app(), true); }), "F5 or F6 is disabled");
});

const fileem::bdd::Step click_fkey("I click the F-key bar's {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    for (const char* key : {"F2", "F3", "F5", "F6", "F7", "F8", "F9", "Tab"}) {
        QPushButton* b = d.main_window().fkey_button(QString::fromLatin1(key));
        if (b != nullptr && b->text() == fileem::ui::qstr(a.str(0))) {
            QTest::mouseClick(b, Qt::LeftButton);
            d.wait_idle();
            return;
        }
    }
    throw std::runtime_error("the F-key bar has no \"" + a.str(0) + "\"");
});

// ---- scenarios that need a later milestone: skipped up to the gate, pending after it ----

const fileem::bdd::Step menu_disabled("{string} and {string} are disabled in the file menu",
                                      [](World& w, const StepArgs&) { needs_milestone(w, 9, "the file menu"); });
const fileem::bdd::Step menu_enabled("{string} and {string} are enabled in the file menu",
                                     [](World& w, const StepArgs&) { needs_milestone(w, 9, "the file menu"); });
const fileem::bdd::Step view_showing("fileEm is showing {string} in the {string} view",
                                     [](World& w, const StepArgs&) { needs_milestone(w, 11, "view modes"); });
const fileem::bdd::Step new_tab_view("the new tab shows {string} in the {string} view",
                                     [](World& w, const StepArgs&) { needs_milestone(w, 11, "view modes"); });

// ---- the session ----

void start_two_tabs(World& w, const std::string& a, const std::string& b, int selected) {
    start_with(w, {make_folder(w, a), make_folder(w, b)}, selected, std::nullopt, true);
}

const fileem::bdd::Step two_tabs(
    "fileEm shows {string} and {string} in two left tabs with {string} selected and the "
    "second side shown",
    [](World& w, const StepArgs& a) { start_two_tabs(w, a.str(0), a.str(1), a.str(2) == a.str(0) ? 0 : 1); });

const fileem::bdd::Step tabs_and_shows("the left side has {int} tabs and shows {string}", [](World& w,
                                                                                             const StepArgs& a) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    expect(d.wait_until([&] {
        return mw.left().tab_count() == a.integer(0) && mw.left().active_tab()->current_dir() == w.path(a.str(1)) &&
               !mw.left().active_tab()->navigating();
    }),
           "the left side has " + std::to_string(mw.left().tab_count()) + " tabs and shows " +
               mw.left().active_tab()->current_dir().string());
});

const fileem::bdd::Step two_tabs_theme(
    "fileEm shows {string} and {string} in two left tabs, the second side shown "
    "and the theme {string} dark",
    [](World& w, const StepArgs& a) {
        start_two_tabs(w, a.str(0), a.str(1), 1);
        // the theme comes with M15; its session keys are plain state the autosave keeps
        fileem::Session& s = w.app().session();
        std::string id = a.str(2);
        std::transform(id.begin(), id.end(), id.begin(), ::tolower);
        s.put("theme.name", id);
        s.put_bool("theme.dark", true);
    });

const fileem::bdd::Step autosave_and_kill("the autosave runs and fileEm is killed", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    auto write = d.main_window().autosave().save_in_background();
    expect(write.valid(), "the autosave had nothing to write");
    write.wait();
    const fs::path file = w.config_dir() / "session.properties";
    std::ifstream in(file, std::ios::binary);
    const std::string kept((std::istreambuf_iterator<char>(in)), {});
    in.close();
    d.stop();  // a normal close saves again ...
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << kept;  // ... but a kill leaves exactly what the autosave wrote
});

const fileem::bdd::Step file_has("the session file has {string} = {string} and {string} = {string}",
                                 [](World& w, const StepArgs& a) {
                                     const auto fresh = fileem::Session::load(w.config_dir() / "session.properties");
                                     for (std::size_t i = 0; i < 4; i += 2) {
                                         const auto value = fresh->get(a.str(i));
                                         expect(value == a.str(i + 1), "\"" + a.str(i) + "\" is " +
                                                                           (value ? "\"" + *value + "\"" : "missing"));
                                     }
                                 });

const fileem::bdd::Step starts_from_file("fileEm starts from that file", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.start_main_window();
    d.wait_idle();
});

const fileem::bdd::Step all_restored("the tabs, their folders and the second side are restored", [](World& w,
                                                                                                    const StepArgs&) {
    Driver& d = w.app();
    MainWindow& mw = d.main_window();
    expect(d.wait_until([&] {
        const auto tabs = mw.left().tabs();
        return mw.is_dual() && tabs.size() == 2 && tabs[0]->current_dir() == w.path("a") &&
               tabs[1]->current_dir() == w.path("b") && mw.left().active_tab() == tabs[1];
    }),
           "the session did not come back");
});

const fileem::bdd::Step missing_parent("a session whose tab shows {string} and {string} no longer exists",
                                       [](World& w, const StepArgs& a) {
                                           make_folder(w, "a");
                                           fs::remove_all(w.path(a.str(1)));
                                           Driver::edit_session(w.config_dir(), [&](fileem::Session& s) {
                                               s.put("left.tabs", "1");
                                               s.put("left.selected", "0");
                                               s.put("left.tab.0", u8(w.path(a.str(0))));
                                           });
                                       });

const fileem::bdd::Step geometry(
    "^fileEm at (\\d+)\xC3\x97(\\d+) px with hidden files shown, the tree (\\d+) px wide and the "
    "Extension column on$",
    [](World& w, const StepArgs& a) {
        Driver& d = w.app();
        auto& s = w.state<TabsState>();
        s.width = std::stoi(a.str(0));
        s.height = std::stoi(a.str(1));
        s.tree_width = std::stoi(a.str(2));
        MainWindow& mw = d.main_window();
        mw.resize(s.width, s.height);
        mw.set_show_hidden(true);
        mw.left().set_tree_width(s.tree_width);
        d.table().set_column_visible(fileem::columns::Column::Extension, true);
        d.wait_until([&] { return mw.width() == s.width && mw.left().tree_width() == s.tree_width; });
        d.wait_until([] { return false; }, std::chrono::milliseconds(50));
    });

const fileem::bdd::Step same_again("all of those are the same", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    auto& s = w.state<TabsState>();
    MainWindow& mw = d.main_window();
    const auto extension_shown = [&] {
        const auto cols = d.table().shown_columns();
        return std::find(cols.begin(), cols.end(), fileem::columns::Column::Extension) != cols.end();
    };
    expect(d.wait_until([&] { return mw.width() == s.width && mw.height() == s.height; }),
           "the window is " + std::to_string(mw.width()) + "\xC3\x97" + std::to_string(mw.height()));
    expect(mw.show_hidden(), "hidden files are not shown");
    expect(d.wait_until([&] { return mw.left().tree_width() == s.tree_width; }),
           "the tree is " + std::to_string(mw.left().tree_width()) + " px wide");
    expect(extension_shown(), "the Extension column is off");
});

// ---- the session file is shared with the Java app ----

const fileem::bdd::Step java_keys("a session written by the Java app with keys fileEm doesn't know",
                                  [](World& w, const StepArgs&) {
                                      make_folder(w, "a");
                                      Driver::edit_session(w.config_dir(), [&](fileem::Session& s) {
                                          s.put("left.tabs", "1");
                                          s.put("left.selected", "0");
                                          s.put("left.tab.0", u8(w.path("a")));
                                          s.put("left.tab.0.view", "tiles");
                                          s.put("left.tab.0.size", "tiles:-0.5");
                                          s.put("preview.enabled", "true");
                                          s.put("split.preview", "0.7");
                                          s.put("theme.name", "aurora");
                                          s.put("future.key", "kept");
                                      });
                                  });

const fileem::bdd::Step starts_and_saves("fileEm starts and saves", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.wait_idle();
    d.main_window().save_session();
});

const fileem::bdd::Step unknown_kept("the unknown keys are still in the file", [](World& w, const StepArgs&) {
    const auto fresh = fileem::Session::load(w.config_dir() / "session.properties");
    expect(fresh->get("preview.enabled") == "true" && fresh->get("split.preview") == "0.7" &&
               fresh->get("theme.name") == "aurora" && fresh->get("future.key") == "kept",
           "an unknown key was lost");
    expect(fresh->get("left.tab.0.view") == "tiles" && fresh->get("left.tab.0.size") == "tiles:-0.5",
           "a tab's view or size was lost");
});

const fileem::bdd::Step java_names("every key it writes uses the Java app's names and formats", [](World& w,
                                                                                                   const StepArgs&) {
    std::ifstream in(w.config_dir() / "session.properties", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    const auto parsed = fileem::properties::parse(text);
    const std::regex integer("-?[0-9]+");
    const std::regex real("-?[0-9]+\\.[0-9]+(E-?[0-9]+)?");
    const std::regex boolean("true|false");
    const std::regex side_key("(left|right)\\.(tabs|selected|treeWidth|tab\\.[0-9]+(\\.view|\\.size)?)");
    const std::set<std::string> known = {
        "window.x",    "window.y",        "window.w",      "window.h",   "window.maximized", "showHidden", "dual",
        "split.sides", "preview.enabled", "split.preview", "theme.name", "theme.dark",       "future.key"};
    for (const auto& [key, value] : parsed.entries) {
        const bool columns = key.rfind("columns.", 0) == 0 || key.rfind("sort.", 0) == 0;
        expect(known.count(key) > 0 || std::regex_match(key, side_key) || columns, "unexpected key \"" + key + "\"");
        if (key == "window.maximized" || key == "showHidden" || key == "dual" || key == "preview.enabled" ||
            key == "theme.dark") {
            expect(std::regex_match(value, boolean), key + " = \"" + value + "\" is not a boolean");
        } else if (key == "window.x" || key == "window.y" || key == "window.w" || key == "window.h" ||
                   key == "split.sides") {
            expect(std::regex_match(value, real), key + " = \"" + value + "\" is not a Java double");
        } else if (std::regex_match(key, side_key) && key.find(".view") == std::string::npos &&
                   key.find(".size") == std::string::npos && key.find(".tab.") == std::string::npos) {
            expect(std::regex_match(value, integer), key + " = \"" + value + "\" is not an integer");
        }
    }
});

}  // namespace
