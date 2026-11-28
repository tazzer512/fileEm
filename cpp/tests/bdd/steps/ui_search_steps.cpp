// Steps of spec/features/ui/search_window.feature (M13): the search window.
#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QtTest/QTest>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <thread>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "core/fs_util.h"
#include "core/natural_order.h"
#include "ops_state.h"
#include "search_dispatch.h"
#include "ui/context_menu.h"
#include "ui/file_tab.h"
#include "ui/main_window.h"
#include "ui/menu_model.h"
#include "ui/qt_text.h"
#include "ui/search_window.h"
#include "ui_common.h"

namespace fileem::bdd::ui_steps {

fileem::ui::SearchWindow* current_search(World& w) {
    if (!w.app_running()) {
        return nullptr;
    }
    const std::vector<fileem::ui::SearchWindow*> open = w.app().main_window().searches();
    return open.empty() ? nullptr : open.back();
}

}  // namespace fileem::bdd::ui_steps

namespace {

namespace fs = std::filesystem;
namespace sr = fileem::search_results;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::SearchWindow;
using namespace fileem::bdd::ui_steps;

/// Clears the pace hook when the scenario ends (a held search is released by its window's cancel).
struct PaceGuard {
    ~PaceGuard() { SearchWindow::set_pace_for_tests(nullptr); }
};

SearchWindow& search_window(World& w) {
    SearchWindow* sw = current_search(w);
    expect(sw != nullptr, "no search window is open");
    return *sw;
}

SearchWindow& open_search(World& w, const fs::path& dir) {
    Driver& d = w.app();
    d.wait_idle();
    SearchWindow* sw = d.main_window().search(dir);
    expect(sw != nullptr, "no search window opened for " + dir.string());
    expect(d.wait_until([&] { return sw->isVisible(); }), "the search window is not shown");
    return *sw;
}

/// Types the pattern and presses Enter in the field; waits for the search to end.
void run_search(World& w, SearchWindow& sw, const std::string& pattern,
                std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
    QLineEdit* field = sw.pattern_box()->lineEdit();
    field->setText(fileem::ui::qstr(pattern));
    QTest::keyClick(field, Qt::Key_Return);
    expect(w.app().wait_until([&] { return !sw.running(); }, timeout), "the search didn't finish");
}

/// The results relative to `<tmp>` with '/', sorted.
std::vector<std::string> results(World& w, const SearchWindow& sw) {
    std::vector<std::string> out;
    for (const fs::path& p : sw.shown_paths()) {
        std::string rel = fileem::fs_util::to_utf8(p.lexically_relative(w.tmp()));
        std::replace(rel.begin(), rel.end(), '\\', '/');
        out.push_back(rel);
    }
    std::sort(out.begin(), out.end(), fileem::natural_order::less);  // case-insensitive, like the feature lists them
    return out;
}

int row_of(const SearchWindow& sw, const std::string& name) {
    const int row = sw.row_of(name);
    expect(row >= 0, "no result \"" + name + "\"");
    return row;
}

/// Selects the named results and gives the results the focus.
void select_results(SearchWindow& sw, const std::vector<std::string>& names) {
    std::vector<int> rows;
    for (const std::string& n : names) {
        rows.push_back(row_of(sw, n));
    }
    sw.select_rows(rows);
    sw.activateWindow();
    sw.table()->setFocus();
}

std::vector<std::string> selected_names(const SearchWindow& sw) {
    std::vector<std::string> out;
    for (const fileem::FileEntry& e : sw.selected_entries()) {
        out.push_back(e.name());
    }
    return out;
}

std::vector<std::string> combo_items(const QComboBox& box) {
    std::vector<std::string> out;
    for (int i = 0; i < box.count(); ++i) {
        out.push_back(fileem::ui::utf8(box.itemText(i)));
    }
    return out;
}

bool menu_offers(QMenu* menu, const std::string& label) {
    return fileem::ui::find_action(menu, label) != nullptr;
}

/// "a, b and c" -> {"a", "b", "c"}.
std::vector<std::string> split_and(const std::string& text) {
    std::vector<std::string> out;
    for (std::string part : split_names(text)) {
        const auto and_at = part.find(" and ");
        if (and_at != std::string::npos) {
            out.push_back(part.substr(0, and_at));
            part = part.substr(and_at + 5);
        }
        out.push_back(part);
    }
    for (std::string& s : out) {
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
            s = s.substr(1, s.size() - 2);
        }
    }
    return out;
}

// ---- opening ----

const fileem::bdd::Step menus_offer_search(
    "the tree folder menu, a selected folder's menu and the empty-space menu offer {string}",
    [](World& w, const StepArgs& a) {
        Driver& d = w.app();
        d.wait_idle();
        auto& main = d.main_window();
        const auto offers = [&](const fileem::ui::menu::Items& items) {
            const auto* item = fileem::ui::menu::find(items, a.str(0));
            return item != nullptr && item->enabled;
        };
        fileem::ui::TreeNode* node = d.tree_node(w.tmp());
        expect(node != nullptr, "the tree has no item for <tmp>");
        expect(offers(main.tree_menu_items(node)), "the tree folder menu doesn't offer it");
        std::string folder;
        for (const fs::directory_entry& e : fs::directory_iterator(w.tmp())) {
            if (e.is_directory()) {
                folder = fileem::fs_util::to_utf8(e.path().filename());
                break;
            }
        }
        expect(!folder.empty(), "<tmp> has no folder");
        d.select_names({folder});
        expect(offers(main.file_menu_items(main.tab())), "a selected folder's menu doesn't offer it");
        d.select_names({});
        expect(offers(main.file_menu_items(main.tab())), "the empty-space menu doesn't offer it");
    });

const fileem::bdd::Step file_menu_doesnt("a selected file's menu doesn't", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    std::string file;
    for (const fs::directory_entry& e : fs::directory_iterator(w.tmp())) {
        if (e.is_regular_file()) {
            file = fileem::fs_util::to_utf8(e.path().filename());
            break;
        }
    }
    d.select_names({file});
    auto& main = d.main_window();
    expect(fileem::ui::menu::find(main.file_menu_items(main.tab()), "Search in folder") == nullptr,
           "a file's menu offers Search in folder");
    d.select_names({});
});

const fileem::bdd::Step window_shown("a search window for <tmp> is shown", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return current_search(w) != nullptr && current_search(w)->isVisible(); }),
           "no search window is shown");
    SearchWindow& sw = search_window(w);
    expect(sw.root() == w.tmp(), "the search window searches " + sw.root().string());
    expect(sw.windowTitle().startsWith(QStringLiteral("Search in ")), "its title is " + sw.windowTitle().toStdString());
});

const fileem::bdd::Step open_another("I open another search window", [](World& w, const StepArgs&) {
    open_search(w, w.tmp());
});

const fileem::bdd::Step window_for_all("a search window for <tmp> showing all of them for {string}",
                                       [](World& w, const StepArgs& a) {
                                           show_folder(w, w.tmp());
                                           run_search(w, open_search(w, w.tmp()), a.str(0));
                                       });



// ---- searching ----

const fileem::bdd::Step search_for("I search for {string}", [](World& w, const StepArgs& a) {
    run_search(w, search_window(w), a.str(0));
});

const fileem::bdd::Step search_two("I search for {string} and then {string} in one search window",
                                   [](World& w, const StepArgs& a) {
                                       SearchWindow& sw = open_search(w, w.tmp());
                                       run_search(w, sw, a.str(0));
                                       run_search(w, sw, a.str(1));
                                   });

const fileem::bdd::Step results_are("the results are {string}", [](World& w, const StepArgs& a) {
    const std::vector<std::string> want = split_names(a.str(0));
    SearchWindow& sw = search_window(w);
    expect(results(w, sw) == want, "the results are \"" + join(results(w, sw)) + "\"");
});

const fileem::bdd::Step no_results("there are no results", [](World& w, const StepArgs&) {
    SearchWindow& sw = search_window(w);
    expect(sw.shown_paths().empty(), "the results are \"" + join(results(w, sw)) + "\"");
});

const fileem::bdd::Step status_starts("the status starts with {string}", [](World& w, const StepArgs& a) {
    const std::string status = fileem::ui::utf8(search_window(w).status_text());
    expect(status.rfind(a.str(0), 0) == 0, "the status is \"" + status + "\"");
});

const fileem::bdd::Step status_mentions("the status mentions {string}", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    expect(w.app().wait_until([&] { return sw.status_text().contains(fileem::ui::qstr(a.str(0))); }),
           "the status is \"" + fileem::ui::utf8(sw.status_text()) + "\"");
});

const fileem::bdd::Step folder_column(
    "the Folder column of {string} says {string} and of {string} says {string}", [](World& w, const StepArgs& a) {
        SearchWindow& sw = search_window(w);
        for (std::size_t i = 0; i < 4; i += 2) {
            const QString text = sw.cell_text(row_of(sw, a.str(i)), sr::Column::Folder);
            expect(text == fileem::ui::qstr(a.str(i + 1)),
                   "the Folder column of " + a.str(i) + " says \"" + fileem::ui::utf8(text) + "\"");
        }
    });

const fileem::bdd::Step hidden_off("its {string} box is off", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    expect(sw.hidden_box()->text() == fileem::ui::qstr(a.str(0)), "no box \"" + a.str(0) + "\"");
    expect(!sw.hidden_box()->isChecked(), "it is on");
});

const fileem::bdd::Step tick_and_search("I tick {string} and search again", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    expect(sw.hidden_box()->text() == fileem::ui::qstr(a.str(0)), "no box \"" + a.str(0) + "\"");
    QTest::mouseClick(sw.hidden_box(), Qt::LeftButton, {}, QPoint(6, sw.hidden_box()->height() / 2));
    expect(sw.hidden_box()->isChecked(), "the box didn't tick");
    run_search(w, sw, fileem::ui::utf8(sw.pattern_box()->lineEdit()->text()));
});

const fileem::bdd::Step main_focus_not_text("the main window's focus is not in a text field", [](World& w,
                                                                                                  const StepArgs&) {
    QWidget* focus = w.app().main_window().focusWidget();
    expect(qobject_cast<QLineEdit*>(focus) == nullptr && qobject_cast<QComboBox*>(focus) == nullptr,
           "the main window's focus is in a text field");
});

// ---- history ----

const fileem::bdd::Step list_and_field("its pattern list is {string} and its field is empty",
                                       [](World& w, const StepArgs& a) {
                                           SearchWindow& sw = search_window(w);
                                           const auto items = combo_items(*sw.pattern_box());
                                           expect(items == split_names(a.str(0)),
                                                  "its pattern list is \"" + join(items) + "\"");
                                           expect(sw.pattern_box()->lineEdit()->text().isEmpty(),
                                                  "its field says " + sw.pattern_box()->lineEdit()->text().toStdString());
                                       });

const fileem::bdd::Step pick_from_list("I pick {string} from the list", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    QComboBox* box = sw.pattern_box();
    box->showPopup();
    QAbstractItemView* view = box->view();
    expect(w.app().wait_until([&] { return view->isVisible(); }), "the list didn't open");
    const int index = box->findText(fileem::ui::qstr(a.str(0)));
    expect(index >= 0, "the list has no \"" + a.str(0) + "\"");
    const QRect rect = view->visualRect(view->model()->index(index, box->modelColumn()));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, rect.center());
});

const fileem::bdd::Step searched_at_once("it searches {string} at once and the list closes",
                                         [](World& w, const StepArgs& a) {
                                             SearchWindow& sw = search_window(w);
                                             Driver& d = w.app();
                                             expect(d.wait_until([&] {
                                                 return !sw.running() &&
                                                        sw.status_text().contains(QStringLiteral("found"));
                                             }),
                                                    "no search ran: " + fileem::ui::utf8(sw.status_text()));
                                             expect(sw.pattern_box()->lineEdit()->text() == fileem::ui::qstr(a.str(0)),
                                                    "the field says " +
                                                        fileem::ui::utf8(sw.pattern_box()->lineEdit()->text()));
                                             expect(!sw.pattern_box()->view()->isVisible(), "the list is still open");
                                         });

const fileem::bdd::Step new_window_offers("a new search window offers {string}", [](World& w, const StepArgs& a) {
    SearchWindow& sw = open_search(w, w.tmp());
    const auto items = combo_items(*sw.pattern_box());
    expect(items == split_names(a.str(0)), "it offers \"" + join(items) + "\"");
});

const fileem::bdd::Step window_with_history("a search window with history {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.main_window().search_history().add(a.str(0));
    open_search(w, w.tmp());
});

const fileem::bdd::Step press_in_field("I press {string} in the pattern field", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    sw.activateWindow();
    sw.pattern_box()->lineEdit()->setFocus();
    w.app().press_in(sw, a.str(0));
});

const fileem::bdd::Step list_open("the pattern list is open", [](World& w, const StepArgs&) {
    SearchWindow& sw = search_window(w);
    expect(w.app().wait_until([&] { return sw.pattern_box()->view()->isVisible(); }), "the list is closed");
    sw.pattern_box()->hidePopup();
});

// ---- results: open, show, commands ----

const fileem::bdd::Step choose_for("I choose {string} for {string}", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    select_results(sw, {a.str(1)});
    QMenu* menu = sw.build_menu();
    expect(menu != nullptr, "no menu");
    QAction* action = fileem::ui::find_action(menu, a.str(0));
    expect(action != nullptr && action->isEnabled(), "the menu has no \"" + a.str(0) + "\"");
    action->trigger();
    delete menu;
});

const fileem::bdd::Step tab_shows_selected("the active tab shows {string} with {string} selected",
                                           [](World& w, const StepArgs& a) {
                                               Driver& d = w.app();
                                               const fs::path dir = w.path(a.str(0));
                                               expect(d.wait_until([&] {
                                                   return d.tab().current_dir() == dir && !d.tab().navigating() &&
                                                          d.selected_names() == std::vector<std::string>{a.str(1)};
                                               }),
                                                      "the tab shows " + d.tab().current_dir().string() +
                                                          " with \"" + join(d.selected_names()) + "\" selected");
                                           });

const fileem::bdd::Step double_click_result("I double-click the result {string}", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    QTableView* table = sw.table();
    const QRect rect = table->visualRect(table->model()->index(row_of(sw, a.str(0)), 0));
    QTest::mouseClick(table->viewport(), Qt::LeftButton, {}, rect.center());
    QTest::mouseDClick(table->viewport(), Qt::LeftButton, {}, rect.center());
});

const fileem::bdd::Step results_menu_offers("the results' menu offers {string}", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    select_results(sw, {fileem::ui::utf8(sw.cell_text(0, sr::Column::Name))});
    QMenu* menu = sw.build_menu();
    expect(menu != nullptr, "no menu");
    for (const std::string& label : split_names(a.str(0))) {
        expect(menu_offers(menu, label), "the menu has no \"" + label + "\"");
    }
    delete menu;
});

const fileem::bdd::Step trash_only_where("it offers {string} only where a Trash is supported",
                                         [](World& w, const StepArgs& a) {
                                             Driver& d = w.app();
                                             SearchWindow& sw = search_window(w);
                                             auto& services = d.main_window().services();
                                             const auto saved = services.trash;
                                             const auto offered = [&] {
                                                 QMenu* menu = sw.build_menu();
                                                 const bool yes = menu != nullptr && menu_offers(menu, a.str(0));
                                                 delete menu;
                                                 return yes;
                                             };
                                             d.set_trash(nullptr);
                                             const bool without = offered();
                                             d.set_trash(std::make_shared<fileem::bdd::TestTrash>(w.config_dir() /
                                                                                                  "searchtrash"));
                                             const bool with = offered();
                                             services.trash = saved;
                                             expect(!without, "offered without a Trash");
                                             expect(with, "not offered with a Trash");
                                         });

const fileem::bdd::Step select_press_answer("I select the result {string} and press {string} and answer {string}",
                                            [](World& w, const StepArgs& a) {
                                                SearchWindow& sw = search_window(w);
                                                select_results(sw, {a.str(0)});
                                                w.app().press_in(sw, a.str(1));
                                                w.app().answer_dialog(a.str(2));
                                            });

const fileem::bdd::Step result_renamed("the result is {string} and it is still selected", [](World& w,
                                                                                           const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    expect(w.app().wait_until([&] { return selected_names(sw) == std::vector<std::string>{a.str(0)}; }),
           "selected: \"" + join(selected_names(sw)) + "\", results \"" + join(results(w, sw)) + "\"");
});

const fileem::bdd::Step rename_result("I rename the result {string} to {string}", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    select_results(sw, {a.str(0)});
    w.app().press_in(sw, "F2");
    w.app().answer_dialog(a.str(1));
    expect(w.app().wait_until([&] { return selected_names(sw) == std::vector<std::string>{a.str(1)}; }),
           "the result wasn't renamed");
});

const fileem::bdd::Step all_exist("every result exists on disk, {string} listed under {string}",
                                  [](World& w, const StepArgs& a) {
                                      SearchWindow& sw = search_window(w);
                                      const fs::path inner = w.path(a.str(1)) / a.str(0);
                                      expect(w.app().wait_until([&] {
                                          const auto shown = sw.shown_paths();
                                          return std::find(shown.begin(), shown.end(), inner) != shown.end();
                                      }),
                                             "results: \"" + join(results(w, sw)) + "\"");
                                      for (const fs::path& p : sw.shown_paths()) {
                                          expect(fs::exists(fs::symlink_status(p)), p.string() + " doesn't exist");
                                      }
                                  });

const fileem::bdd::Step select_two_press_click("I select {string} and {string} and press {string} and click {string}",
                                               [](World& w, const StepArgs& a) {
                                                   SearchWindow& sw = search_window(w);
                                                   select_results(sw, {a.str(0), a.str(1)});
                                                   w.app().press_in(sw, a.str(2));
                                                   w.app().click_dialog_button(a.str(3));
                                               });

const fileem::bdd::Step press_click("I press {string} and click {string}", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    sw.activateWindow();
    sw.table()->setFocus();
    w.app().press_in(sw, a.str(0));
    w.app().click_dialog_button(a.str(1));
});

const fileem::bdd::Step still_result("{string} still exists and is still a result", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.wait_idle();
    d.wait_operations();
    SearchWindow& sw = search_window(w);
    expect(fs::exists(w.path(a.str(0))), a.str(0) + " is gone");
    expect(sw.row_of(a.str(0)) >= 0, a.str(0) + " left the results");
});

const fileem::bdd::Step leave_results("^(.*) leave the results$", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    std::vector<fs::path> gone;
    for (const std::string& rel : split_and(a.str(0))) {
        gone.push_back(w.path(rel));
    }
    expect(w.app().wait_until([&] {
        const auto shown = sw.shown_paths();
        return std::none_of(gone.begin(), gone.end(),
                            [&](const fs::path& p) { return std::find(shown.begin(), shown.end(), p) != shown.end(); });
    }),
           "the results are \"" + join(results(w, sw)) + "\"");
});

const fileem::bdd::Step clipboard_holds("the file clipboard holds {string}", [](World& w, const StepArgs& a) {
    auto& clipboard = w.app().main_window().services().clipboard;
    std::vector<fs::path> want;
    for (const std::string& n : split_names(a.str(0))) {
        want.push_back(w.path(n));
    }
    expect(w.app().wait_until([&] { return clipboard.files() == want; }), "the clipboard holds something else");
    expect(!clipboard.is_cut(), "the clipboard holds a cut");
});

// ---- stopping, the cap ----

const fileem::bdd::Step tree_of_files("a folder tree with {int} files", [](World& w, const StepArgs& a) {
    const int n = static_cast<int>(a.integer(0));
    const int per = 1000;
    for (int i = 0; i < n; ++i) {
        const fs::path dir = w.tmp() / ("d" + std::to_string(i / per));
        if (i % per == 0) {
            fs::create_directories(dir);
        }
        std::ofstream(dir / ("f" + std::to_string(i) + ".txt"), std::ios::binary);
    }
});

const fileem::bdd::Step window_for_it("a search window for it", [](World& w, const StepArgs&) {
    open_search(w, w.tmp());
});

const fileem::bdd::Step escape_after_first("I search for {string} and press {string} after the first results",
                                           [](World& w, const StepArgs& a) {
                                               w.state<PaceGuard>();
                                               // the walk waits after 100 results until it is stopped: the key
                                               // surely meets a running search
                                               SearchWindow::set_pace_for_tests(
                                                   [](std::size_t found, const std::stop_token& stop) {
                                                       while (found >= 100 && !stop.stop_requested()) {
                                                           std::this_thread::sleep_for(std::chrono::milliseconds(1));
                                                       }
                                                   });
                                               SearchWindow& sw = search_window(w);
                                               Driver& d = w.app();
                                               QLineEdit* field = sw.pattern_box()->lineEdit();
                                               field->setText(fileem::ui::qstr(a.str(0)));
                                               QTest::keyClick(field, Qt::Key_Return);
                                               SearchWindow::set_pace_for_tests(nullptr);  // taken by the search
                                               expect(d.wait_until([&] {
                                                   return sw.running() && !sw.shown_paths().empty();
                                               }),
                                                      "no results arrived while searching");
                                               d.press_in(sw, a.str(1));
                                           });

const fileem::bdd::Step stops_results_stay("the search stops and the found results stay listed",
                                           [](World& w, const StepArgs&) {
                                               SearchWindow& sw = search_window(w);
                                               expect(w.app().wait_until([&] { return !sw.running(); }),
                                                      "it still runs");
                                               expect(sw.isVisible(), "Escape closed the window while searching");
                                               expect(!sw.shown_paths().empty(), "the results are gone");
                                               expect(sw.status_text().startsWith(QStringLiteral("Stopped.")),
                                                      "the status is " + fileem::ui::utf8(sw.status_text()));
                                           });

const fileem::bdd::Step let_it_run("I search for {string} and let it run", [](World& w, const StepArgs& a) {
    run_search(w, search_window(w), a.str(0), std::chrono::seconds(120));
});

const fileem::bdd::Step capped("at most {int} results are listed and the status says the search stopped there",
                               [](World& w, const StepArgs& a) {
                                   SearchWindow& sw = search_window(w);
                                   const auto n = sw.shown_paths().size();
                                   expect(n > 0 && n <= static_cast<std::size_t>(a.integer(0)),
                                          std::to_string(n) + " results are listed");
                                   expect(sw.status_text().startsWith(QStringLiteral("Stopped at 50,000 items")),
                                          "the status is " + fileem::ui::utf8(sw.status_text()));
                               });

// ---- sorting ----

const fileem::bdd::Step window_with_results("a search window with results", [](World& w, const StepArgs&) {
    write_file(w.path("b.txt"), "x");
    write_file(w.path("a.dat"), "xxxx");
    write_file(w.path("sub/c.png"), "xx");
    write_file(w.path("sub/d.txt"), "xxx");
    run_search(w, open_search(w, w.tmp()), "*");
});

const fileem::bdd::Step click_header("I click the {string} header", [](World& w, const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    QHeaderView* header = sw.table()->horizontalHeader();
    int section = -1;
    for (int c = 0; c < sr::kColumnCount; ++c) {
        if (header->model()->headerData(c, Qt::Horizontal).toString() == fileem::ui::qstr(a.str(0))) {
            section = c;
        }
    }
    expect(section >= 0, "no header \"" + a.str(0) + "\"");
    const int x = header->sectionViewportPosition(section) + header->sectionSize(section) / 2;
    QTest::mouseClick(header->viewport(), Qt::LeftButton, {}, QPoint(x, header->height() / 2));
});

const fileem::bdd::Step click_it_again("I click it again", [](World& w, const StepArgs&) {
    SearchWindow& sw = search_window(w);
    QHeaderView* header = sw.table()->horizontalHeader();
    const int section = header->sortIndicatorSection();
    expect(section >= 0, "no column is sorted");
    const int x = header->sectionViewportPosition(section) + header->sectionSize(section) / 2;
    QTest::mouseClick(header->viewport(), Qt::LeftButton, {}, QPoint(x, header->height() / 2));
});

std::vector<std::int64_t> shown_sizes(const SearchWindow& sw) {
    std::vector<std::int64_t> out;
    for (const fs::path& p : sw.shown_paths()) {
        out.push_back(fileem::FileEntry::read(p).size());
    }
    return out;
}

struct SortState {
    std::vector<fs::path> ascending;
};

const fileem::bdd::Step sorted_by_size("the results are sorted by size", [](World& w, const StepArgs&) {
    SearchWindow& sw = search_window(w);
    const auto sizes = shown_sizes(sw);
    expect(std::is_sorted(sizes.begin(), sizes.end()), "not sorted by size");
    expect(sizes.front() < sizes.back(), "the sizes don't differ");
    w.state<SortState>().ascending = sw.shown_paths();
});

const fileem::bdd::Step order_reversed("the order is reversed", [](World& w, const StepArgs&) {
    SearchWindow& sw = search_window(w);
    std::vector<fs::path> want = w.state<SortState>().ascending;
    std::reverse(want.begin(), want.end());
    const auto sizes = shown_sizes(sw);
    expect(std::is_sorted(sizes.rbegin(), sizes.rend()), "not sorted by size, largest first");
    // sizes that tie may keep their order; with these files every size differs
    expect(sw.shown_paths() == want, "the order is not the reverse");
});

// ---- unreadable folders ----

const fileem::bdd::Step locked_folder("a folder {string} that can't be read", [](World& w, const StepArgs& a) {
#ifdef _WIN32
    static_cast<void>(w);
    static_cast<void>(a);
    throw fileem::bdd::SkipScenario{"folder permissions are POSIX here"};
#else
    if (::geteuid() == 0) {
        throw fileem::bdd::SkipScenario{"root reads every folder"};
    }
    const fs::path p = w.path(a.str(0));
    fs::create_directories(p);
    fs::permissions(p, fs::perms::none);
    struct Restore {
        fs::path p;
        ~Restore() {
            std::error_code ec;
            fs::permissions(p, fs::perms::owner_all, ec);
        }
    };
    w.state<Restore>().p = p;
    w.state<fileem::bdd::SearchDispatch>().run = [](World& world, const std::string& pattern) {
        run_search(world, open_search(world, world.tmp()), pattern);
    };
#endif
});

const fileem::bdd::Step one_unreadable("the status mentions {int} folder that couldn't be read", [](World& w,
                                                                                                     const StepArgs& a) {
    SearchWindow& sw = search_window(w);
    const QString want = QStringLiteral("%1 could not be read").arg(a.integer(0));
    expect(sw.status_text().contains(want), "the status is " + fileem::ui::utf8(sw.status_text()));
});

}  // namespace
