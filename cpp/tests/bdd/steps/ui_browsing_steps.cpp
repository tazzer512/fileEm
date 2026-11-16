// Steps of spec/features/ui/browsing.feature (and the shared "file list" phrasings): the main
// window, the Details list, navigation, the address bar and the filter box.
#include <QApplication>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <QHeaderView>
#include <chrono>
#include <set>

#include "core/fs_util.h"
#include "core/os.h"
#include "platform/shell.h"
#include "ui/main_window.h"
#include "ui/qt_text.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using namespace fileem::bdd::ui_steps;

struct BrowsingState {
    std::shared_ptr<fileem::bdd::ListingGate> gate;
    fs::path blocked;
};

// ---- starting and showing ----

const fileem::bdd::Step started("fileEm is started with an empty session",
                                [](World& w, const StepArgs&) { w.app().wait_idle(); });
const fileem::bdd::Step starts("fileEm starts", [](World& w, const StepArgs&) { w.app().wait_idle(); });

const fileem::bdd::Step showing_tmp("fileEm is showing <tmp>",
                                    [](World& w, const StepArgs&) { show_folder(w, w.tmp()); });
const fileem::bdd::Step showing("fileEm is showing {string}",
                                [](World& w, const StepArgs& a) { show_folder(w, w.path(a.str(0))); });

const fileem::bdd::Step shows_home("the tab shows the home folder", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.tab().current_dir() == w.home() && !d.tab().navigating(); }),
           "the tab shows " + d.tab().current_dir().string() + ", not " + w.home().string());
});

const fileem::bdd::Step tab_shows_tmp("the tab shows <tmp>", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.tab().current_dir() == w.tmp() && !d.tab().navigating(); }),
           "the tab shows " + d.tab().current_dir().string());
});

const fileem::bdd::Step tab_shows("the tab shows {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path want = w.path(a.str(0));
    expect(d.wait_until([&] { return d.tab().current_dir() == want && !d.tab().navigating(); }),
           "the tab shows " + d.tab().current_dir().string() + ", not " + want.string());
});

const fileem::bdd::Step sections("the tree's sections are {string} on Linux or {string} on Windows",
                                 [](World& w, const StepArgs& a) {
                                     const std::string want = fileem::os::is_windows() ? a.str(1) : a.str(0);
                                     auto& m = w.app().tree().tree_model();
                                     const std::string got = m.quick_header()->label + ", " + m.volumes_header()->label;
                                     expect(got == want, "the tree's sections are \"" + got + "\"");
                                 });

const fileem::bdd::Step second_hidden("the second side is hidden", [](World& w, const StepArgs&) {
    expect(!w.app().main_window().is_dual(), "the second side is shown");
});

// ---- files ----

const fileem::bdd::Step files_list("the files {string}", [](World& w, const StepArgs& a) {
    for (const std::string& n : split_names(a.str(0))) {
        write_file(w.path(n), "x");
    }
});

const fileem::bdd::Step hidden_file("a hidden file {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    write_file(p, "x");
#ifdef _WIN32
    SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_HIDDEN);
#endif
});

const fileem::bdd::Step numbered_files("{int} files {string} \xE2\x80\xA6 {string}", [](World& w, const StepArgs& a) {
    for (const std::string& n : expand_range(a.str(1), a.str(2))) {
        write_file(w.path(n), "x");
    }
});

const fileem::bdd::Step created_outside("a file {string} is created outside fileEm",
                                        [](World& w, const StepArgs& a) { write_file(w.path(a.str(0)), "x"); });

const fileem::bdd::Step deleted_and_created("{string} is deleted and {string} is created outside fileEm",
                                            [](World& w, const StepArgs& a) {
                                                fs::remove_all(w.path(a.str(0)));
                                                write_file(w.path(a.str(1)), "x");
                                            });

const fileem::bdd::Step created_in_list("{string} is created outside fileEm",
                                        [](World& w, const StepArgs& a) { write_file(w.path(a.str(0)), "x"); });

const fileem::bdd::Step deleted_outside("{string} is deleted outside fileEm",
                                        [](World& w, const StepArgs& a) { fs::remove_all(w.path(a.str(0))); });

// ---- the list ----

const fileem::bdd::Step list_shows("the list shows {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const std::vector<std::string> want = split_names(a.str(0));
    expect(d.wait_until([&] { return visible_list(w) == want; }),
           "the list shows \"" + join(visible_list(w)) + "\", not \"" + join(want) + "\"");
});

const fileem::bdd::Step selected_is("{string} is selected", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const std::vector<std::string> want = split_names(a.str(0));
    expect(d.wait_until([&] { return d.selected_names() == want; }),
           "\"" + join(d.selected_names()) + "\" is selected, not \"" + join(want) + "\"");
});

const fileem::bdd::Step select_names("I select {string}",
                                     [](World& w, const StepArgs& a) { w.app().select_names(split_names(a.str(0))); });

const fileem::bdd::Step header_click("I click the {string} column header", [](World& w, const StepArgs& a) {
    for (fileem::columns::Column c : fileem::columns::kAll) {
        if (a.str(0) == fileem::columns::info(c).title) {
            w.app().click_header(c);
            w.app().wait_idle();
            return;
        }
    }
    throw std::runtime_error("no column \"" + a.str(0) + "\"");
});

// ---- keys ----

const fileem::bdd::Step press("I press {string}", [](World& w, const StepArgs& a) {
    w.app().press(a.str(0));
    w.app().wait_idle();
});

const fileem::bdd::Step type_text("I type {string}", [](World& w, const StepArgs& a) {
    w.app().type(a.str(0));
    w.app().wait_idle();
});

const fileem::bdd::Step press_type_press("I press {string} and type {string} and press {string}",
                                         [](World& w, const StepArgs& a) {
                                             w.app().press(a.str(0));
                                             w.app().type(a.str(1));
                                             w.app().press(a.str(2));
                                             w.app().wait_idle();
                                         });

const fileem::bdd::Step type_full_path("I type the full path of {string} and press {string}",
                                       [](World& w, const StepArgs& a) {
                                           w.app().type(fileem::fs_util::to_utf8(w.path(a.str(0))));
                                           w.app().press(a.str(1));
                                           w.app().wait_idle();
                                       });

const fileem::bdd::Step navigates("the active tab navigates to {string}",
                                  [](World& w, const StepArgs& a) { w.app().tab().navigate_to(w.path(a.str(0))); });

const fileem::bdd::Step opens_tab("the tab opens {string}", [](World& w, const StepArgs& a) {
    w.app().tab().navigate_to(w.path(a.str(0)));
    w.app().wait_idle();
});

const fileem::bdd::Step opens_app("fileEm opens {string}",
                                  [](World& w, const StepArgs& a) { w.app().tab().navigate_to(w.path(a.str(0))); });

// ---- opening files, the address bar ----

const fileem::bdd::Step asked_to_open("the app asked to open {string}", [](World& w, const StepArgs& a) {
    const std::string want = "open " + fileem::fs_util::to_utf8(w.path(a.str(0)));
    expect(w.app().wait_until([&] {
        const auto launched = fileem::platform::Shell::launched();
        return std::find(launched.begin(), launched.end(), want) != launched.end();
    }),
           "the app didn't ask to " + want);
});

const fileem::bdd::Step status_cant_open("the status line says the folder can't be opened", [](World& w,
                                                                                               const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.tab().status_text().contains("can't be opened"); }),
           "the status line says \"" + fileem::ui::utf8(d.tab().status_text()) + "\"");
});

const fileem::bdd::Step breadcrumbs_again("the address bar shows breadcrumbs again", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return !d.tab().address()->is_editing(); }), "the address bar is still a text field");
    expect(!d.tab().address()->crumb_buttons().empty(), "no breadcrumbs");
});

const fileem::bdd::Step has_crumb("the address bar has a crumb {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] {
        for (const auto* b : d.tab().address()->crumb_buttons()) {
            if (b->text() == fileem::ui::plain_text(a.str(0))) {
                return true;
            }
        }
        return false;
    }),
           "no crumb \"" + a.str(0) + "\"");
});

const fileem::bdd::Step underscores("menu items showing file names show underscores literally", [](World&,
                                                                                                   const StepArgs&) {
    // Qt's mnemonic marker is "&", not "_": an underscore stays as it is, an ampersand is doubled
    expect(fileem::ui::plain_text("2019_09_08") == "2019_09_08", "an underscore changed");
    expect(fileem::ui::plain_text("a&b") == "a&&b", "an ampersand is not escaped");
});

const fileem::bdd::Step click_crumb("I click the crumb {string}",
                                    [](World& w, const StepArgs& a) { w.app().click_crumb(a.str(0)); });

// ---- filter box and status line ----

const fileem::bdd::Step status_says("the status line says {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const auto matches = [&] {
        const std::string text = fileem::ui::utf8(d.tab().status_text());
        // the free space of the drive follows after a gap: "2 items (1 hidden)     52 GB free"
        return text == a.str(0) || text.rfind(a.str(0) + "     ", 0) == 0;
    };
    expect(d.wait_until(matches), "the status line says \"" + fileem::ui::utf8(d.tab().status_text()) + "\"");
});

const fileem::bdd::Step status_mentions("the status line mentions {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return fileem::ui::utf8(d.tab().status_text()).find(a.str(0)) != std::string::npos; }),
           "the status line says \"" + fileem::ui::utf8(d.tab().status_text()) + "\"");
});

const fileem::bdd::Step list_has_focus("the list has the keyboard focus", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return QApplication::focusWidget() == &d.table(); }), "the list doesn't have the focus");
});

const fileem::bdd::Step open_another("I open another folder", [](World& w, const StepArgs&) {
    fs::create_directories(w.path("another"));
    w.app().tab().navigate_to(w.path("another"));
    w.app().wait_idle();
});

const fileem::bdd::Step filter_empty("the filter box is empty", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.tab().filter()->text().isEmpty(); }), "the filter box has text");
});

const fileem::bdd::Step watching_off("watching is switched off for the test", [](World& w, const StepArgs&) {
    w.app().main_window().services().watching = false;
    w.app().tab().stop_watching();
});

// ---- a listing that blocks ----

const fileem::bdd::Step slow_folder("a folder {string} whose listing blocks until released",
                                    [](World& w, const StepArgs& a) {
                                        fs::create_directories(w.path(a.str(0)));
                                        auto& s = w.state<BrowsingState>();
                                        s.blocked = w.path(a.str(0));
                                        s.gate = w.app().hold_listing(s.blocked);
                                    });

const fileem::bdd::Step open_then_open("I open {string} and then open {string} before it is listed",
                                       [](World& w, const StepArgs& a) {
                                           Driver& d = w.app();
                                           auto& s = w.state<BrowsingState>();
                                           d.tab().navigate_to(w.path(a.str(0)));
                                           expect(d.wait_until([&] { return s.gate->is_reached(); }),
                                                  "the listing never started");
                                           fs::create_directories(w.path(a.str(1)));
                                           d.tab().navigate_to(w.path(a.str(1)));
                                           d.wait_idle();
                                       });

const fileem::bdd::Step listing_cancelled(
    "the listing of {string} was cancelled and never shown", [](World& w, const StepArgs& a) {
        Driver& d = w.app();
        auto& s = w.state<BrowsingState>();
        expect(d.wait_until([&] { return s.gate->was_cancelled(); }), "the listing of the folder was not cancelled");
        const auto& shown = d.shown_dirs();
        expect(std::find(shown.begin(), shown.end(), w.path(a.str(0))) == shown.end(),
               "the cancelled folder was shown");
    });

// ---- a refresh and a big selection ----

const fileem::bdd::Step refreshed("the folder is refreshed", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.count_selection_changes();
    d.tab().refresh();
    d.wait_idle();
});

const fileem::bdd::Step all_selected("all {int} files are still selected", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return static_cast<long>(d.selected_names().size()) == a.integer(0); }),
           std::to_string(d.selected_names().size()) + " files are selected");
});

const fileem::bdd::Step at_most("the selection changed at most {int} times during the refresh", [](World& w,
                                                                                                   const StepArgs& a) {
    expect(w.app().selection_changes() <= a.integer(0),
           "the selection changed " + std::to_string(w.app().selection_changes()) + " times");
});

}  // namespace
