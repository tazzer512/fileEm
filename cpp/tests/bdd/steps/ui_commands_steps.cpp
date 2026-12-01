// Steps of spec/features/ui/file_commands.feature and the clipboard scenarios of
// ui/clipboard_and_progress.feature (M7a): dialogs, the file commands, the Trash stand-in and the
// OS clipboard (Qt's offscreen one). Progress rows, pause/resume, cancel and conflicts are M7b.
#include <QElapsedTimer>
#include <filesystem>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "core/fs_util.h"
#include "ops_state.h"
#include "ui/main_window.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using namespace fileem::bdd::ui_steps;

struct CommandsState {
    std::shared_ptr<fileem::bdd::TestTrash> trash;
    std::vector<std::pair<fs::path, fs::perms>> restore;
    ~CommandsState() {
        std::error_code ec;
        for (const auto& [p, perms] : restore) {
            fs::permissions(p, perms, ec);
        }
    }
};

bool exists_nofollow(const fs::path& p) {
    std::error_code ec;
    const auto st = fs::symlink_status(p, ec);
    return !ec && st.type() != fs::file_type::not_found;
}

// ---- navigation ----

// "I open "to"": the folder is opened in the tab (the scenarios' folders sit beside each other, so
// this is the address bar's job, not a double-click in the list).
const fileem::bdd::Step open_folder("I open {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path dir = w.path(a.str(0));
    d.tab().navigate_to(dir);
    expect(d.wait_until([&] { return d.tab().current_dir() == dir && !d.tab().navigating(); }),
           "the tab doesn't show " + dir.string());
    d.wait_idle();
    d.tab().focus_table();
});

// ---- dialogs ----

const fileem::bdd::Step answer("I answer the dialog with {string}",
                               [](World& w, const StepArgs& a) { w.app().answer_dialog(a.str(0)); });

const fileem::bdd::Step click_in_dialog("I click {string} in the dialog",
                                        [](World& w, const StepArgs& a) { w.app().click_dialog_button(a.str(0)); });

const fileem::bdd::Step dialog_open_with_error("the dialog is still open, showing an error",
                                               [](World& w, const StepArgs&) {
                                                   Driver& d = w.app();
                                                   d.wait_idle();
                                                   expect(d.dialog() != nullptr, "the dialog closed");
                                                   expect(!d.dialog_error().empty(), "the dialog shows no error");
                                               });

const fileem::bdd::Step dialog_says("a dialog says {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    release_ejector(w);  // an eject held for the steps that look at it while it runs: its message comes after it
    expect(d.wait_until([&] { return d.dialog() != nullptr; }), "no dialog opened");
    const std::string text = d.dialog_text();
    expect(text.find(a.str(0)) != std::string::npos, "the dialog says \"" + text + "\"");
});

// ---- files ----

const fileem::bdd::Step folder_exists("the folder {string} exists", [](World& w, const StepArgs& a) {
    expect(fs::is_directory(w.path(a.str(0))), "the folder \"" + a.str(0) + "\" does not exist");
});

const fileem::bdd::Step both_missing("{string} and {string} do not exist", [](World& w, const StepArgs& a) {
    for (int i = 0; i < 2; ++i) {
        expect(!exists_nofollow(w.path(a.str(i))), "\"" + a.str(i) + "\" exists");
    }
});

const fileem::bdd::Step list_empty("the list is empty", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return visible_list(w).empty(); }), "the list shows \"" + join(visible_list(w)) + "\"");
});

const fileem::bdd::Step read_only_dir("a file {string} containing {string} in a read-only folder {string}",
                                      [](World& w, const StepArgs& a) {
#ifdef _WIN32
                                          (void)w;
                                          (void)a;
                                          throw fileem::bdd::SkipScenario{
                                              "folder permissions work differently on Windows"};
#else
                                          if (::geteuid() == 0) {
                                              throw fileem::bdd::SkipScenario{"root ignores folder permissions"};
                                          }
                                          write_file(w.path(a.str(0)), a.str(1));
                                          const fs::path dir = w.path(a.str(2));
                                          fs::permissions(dir, fs::perms::owner_read | fs::perms::owner_exec);
                                          w.state<CommandsState>().restore.emplace_back(dir, fs::perms::owner_all);
#endif
                                      });

// ---- the Trash stand-in ----

const fileem::bdd::Step test_trash("a test trash", [](World& w, const StepArgs&) {
    auto& s = w.state<CommandsState>();
    s.trash = std::make_shared<fileem::bdd::TestTrash>(w.config_dir() / "testtrash");  // never the real Trash
    w.app().set_trash(s.trash);
});

const fileem::bdd::Step in_test_trash("{string} is in the test trash", [](World& w, const StepArgs& a) {
    auto& s = w.state<CommandsState>();
    expect(s.trash != nullptr, "there is no test trash");
    expect(exists_nofollow(s.trash->root() / fileem::fs_util::from_utf8(a.str(0))),
           "\"" + a.str(0) + "\" is not in the test trash");
    expect(!exists_nofollow(w.path(a.str(0))), "\"" + a.str(0) + "\" is still where it was");
});

// ---- the clipboard ----

const fileem::bdd::Step clipboard_empty("the clipboard is empty", [](World& w, const StepArgs&) {
    auto& c = w.app().main_window().services().clipboard;
    expect(!c.has_files() && c.files().empty(), "the clipboard still holds files");
});

// ---- operations ----

// The copy runs through OperationUi like a user's paste; "within 350 ms" is the step's wait: the
// operation must be done before its row would appear.
const fileem::bdd::Step quick_copy("a copy of {string} finishes within 350 ms", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const fs::path target = w.config_dir() / "quick-target";
    fs::create_directories(target);
    QElapsedTimer timer;
    timer.start();
    d.main_window().run_operation(fileem::ops::Kind::Copy, {w.path(a.str(0))}, target);
    // the operation's own time: the refresh of the folders afterwards is not part of it
    d.wait_until([&] { return !d.main_window().operations_running(); });
    const qint64 took = timer.elapsed();
    d.wait_operations();
    expect(exists_nofollow(target / w.path(a.str(0)).filename()), "the copy did not arrive");
    expect(took < 350, "the copy took " + std::to_string(took) + " ms");
});

const fileem::bdd::Step no_progress("no progress window was shown", [](World& w, const StepArgs&) {
    expect(w.app().main_window().operations().rows_shown() == 0, "a progress row was shown");
});

}  // namespace
