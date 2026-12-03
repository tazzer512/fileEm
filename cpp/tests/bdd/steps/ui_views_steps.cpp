// Steps of spec/features/ui/view_modes_and_thumbnails.feature (M11), the Space-marking scenario of
// ui/columns_and_keyboard.feature and the view steps of the tabs scenario: Explorer's eight views, the view
// and sort buttons, item sizes, clicks, keys, the box, drops and menus in the grid, and thumbnails.
#include <QApplication>
#include <QLineEdit>
#include <QMenu>
#include <QSlider>
#include <QToolButton>
#include <QWheelEvent>
#include <QtTest/QTest>
#include <algorithm>
#include <cmath>
#include <fstream>

#include "../../fixtures/fixtures_qt.h"
#include "core/view_mode.h"
#include "img/thumbs.h"
#include "platform/shell.h"
#include "ui/context_menu.h"
#include "ui/explorer_side.h"
#include "ui/file_grid.h"
#include "ui/file_table.h"
#include "ui/main_window.h"
#include "ui/qt_text.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
namespace fixtures = fileem::fixtures;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::FileGrid;
using fileem::ui::FileTab;
using fileem::view::Mode;
using namespace fileem::bdd::ui_steps;

struct ViewsState {
    int clicked = -1;       // the row a step clicked
    int below = -1;         // the row one grid row below it
    int lanes = 0;          // lanes when that was worked out
    int icons_before = 0;   // the icons' size to compare with later
    int slider_before = 0;  // the slider's value before a click
    QPoint release_at;      // where the box drag ends
};

ViewsState& state(World& w) {
    return w.state<ViewsState>();
}

Mode mode_labelled(const std::string& label) {
    for (Mode m : fileem::view::kAll) {
        if (label == fileem::view::info(m).label) {
            return m;
        }
    }
    throw std::runtime_error("no view called \"" + label + "\"");
}

std::string label_of(Mode m) {
    return fileem::view::info(m).label;
}

/// Picks a view from the active tab's view button, like a user.
void choose_view(World& w, Mode m) {
    Driver& d = w.app();
    QAction* a = fileem::ui::find_action(d.tab().view_menu(), label_of(m));
    expect(a != nullptr, "the view button has no \"" + label_of(m) + "\"");
    a->trigger();
    d.wait_idle();
    expect(d.tab().view_mode() == m, "the view is not " + label_of(m));
}

FileGrid& grid_of(World& w) {
    FileGrid* g = w.app().grid();
    expect(g != nullptr, "the tab shows no grid view");
    return *g;
}

void show_in_view(World& w, const fs::path& dir, const std::string& view_label) {
    fs::create_directories(dir);
    show_folder(w, dir);
    Driver& d = w.app();
    const Mode m = mode_labelled(view_label);
    if (d.tab().view_mode() != m) {
        d.tab().set_view_mode(m);
    }
    d.tab().focus_table();
    d.wait_idle();
}

fileem::ui::FileTab& tab_of(World& w) {
    return w.app().tab();
}

QToolButton* size_button(World& w, const std::string& text) {
    if (text == "+") {
        return tab_of(w).bigger_button();
    }
    if (text == "\xE2\x88\x92" || text == "-") {
        return tab_of(w).smaller_button();
    }
    throw std::runtime_error("no size button \"" + text + "\"");
}

void click_size_button(World& w, const std::string& text) {
    QToolButton* b = size_button(w, text);
    expect(b->isVisible() && b->isEnabled(), "the \"" + text + "\" button can't be clicked");
    state(w).slider_before = tab_of(w).size_slider()->value();
    b->click();
    w.app().wait_idle();
}

int icons(World& w) {
    return grid_of(w).icon_px();
}

std::vector<std::string> grid_names(World& w) {
    Driver& d = w.app();
    std::vector<std::string> out;
    if (d.tab().view_mode() == Mode::Details) {
        return d.tab().shown_names();
    }
    for (const int r : grid_of(w).visible_indices()) {
        out.push_back(d.tab().list_model().entry(r).name());
    }
    return out;
}

void write_bytes(const fs::path& p, const fixtures::Bytes& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

}  // namespace

namespace fileem::bdd::ui_steps {

/// "I click ...": the + and - buttons, or an item of the shown view (the progress window's buttons are the caller's).
bool click_in_view(World& w, const std::string& text) {
    if (!w.app_running()) {
        return false;
    }
    if (text == "+" || text == "\xE2\x88\x92") {
        click_size_button(w, text);
        return true;
    }
    if (click_preview_button(w, text)) {
        return true;
    }
    Driver& d = w.app();
    const auto names = d.list_names();
    if (std::find(names.begin(), names.end(), text) == names.end()) {
        return false;
    }
    d.click_item(text);
    return true;
}

}  // namespace fileem::bdd::ui_steps

namespace {

// ---- starting in a view ----

const fileem::bdd::Step in_view_tmp("fileEm is showing <tmp> in the {string} view",
                                    [](World& w, const StepArgs& a) { show_in_view(w, w.tmp(), a.str(0)); });
const fileem::bdd::Step in_view("fileEm is showing {string} in the {string} view",
                                [](World& w, const StepArgs& a) { show_in_view(w, w.path(a.str(0)), a.str(1)); });
const fileem::bdd::Step in_view_sized("fileEm is showing <tmp> in the {string} view with the icons at {int} px",
                                      [](World& w, const StepArgs& a) {
                                          show_in_view(w, w.tmp(), a.str(0));
                                          const Mode m = mode_labelled(a.str(0));
                                          const double steps =
                                              std::log(static_cast<double>(a.integer(1)) / fileem::view::info(m).icon_size) /
                                              std::log(fileem::view::kSizeStep);
                                          w.app().tab().set_item_size(steps);
                                          expect(icons(w) == a.integer(1), "the icons are " + std::to_string(icons(w)));
                                      });
const fileem::bdd::Step new_tab_shows("the new tab shows {string} in the {string} view", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path want = w.path(a.str(0));
    expect(d.wait_until([&] { return d.tab().current_dir() == want && !d.tab().navigating(); }),
           "the new tab shows " + d.tab().current_dir().string());
    expect(label_of(d.tab().view_mode()) == a.str(1), "the new tab is in the " + label_of(d.tab().view_mode()) + " view");
});

// ---- the View menu, the keys and the wheel ----

const fileem::bdd::Step menu_lists("the View menu offers {string} in that order", [](World& w, const StepArgs& a) {
    QMenu* m = w.app().main_window().view_menu();
    std::vector<std::string> got;
    for (const QAction* act : m->actions()) {
        if (!act->isSeparator()) {
            got.push_back(fileem::ui::action_label(act));
        }
    }
    expect(got == split_names(a.str(0)), "the View menu offers \"" + join(got) + "\"");
});

const fileem::bdd::Step every_view("for every view, choosing it shows {string} in that view and keeps {string} selected",
                                   [](World& w, const StepArgs& a) {
                                       Driver& d = w.app();
                                       for (Mode m : fileem::view::kAll) {
                                           QAction* act = fileem::ui::find_action(d.main_window().view_menu(), label_of(m));
                                           expect(act != nullptr, "the View menu has no \"" + label_of(m) + "\"");
                                           act->trigger();
                                           d.wait_idle();
                                           expect(d.tab().view_mode() == m, "the view is not " + label_of(m));
                                           if (m == Mode::Details) {
                                               expect(d.table().isVisible(), "Details does not show the table");
                                           } else {
                                               expect(d.grid() != nullptr && d.grid()->isVisible() && !d.table().isVisible(),
                                                      label_of(m) + " does not show the grid");
                                           }
                                           expect(grid_names(w) == split_names(a.str(0)),
                                                  label_of(m) + " shows \"" + join(grid_names(w)) + "\"");
                                           expect(d.selected_names() == split_names(a.str(1)),
                                                  "in " + label_of(m) + " \"" + join(d.selected_names()) + "\" is selected");
                                       }
                                   });

const fileem::bdd::Step wheel_up("I turn the wheel up with Ctrl held", [](World& w, const StepArgs&) {
    w.app().wheel(120, Qt::ControlModifier);
    w.app().wait_idle();
});
const fileem::bdd::Step wheel_down("I turn the wheel down with Ctrl held", [](World& w, const StepArgs&) {
    w.app().wheel(-120, Qt::ControlModifier);
    w.app().wait_idle();
});

const fileem::bdd::Step view_is("the view is {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return label_of(d.tab().view_mode()) == a.str(0); }),
           "the view is " + label_of(d.tab().view_mode()));
});

const fileem::bdd::Step press_twice("I press {string} twice", [](World& w, const StepArgs& a) {
    w.app().press(a.str(0));
    w.app().press(a.str(0));
    w.app().wait_idle();
});

// ---- the bar: view and sort buttons, the filter ----

const fileem::bdd::Step bar_order("the tab's bar holds {string} from left to right", [](World& w, const StepArgs& a) {
    FileTab& t = w.app().tab();
    std::vector<std::pair<int, std::string>> parts = {{t.address()->x(), "address"},
                                                      {t.view_button()->x(), "view"},
                                                      {t.sort_button()->x(), "sort"},
                                                      {t.filter()->x(), "filter"}};
    std::sort(parts.begin(), parts.end());
    std::vector<std::string> got;
    for (const auto& p : parts) {
        got.push_back(p.second);
    }
    // C++ only: the filter box sits right after the address bar, left of the view and sort buttons (CPP.md, M11)
    std::vector<std::string> want = split_names(a.str(0));
    if (const auto f = std::find(want.begin(), want.end(), "filter"); f != want.end()) {
        want.erase(f);
        const auto addr = std::find(want.begin(), want.end(), "address");
        want.insert(addr == want.end() ? want.begin() : addr + 1, "filter");
    }
    expect(got == want, "the bar holds \"" + join(got) + "\"");
    const int y = t.address()->y() + t.address()->height() / 2;
    for (QWidget* b : {static_cast<QWidget*>(t.view_button()), static_cast<QWidget*>(t.sort_button()),
                       static_cast<QWidget*>(t.filter())}) {
        expect(b->y() <= y && y <= b->y() + b->height(), "the bar is not one row");
    }
});

const fileem::bdd::Step filter_width("the filter box is between {int}% and {int}% of a default text field's width",
                                     [](World& w, const StepArgs& a) {
                                         QLineEdit probe;
                                         probe.ensurePolished();
                                         const double ratio = w.app().tab().filter()->width() /
                                                              static_cast<double>(probe.sizeHint().width());
                                         // C++ only: the box is 136.5% of a default field instead of Java's 70%
                                         // (CPP.md, M11), so the scenario's range is scaled by 136.5 / 70
                                         constexpr double cpp_scale = 1.365 / 0.7;
                                         expect(ratio * 100 > a.integer(0) * cpp_scale &&
                                                    ratio * 100 < a.integer(1) * cpp_scale,
                                                "the filter is " + std::to_string(ratio * 100) + "% of a default field");
                                     });

const fileem::bdd::Step view_icon("the view button shows the {string} icon", [](World& w, const StepArgs& a) {
    FileTab& t = w.app().tab();
    const std::string want = fileem::view::info(mode_labelled(a.str(0))).icon;
    expect(fileem::ui::utf8(t.view_button()->property("icon-id").toString()) == want,
           "the view button shows " + fileem::ui::utf8(t.view_button()->property("icon-id").toString()));
});

const fileem::bdd::Step choose_in_button("I choose {string} from the view button", [](World& w, const StepArgs& a) {
    choose_view(w, mode_labelled(a.str(0)));
});

const fileem::bdd::Step view_and_icon("the view is {string} and the view button shows the {string} icon",
                                      [](World& w, const StepArgs& a) {
                                          FileTab& t = w.app().tab();
                                          expect(label_of(t.view_mode()) == a.str(0), "the view is " + label_of(t.view_mode()));
                                          const std::string want = fileem::view::info(mode_labelled(a.str(1))).icon;
                                          expect(fileem::ui::utf8(t.view_button()->property("icon-id").toString()) == want,
                                                 "the view button shows another icon");
                                      });

const fileem::bdd::Step button_marks("the view button's menu marks {string}", [](World& w, const StepArgs& a) {
    QMenu* m = w.app().tab().view_menu();
    std::vector<std::string> marked;
    for (const QAction* act : m->actions()) {
        if (act->isChecked()) {
            marked.push_back(fileem::ui::action_label(act));
        }
    }
    expect(marked == std::vector<std::string>{a.str(0)}, "the menu marks \"" + join(marked) + "\"");
});

const fileem::bdd::Step switch_new_tab("I switch the new tab to {string}", [](World& w, const StepArgs& a) {
    choose_view(w, mode_labelled(a.str(0)));
});

const fileem::bdd::Step new_tab_is_in("the new tab is in the {string} view", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.main_window().left().tab_count() >= 2, "there is no new tab");
    expect(d.wait_until([&] { return label_of(d.tab().view_mode()) == a.str(0); }),
           "the new tab is in the " + label_of(d.tab().view_mode()) + " view");
});

const fileem::bdd::Step tabs_views("the tabs' views are {string}", [](World& w, const StepArgs& a) {
    std::vector<std::string> got;
    for (FileTab* t : w.app().main_window().left().tabs()) {
        got.push_back(label_of(t->view_mode()));
    }
    expect(got == split_names(a.str(0)), "the tabs' views are \"" + join(got) + "\"");
});

const fileem::bdd::Step two_sized_files("a file {string} of {int} bytes and a file {string} of {int} bytes",
                                        [](World& w, const StepArgs& a) {
                                            write_file(w.path(a.str(0)), std::string(static_cast<std::size_t>(a.integer(1)), 'x'));
                                            write_file(w.path(a.str(2)), std::string(static_cast<std::size_t>(a.integer(3)), 'x'));
                                        });

const fileem::bdd::Step sort_icon_asc("the sort button shows the ascending icon", [](World& w, const StepArgs&) {
    expect(w.app().tab().sort_button()->property("icon-id").toString() == QStringLiteral("mdi2s-sort-ascending"),
           "the sort button does not show the ascending icon");
});

const fileem::bdd::Step sort_choose("I choose {string} and then {string} from the sort button",
                                    [](World& w, const StepArgs& a) {
                                        Driver& d = w.app();
                                        for (const std::string& label : {a.str(0), a.str(1)}) {
                                            QAction* act = fileem::ui::find_action(d.tab().sort_menu(), label);
                                            expect(act != nullptr, "the sort button has no \"" + label + "\"");
                                            act->trigger();
                                            d.wait_idle();
                                        }
                                    });

const fileem::bdd::Step sort_icon_desc("the sort button shows the descending icon with the tooltip {string}",
                                       [](World& w, const StepArgs& a) {
                                           FileTab& t = w.app().tab();
                                           expect(t.sort_button()->property("icon-id").toString() ==
                                                      QStringLiteral("mdi2s-sort-descending"),
                                                  "the sort button does not show the descending icon");
                                           expect(fileem::ui::utf8(t.sort_button()->toolTip()) == a.str(0),
                                                  "the tooltip is \"" + fileem::ui::utf8(t.sort_button()->toolTip()) + "\"");
                                       });

const fileem::bdd::Step list_sorted("the list is sorted by {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const auto column = fileem::columns::from_id(a.str(0));
    expect(column && d.table().sort().column == column, "the list is not sorted by " + a.str(0));
    const bool ascending = d.table().sort().ascending;
    std::vector<std::int64_t> sizes;
    for (int r = 0; r < d.tab().list_model().rowCount(); ++r) {
        sizes.push_back(d.tab().list_model().entry(r).size());
    }
    if (*column == fileem::columns::Column::Size) {
        expect(std::is_sorted(sizes.begin(), sizes.end(),
                              [&](std::int64_t x, std::int64_t y) { return ascending ? x < y : x > y; }),
               "the sizes are in the wrong order");
    }
});

// ---- item sizes ----

const fileem::bdd::Step size_buttons("the size buttons are {word}", [](World& w, const StepArgs& a) {
    FileTab& t = w.app().tab();
    const bool shown = a.str(0) == "shown";
    expect(t.smaller_button()->isVisible() == shown && t.bigger_button()->isVisible() == shown &&
               t.size_slider()->isVisible() == shown,
           std::string("the size buttons are ") + (shown ? "hidden" : "shown"));
});

const fileem::bdd::Step icons_are("the icons are {int} px", [](World& w, const StepArgs& a) {
    expect(w.app().wait_until([&] { return icons(w) == a.integer(0); }), "the icons are " + std::to_string(icons(w)) + " px");
});
const fileem::bdd::Step tiles_icons("the tiles' icons are {int} px", [](World& w, const StepArgs& a) {
    expect(w.app().tab().view_mode() == Mode::Tiles, "the view is not Tiles");
    expect(w.app().wait_until([&] { return icons(w) == a.integer(0); }), "the icons are " + std::to_string(icons(w)) + " px");
});
const fileem::bdd::Step icons_at_most("the icons are at most {int} px", [](World& w, const StepArgs& a) {
    expect(icons(w) <= a.integer(0), "the icons are " + std::to_string(icons(w)) + " px");
    expect(!w.app().tab().bigger_button()->isEnabled(), "the + button is still enabled");
});
const fileem::bdd::Step icons_between("the icons are between {int} and {int} px", [](World& w, const StepArgs& a) {
    expect(icons(w) > a.integer(0) && icons(w) <= a.integer(1), "the icons are " + std::to_string(icons(w)) + " px");
});

const fileem::bdd::Step click_twice("I click {string} twice", [](World& w, const StepArgs& a) {
    if (click_preview_button(w, a.str(0)) && click_preview_button(w, a.str(0))) {
        return;
    }
    click_size_button(w, a.str(0));
    click_size_button(w, a.str(0));
});

void click_until_disabled(World& w, const std::string& text) {
    for (int i = 0; i < 100 && size_button(w, text)->isEnabled(); ++i) {
        click_size_button(w, text);
    }
    expect(!size_button(w, text)->isEnabled(), "the \"" + text + "\" button never got disabled");
}

const fileem::bdd::Step switch_and_click("I switch to {string} and click {string} until it is disabled",
                                         [](World& w, const StepArgs& a) {
                                             choose_view(w, mode_labelled(a.str(0)));
                                             click_until_disabled(w, a.str(1));
                                         });

const fileem::bdd::Step switch_to("I switch to {string}", [](World& w, const StepArgs& a) {
    choose_view(w, mode_labelled(a.str(0)));
});
const fileem::bdd::Step switch_back("I switch back to {string}", [](World& w, const StepArgs& a) {
    choose_view(w, mode_labelled(a.str(0)));
});

const fileem::bdd::Step slider_hidden("the size slider is hidden", [](World& w, const StepArgs&) {
    expect(!w.app().tab().size_slider()->isVisible(), "the slider is shown");
});
const fileem::bdd::Step slider_middle("the size slider is shown at the middle", [](World& w, const StepArgs&) {
    QSlider* s = w.app().tab().size_slider();
    expect(s->isVisible() && s->value() == 0, "the slider is at " + std::to_string(s->value()));
});
const fileem::bdd::Step slider_at_middle("the slider is at the middle", [](World& w, const StepArgs&) {
    expect(w.app().tab().size_slider()->value() == 0, "the slider is not at the middle");
});
const fileem::bdd::Step slider_right("the slider is right of the middle", [](World& w, const StepArgs&) {
    expect(w.app().tab().size_slider()->value() > 0, "the slider is not right of the middle");
});

void move_slider(World& w, int value) {
    QSlider* s = w.app().tab().size_slider();
    state(w).slider_before = s->value();
    s->setValue(value);
    w.app().wait_idle();
}

const fileem::bdd::Step slider_right_end("I move the slider to the right end", [](World& w, const StepArgs&) {
    move_slider(w, w.app().tab().size_slider()->maximum());
});
const fileem::bdd::Step slider_left_end("I move the slider to the left end", [](World& w, const StepArgs&) {
    move_slider(w, w.app().tab().size_slider()->minimum());
});
const fileem::bdd::Step slider_half("I move the slider halfway to the right", [](World& w, const StepArgs&) {
    move_slider(w, w.app().tab().size_slider()->maximum() / 2);
});
const fileem::bdd::Step slider_next_to_middle("I move the slider just next to the middle", [](World& w, const StepArgs&) {
    move_slider(w, 20);
});
const fileem::bdd::Step slider_between("I move the slider to a position between two steps", [](World& w, const StepArgs&) {
    move_slider(w, 350);
    state(w).icons_before = icons(w);
    expect(std::abs(fileem::view::steps_for_slider(Mode::LargeIcons, 0.35) - std::round(fileem::view::steps_for_slider(Mode::LargeIcons, 0.35))) > 0.1,
           "that is not between two steps");
});
const fileem::bdd::Step same_size("the icons have the same size in pixels", [](World& w, const StepArgs&) {
    expect(w.app().wait_until([&] { return w.app().grid() != nullptr; }), "there is no grid after the restart");
    expect(icons(w) == state(w).icons_before,
           "the icons are " + std::to_string(icons(w)) + " px, not " + std::to_string(state(w).icons_before));
});
const fileem::bdd::Step snaps("it snaps to the middle and the icons are {int} px", [](World& w, const StepArgs& a) {
    expect(w.app().tab().size_slider()->value() == 0, "the slider did not snap to the middle");
    expect(icons(w) == a.integer(0), "the icons are " + std::to_string(icons(w)) + " px");
});
const fileem::bdd::Step icons_and_disabled("the icons are {int} px and {string} is disabled", [](World& w, const StepArgs& a) {
    expect(icons(w) == a.integer(0), "the icons are " + std::to_string(icons(w)) + " px");
    expect(!size_button(w, a.str(1))->isEnabled(), "the \"" + a.str(1) + "\" button is enabled");
});
const fileem::bdd::Step icons_and_slider("the icons are {int} px and the slider moved right", [](World& w, const StepArgs& a) {
    expect(icons(w) == a.integer(0), "the icons are " + std::to_string(icons(w)) + " px");
    expect(w.app().tab().size_slider()->value() > state(w).slider_before, "the slider did not move right");
});

const fileem::bdd::Step slider_double("I double-click the size slider", [](World& w, const StepArgs&) {
    QTest::mouseDClick(w.app().tab().size_slider(), Qt::LeftButton);
    w.app().wait_idle();
});

const fileem::bdd::Step view_with_icons("the view is {string} with {int} px icons", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return label_of(d.tab().view_mode()) == a.str(0) && d.grid() != nullptr; }),
           "the view is " + label_of(d.tab().view_mode()));
    expect(icons(w) == a.integer(1), "the icons are " + std::to_string(icons(w)) + " px");
});

const fileem::bdd::Step session_mentions("the session has {string} mentioning {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.main_window().collect_session();
    const auto v = d.session().get(a.str(0));
    expect(v && v->find(a.str(1)) != std::string::npos,
           "the session has \"" + v.value_or("(nothing)") + "\" under " + a.str(0));
});

// ---- the grid: mouse, keys ----

const fileem::bdd::Step ctrl_click("I Ctrl-click {string}", [](World& w, const StepArgs& a) {
    w.app().click_item(a.str(0), Qt::ControlModifier);
});
const fileem::bdd::Step click_shift("I click {string} and Shift-click {string}", [](World& w, const StepArgs& a) {
    w.app().click_item(a.str(0));
    w.app().click_item(a.str(1), Qt::ShiftModifier);
});
const fileem::bdd::Step double_click("I double-click {string}", [](World& w, const StepArgs& a) {
    w.app().click_item(a.str(0), Qt::NoModifier, true);
    w.app().wait_idle();
});
const fileem::bdd::Step grid_focus("the grid has the keyboard focus", [](World& w, const StepArgs&) {
    expect(w.app().grid() != nullptr && QApplication::focusWidget() == w.app().grid(),
           "the grid does not have the keyboard focus");
});

const fileem::bdd::Step several_per_row("the grid shows several items per row", [](World& w, const StepArgs&) {
    expect(grid_of(w).lanes() > 1, "the grid shows " + std::to_string(grid_of(w).lanes()) + " item per row");
});

void remember_click(World& w, const std::string& name) {
    Driver& d = w.app();
    ViewsState& s = state(w);
    d.click_item(name);
    s.clicked = d.row_of(name);
    s.lanes = grid_of(w).lanes();
    s.below = s.clicked + s.lanes;
}

const fileem::bdd::Step click_and_press("I click {string} and press {string}", [](World& w, const StepArgs& a) {
    remember_click(w, a.str(0));
    w.app().press(a.str(1));
    w.app().wait_idle();
});
const fileem::bdd::Step switch_click_press("I switch to {string}, click {string} and press {string}",
                                           [](World& w, const StepArgs& a) {
                                               choose_view(w, mode_labelled(a.str(0)));
                                               remember_click(w, a.str(1));
                                               w.app().press(a.str(2));
                                               w.app().wait_idle();
                                           });

std::string name_at(World& w, int row) {
    Driver& d = w.app();
    expect(row >= 0 && row < d.tab().list_model().rowCount(), "row " + std::to_string(row) + " does not exist");
    return d.tab().list_model().entry(row).name();
}

const fileem::bdd::Step one_below("the item one row below is selected", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    const std::string want = name_at(w, state(w).below);
    expect(d.wait_until([&] { return d.selected_names() == std::vector<std::string>{want}; }),
           "\"" + join(d.selected_names()) + "\" is selected, not \"" + want + "\"");
});
const fileem::bdd::Step that_and_before("that item and the one before it are selected", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    const std::vector<std::string> want = {name_at(w, state(w).below - 1), name_at(w, state(w).below)};
    expect(d.wait_until([&] { return d.selected_names() == want; }),
           "\"" + join(d.selected_names()) + "\" is selected, not \"" + join(want) + "\"");
});
const fileem::bdd::Step down_columns("{string} is selected, because List runs down the columns",
                                     [](World& w, const StepArgs& a) {
                                         Driver& d = w.app();
                                         expect(d.wait_until([&] { return d.selected_names() == split_names(a.str(0)); }),
                                                "\"" + join(d.selected_names()) + "\" is selected");
                                     });
const fileem::bdd::Step one_column("the item one column further is selected", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    // from the item below the first one (List: the second name), one column on is a whole column of lanes further
    const std::string want = name_at(w, 1 + state(w).lanes);
    expect(d.wait_until([&] { return d.selected_names() == std::vector<std::string>{want}; }),
           "\"" + join(d.selected_names()) + "\" is selected, not \"" + want + "\"");
});

// ---- the box ----

const fileem::bdd::Step drag_box("I drag a box from the empty space right of {string} left into {string}",
                                 [](World& w, const StepArgs& a) {
                                     Driver& d = w.app();
                                     FileGrid& g = grid_of(w);
                                     const int empty_row = d.row_of(a.str(0)) + 1;
                                     expect(empty_row >= d.tab().list_model().rowCount() && empty_row % g.lanes() != 0,
                                            "no empty slot right of " + a.str(0));
                                     g.ensure_visible(d.row_of(a.str(0)));
                                     const QPoint from = g.item_rect(empty_row).center();
                                     const QPoint to = g.center_of(d.row_of(a.str(1)));
                                     d.send_mouse(&g, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
                                     const int steps = 6;
                                     for (int i = 1; i <= steps; ++i) {
                                         const QPoint at = from + (to - from) * i / steps;
                                         d.send_mouse(&g, QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton);
                                     }
                                     state(w).release_at = to;
                                 });
const fileem::bdd::Step box_shown("the selection box is shown while dragging", [](World& w, const StepArgs&) {
    expect(grid_of(w).marquee_active() && !grid_of(w).marquee_rect().isEmpty(), "no selection box is shown");
});
const fileem::bdd::Step box_released("after release {string} is selected and the box is hidden",
                                     [](World& w, const StepArgs& a) {
                                         Driver& d = w.app();
                                         FileGrid& g = grid_of(w);
                                         d.send_mouse(&g, QEvent::MouseButtonRelease, state(w).release_at, Qt::LeftButton,
                                                      Qt::NoButton);
                                         d.wait_idle();
                                         expect(!g.marquee_active(), "the box is still shown");
                                         expect(d.selected_names() == split_names(a.str(0)),
                                                "\"" + join(d.selected_names()) + "\" is selected");
                                     });
const fileem::bdd::Step click_empty("I click empty space in the grid", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    FileGrid& g = grid_of(w);
    const int row = d.tab().list_model().rowCount();  // the first slot nobody uses
    d.click_at(&g, g.item_rect(row).center());
    d.wait_idle();
});

// ---- drops and menus ----

const fileem::bdd::Step folder_and_files("a folder {string} and the files {string}", [](World& w, const StepArgs& a) {
    fs::create_directories(w.path(a.str(0)));
    for (const std::string& n : split_names(a.str(1))) {
        write_file(w.path(n), "x");
    }
});
const fileem::bdd::Step file_and_folder("a file {string} containing {string} and a folder {string}",
                                        [](World& w, const StepArgs& a) {
                                            write_file(w.path(a.str(0)), a.str(1));
                                            fs::create_directories(w.path(a.str(2)));
                                        });
const fileem::bdd::Step drag_single("I drag {string} onto {string} with a single press", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    FileGrid& g = grid_of(w);
    d.drag(&g, g.center_of(d.row_of(a.str(0))), &g, g.center_of(d.row_of(a.str(1))));
});
const fileem::bdd::Step no_program("no program was launched", [](World&, const StepArgs&) {
    expect(fileem::platform::Shell::launched().empty(), "a program was started");
});
const fileem::bdd::Step right_click_empty("I right-click empty space in the grid", [](World& w, const StepArgs&) {
    w.app().right_click_empty();
});

// ---- thumbnails ----

bool wait_thumbnail(World& w, const std::string& name) {
    Driver& d = w.app();
    return d.wait_until([&] { return grid_of(w).thumbnail(d.row_of(name)) != nullptr; });
}

const fileem::bdd::Step png_and_file("a PNG {string} and a file {string}", [](World& w, const StepArgs& a) {
    write_bytes(w.path(a.str(0)), fixtures::png(64, 40, 0, 0, 255));
    write_file(w.path(a.str(1)), "x");
});
const fileem::bdd::Step shows_thumbnail("{string} shows a thumbnail", [](World& w, const StepArgs& a) {
    expect(wait_thumbnail(w, a.str(0)), "\"" + a.str(0) + "\" shows no thumbnail");
});
const fileem::bdd::Step shows_type_icon("{string} shows its type icon", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const int row = d.row_of(a.str(0));
    FileGrid& g = grid_of(w);
    const fileem::FileEntry e = d.tab().list_model().entry(row);
    if (g.icon_px() >= fileem::view::kThumbnailMin && fileem::img::thumbs::supports(e)) {
        // an image that cannot be shown: wait for the decoder to give up, then it must still show the type icon
        expect(d.wait_until([&] { return d.main_window().services().thumbnails.failed(e, g.icon_px()); }),
               "the decoder did not give up on \"" + a.str(0) + "\"");
    }
    expect(g.thumbnail(row) == nullptr, "\"" + a.str(0) + "\" shows a thumbnail");
});
const fileem::bdd::Step psd_and_file("a 2\xC3\x97" "2 red raw RGB Photoshop file {string} and a file {string}",
                                     [](World& w, const StepArgs& a) {
                                         fixtures::Psd psd;
                                         psd.width = 2;
                                         psd.height = 2;
                                         psd.planes = {fixtures::plane(2, 2, [](int, int) { return 255; }),
                                                       fixtures::plane(2, 2, [](int, int) { return 0; }),
                                                       fixtures::plane(2, 2, [](int, int) { return 0; })};
                                         write_bytes(w.path(a.str(0)), fixtures::psd(psd));
                                         write_file(w.path(a.str(1)), "x");
                                     });
const fileem::bdd::Step shows_red("{string} shows a red thumbnail at its load size", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(wait_thumbnail(w, a.str(0)), "\"" + a.str(0) + "\" shows no thumbnail");
    const QImage* img = grid_of(w).thumbnail(d.row_of(a.str(0)));
    const QColor c = img->pixelColor(img->width() / 2, img->height() / 2);
    expect(c.red() > 200 && c.green() < 50 && c.blue() < 50, "the thumbnail is not red");
    const auto decodes = d.main_window().services().thumbnails.decodes();
    expect(std::any_of(decodes.begin(), decodes.end(),
                       [&](const auto& p) { return p.first.filename() == a.str(0) && p.second == 96; }),
           "\"" + a.str(0) + "\" was not decoded at 96 px");
});
const fileem::bdd::Step cr2_and_file("a CR2 {string} with an embedded JPEG and a file {string}",
                                     [](World& w, const StepArgs& a) {
                                         write_bytes(w.path(a.str(0)),
                                                     fixtures::cr2(fixtures::jpeg(640, 480), fixtures::jpeg(160, 120), 1));
                                         write_file(w.path(a.str(1)), "x");
                                     });
const fileem::bdd::Step j2k_files("the files {string} (OpenJPEG), {string}, {string} and a broken {string}",
                                  [](World& w, const StepArgs& a) {
                                      fs::copy_file(fs::path(FILEEM_TEST_DATA) / "jpeg2000" / a.str(0), w.path(a.str(0)));
                                      fixtures::Bytes ppm = fixtures::netpbm("P6 2 1 255\n", {0, 255, 0, 255, 255, 255});
                                      write_bytes(w.path(a.str(1)), ppm);
                                      write_file(w.path(a.str(2)), "x");
                                      write_file(w.path(a.str(3)), "not an image");
                                  });
const fileem::bdd::Step two_show("{string} and {string} show thumbnails", [](World& w, const StepArgs& a) {
    expect(wait_thumbnail(w, a.str(0)), "\"" + a.str(0) + "\" shows no thumbnail");
    expect(wait_thumbnail(w, a.str(1)), "\"" + a.str(1) + "\" shows no thumbnail");
});

/// The colour the nth PNG of "300 PNG files" has.
QColor color_of_png(int i) {
    return QColor(i % 256, (i / 256) % 256, 128);
}

const fileem::bdd::Step many_pngs("{int} PNG files", [](World& w, const StepArgs& a) {
    for (int i = 0; i < a.integer(0); ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "img%03d.png", i);
        const QColor c = color_of_png(i);
        write_bytes(w.path(name), fixtures::png(8, 8, static_cast<std::uint8_t>(c.red()),
                                                static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue())));
    }
});
const fileem::bdd::Step scroll_end("I scroll to the end quickly", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    QScrollBar* bar = grid_of(w).scroll_bar();
    bar->setValue(bar->maximum());
    d.wait_idle();
    auto& thumbs = d.main_window().services().thumbnails;
    expect(d.wait_until([&] { return thumbs.running() == 0 && thumbs.waiting() == 0; }), "the decoders never went idle");
    d.wait_idle();
});
const fileem::bdd::Step only_in_view("only items in view were decoded at {int} px", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    FileGrid& g = grid_of(w);
    const auto decodes = d.main_window().services().thumbnails.decodes();
    expect(!decodes.empty(), "nothing was decoded");
    expect(static_cast<long>(decodes.size()) < d.tab().list_model().rowCount() / 2,
           std::to_string(decodes.size()) + " decodes for " + std::to_string(d.tab().list_model().rowCount()) + " items");
    for (const auto& [path, load] : decodes) {
        expect(load == a.integer(0), path.filename().string() + " was decoded at " + std::to_string(load) + " px");
        const int row = d.tab().list_model().row_of(path);
        expect(row >= 0, path.filename().string() + " is not in the list");
        const bool seen = std::any_of(g.seen_ranges().begin(), g.seen_ranges().end(),
                                      [&](const auto& r) { return row >= r.first && row <= r.second; });
        expect(seen, path.filename().string() + " was decoded without ever being in view");
    }
});
const fileem::bdd::Step no_other_thumbnail("no cell shows a thumbnail of another file", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    FileGrid& g = grid_of(w);
    int shown = 0;
    for (const int row : g.visible_indices()) {
        const QImage* img = g.thumbnail(row);
        if (img == nullptr) {
            continue;
        }
        ++shown;
        const std::string name = d.tab().list_model().entry(row).name();  // img042.png
        const QColor want = color_of_png(std::stoi(name.substr(3, 3)));
        const QColor got = img->pixelColor(img->width() / 2, img->height() / 2);
        expect(got.red() == want.red() && got.green() == want.green() && got.blue() == want.blue(),
               name + " shows the picture of another file");
    }
    expect(shown > 0, "no thumbnail is shown at the end of the list");
});

// ---- Space marking (columns_and_keyboard.feature) ----

const fileem::bdd::Step focus_on("I focus {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    d.table().focus_row(d.row_of(a.str(0)));
    d.tab().view()->setFocus();
    d.wait_idle();
});
const fileem::bdd::Step switch_and_mark("I switch to the {string} view and mark {string} with Space",
                                        [](World& w, const StepArgs& a) {
                                            Driver& d = w.app();
                                            choose_view(w, mode_labelled(a.str(0)));
                                            d.tab().focus_table();
                                            // the focus is on the last item; one step back (the marks stay), then Space
                                            d.press("Left");
                                            expect(d.tab().list_model().entry(d.table().focused_row()).name() == a.str(1),
                                                   "the focus is not on \"" + a.str(1) + "\"");
                                            d.press("Space");
                                            d.wait_idle();
                                        });
const fileem::bdd::Step type_continues("the type-ahead continues with the space and {string} is selected",
                                       [](World& w, const StepArgs& a) {
                                           Driver& d = w.app();
                                           expect(d.wait_until([&] { return d.selected_names() == split_names(a.str(0)); }),
                                                  "\"" + join(d.selected_names()) + "\" is selected");
                                       });
const fileem::bdd::Step selected_focus_stays("{string} is selected and the focus stays on {string}",
                                             [](World& w, const StepArgs& a) {
                                                 Driver& d = w.app();
                                                 const auto focus_name = [&] {
                                                     const int row = d.table().focused_row();
                                                     return row < 0 ? std::string() : d.tab().list_model().entry(row).name();
                                                 };
                                                 expect(d.wait_until([&] {
                                                     return d.selected_names() == split_names(a.str(0)) && focus_name() == a.str(1);
                                                 }),
                                                        "\"" + join(d.selected_names()) + "\" is selected, the focus is on \"" +
                                                            focus_name() + "\"");
                                             });
const fileem::bdd::Step focus_and_selected("the focus is on {string} and {string} is selected",
                                           [](World& w, const StepArgs& a) {
                                               Driver& d = w.app();
                                               const auto focus_name = [&] {
                                                   const int row = d.table().focused_row();
                                                   return row < 0 ? std::string() : d.tab().list_model().entry(row).name();
                                               };
                                               expect(d.wait_until([&] {
                                                   return d.selected_names() == split_names(a.str(1)) && focus_name() == a.str(0);
                                               }),
                                                      "\"" + join(d.selected_names()) + "\" is selected, the focus is on \"" +
                                                          focus_name() + "\"");
                                           });

}  // namespace
