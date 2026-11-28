// Steps of the progress window scenarios of ui/clipboard_and_progress.feature (M7b): rows, Pause /
// Resume, Cancel, inline conflict questions, the fake clock, quitting with operations running.
// Operations are held in a conflict handler on a latch (like the Java tests' `blockedCopy`), never
// with big files or sleeps. Steps that hold an operation never go through `wait_idle`.
#include <QApplication>
#include <QPushButton>
#include <QWidget>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <mutex>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "core/fs_util.h"
#include "ops_state.h"
#include "ui/explorer_side.h"
#include "ui/main_window.h"
#include "ui/progress_window.h"
#include "ui/qt_text.h"
#include "ui/termination.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::ProgressWindow;
using namespace fileem::bdd::ui_steps;
using namespace std::chrono_literals;

/// The latch a held operation waits on in its conflict handler; opening it (or cancelling the
/// operation) lets the worker go on.
struct Hold {
    std::mutex mutex;
    std::condition_variable_any cv;
    bool released = false;
    void release() {
        {
            const std::lock_guard lock(mutex);
            released = true;
        }
        cv.notify_all();
    }
};

class HeldHandler final : public fileem::ops::ConflictHandler {
public:
    explicit HeldHandler(std::shared_ptr<Hold> hold) : hold_(std::move(hold)) {}
    fileem::ops::Decision resolve(const fs::path&, const fs::path&, std::stop_token stop) override {
        std::unique_lock lock(hold_->mutex);
        hold_->cv.wait(lock, stop, [&] { return hold_->released; });
        return {fileem::ops::Resolution::Skip, false};
    }

private:
    std::shared_ptr<Hold> hold_;
};

struct ProgressState {
    std::shared_ptr<Hold> hold = std::make_shared<Hold>();
    std::vector<fileem::ops::Handle> ops;
    std::vector<fs::path> targets;  // each operation's target folder
    int counter = 0;
    ~ProgressState() {
        hold->release();
        for (fileem::ops::Handle h : ops) {  // nothing keeps running (or paused) into the next scenario
            h.resume();
            h.cancel();
            h.await_stopped(5s);
        }
    }
    fileem::ops::Handle current() const {
        expect(!ops.empty(), "no operation was started");
        return ops.back();
    }
};

ProgressState& state(World& w) {
    return w.state<ProgressState>();
}

fileem::ui::OperationUi& ui_of(World& w) {
    return w.app().main_window().operations();
}

ProgressWindow& window_of(World& w) {
    ProgressWindow* pw = ui_of(w).progress_window();
    expect(pw != nullptr, "no progress window was created");
    return *pw;
}

int row_of(World& w, const fileem::ops::Handle& h) {
    const int id = ui_of(w).row_id(h);
    expect(id != 0, "the operation is not running");
    return id;
}

/// Starts a copy that waits in its conflict handler until the hold opens. With `more`, a second file
/// follows the conflicting one, so the operation still has a step left to pause at.
/// `into`: the target folder (default `<name>-dst`).
fileem::ops::Handle blocked_copy(World& w, std::string name, bool more, const fs::path& into = {}) {
    ProgressState& s = state(w);
    std::vector<fs::path> sources;
    const fs::path src = w.path(name + "-src");
    const fs::path dst = into.empty() ? w.path(name + "-dst") : into;
    write_file(src / (name + ".txt"), name);
    write_file(dst / (name + ".txt"), "existing");
    sources.push_back(src / (name + ".txt"));
    if (more) {
        write_file(src / (name + "-2.txt"), name);
        sources.push_back(src / (name + "-2.txt"));
    }
    fileem::ops::FileOperation op(fileem::ops::Kind::Copy, sources, dst, std::make_shared<HeldHandler>(s.hold));
    auto& mw = w.app().main_window();
    s.ops.push_back(mw.operations().start(op, [&mw](const std::set<fs::path>& dirs) { mw.refresh_dirs(dirs); }));
    s.targets.push_back(dst);
    fileem::bdd::ops_state(w).handle = s.ops.back();  // what the operations features' "the operation is ..." read
    return s.ops.back();
}

bool wait_row(World& w, const fileem::ops::Handle& h) {
    Driver& d = w.app();
    return d.wait_until([&] {
        ProgressWindow* pw = ui_of(w).progress_window();
        const int id = ui_of(w).row_id(h);
        return pw != nullptr && id != 0 && pw->has_row(id);
    });
}

bool window_closed(World& w) {
    return w.app().wait_until([&] { return !ui_of(w).progress_visible(); });
}

QPushButton& button(QPushButton* b, const std::string& what) {
    expect(b != nullptr, "no " + what);
    return *b;
}

// ---- starting operations ----

const fileem::bdd::Step long_copy("a long-running copy", [](World& w, const StepArgs&) {
    const auto h = blocked_copy(w, "run" + std::to_string(++state(w).counter), true);
    expect(wait_row(w, h), "no progress row appeared");
});

const fileem::bdd::Step long_copy_into("a long-running copy into {string}", [](World& w, const StepArgs& a) {
    const auto h = blocked_copy(w, "busy", true, w.path(a.str(0)));
    expect(w.app().wait_until([&] { return w.app().main_window().operations().running_count() > 0; }),
           "the copy is not running");
    static_cast<void>(h);
});

const fileem::bdd::Step two_long_copies("two long-running copies", [](World& w, const StepArgs&) {
    const auto first = blocked_copy(w, "run" + std::to_string(++state(w).counter), true);
    const auto second = blocked_copy(w, "run" + std::to_string(++state(w).counter), true);
    expect(wait_row(w, first) && wait_row(w, second), "no progress rows appeared");
});

// "first.txt" is one file (the title names it), "quit1" has a second file after the conflicting one.
const fileem::bdd::Step two_named("two long-running copies {string} and {string}", [](World& w, const StepArgs& a) {
    std::vector<fileem::ops::Handle> started;
    for (int i = 0; i < 2; ++i) {
        std::string name = a.str(i);
        const bool single = name.size() > 4 && name.compare(name.size() - 4, 4, ".txt") == 0;
        if (single) {
            name.resize(name.size() - 4);
        }
        started.push_back(blocked_copy(w, name, !single));
    }
    for (const auto& h : started) {
        expect(wait_row(w, h), "no progress row appeared");
    }
});

const fileem::bdd::Step step_left("a long-running copy with a step left", [](World& w, const StepArgs&) {
    expect(wait_row(w, blocked_copy(w, "paused", true)), "no progress row appeared");
});

const fileem::bdd::Step paused_copy("a long-running copy that I paused", [](World& w, const StepArgs&) {
    const auto h = blocked_copy(w, "pausedcancel", true);
    expect(wait_row(w, h), "no progress row appeared");
    Driver& d = w.app();
    button(window_of(w).pause_button(row_of(w, h)), "Pause button").click();
    expect(d.wait_until([&] { return h.is_paused(); }), "the operation did not pause");
    state(w).hold->release();  // the conflict is answered; the paused operation must now wait
    expect(d.wait_until([&] { return h.is_waiting_while_paused(); }), "the operation never waited while paused");
});

// A real conflict, asked in the row: the source "a.txt" exists in the target with `existing`.
const fileem::bdd::Step asking_copy("a copy that asks about {string} which exists with {string}",
                                    [](World& w, const StepArgs& a) {
                                        ProgressState& s = state(w);
                                        const std::string name = a.str(0);
                                        write_file(w.path("ask-src") / name, "new");
                                        write_file(w.path("ask-dst") / name, a.str(1));
                                        s.ops.push_back(w.app().main_window().run_operation(
                                            fileem::ops::Kind::Copy, {w.path("ask-src") / name}, w.path("ask-dst")));
                                        s.targets.push_back(w.path("ask-dst"));
                                        const auto h = s.ops.back();
                                        fileem::bdd::ops_state(w).handle = h;
                                        expect(w.app().wait_until([&] {
                                            ProgressWindow* pw = ui_of(w).progress_window();
                                            const int id = ui_of(w).row_id(h);
                                            return pw != nullptr && id != 0 && pw->is_asking(id);
                                        }),
                                               "the operation never asked");
                                    });

const fileem::bdd::Step two_conflicts("two copies that both conflict with an existing file",
                                      [](World& w, const StepArgs&) {
                                          ProgressState& s = state(w);
                                          write_file(w.path("q1from/a.txt"), "a.txt");
                                          write_file(w.path("q1to/a.txt"), "old");
                                          write_file(w.path("q2from/b.txt"), "b.txt");
                                          write_file(w.path("q2to/b.txt"), "old");
                                          s.targets = {w.path("q1to"), w.path("q2to")};
                                      });

const fileem::bdd::Step both_started("both are started", [](World& w, const StepArgs&) {
    ProgressState& s = state(w);
    auto& mw = w.app().main_window();
    s.ops.push_back(mw.run_operation(fileem::ops::Kind::Copy, {w.path("q1from/a.txt")}, w.path("q1to")));
    s.ops.push_back(mw.run_operation(fileem::ops::Kind::Copy, {w.path("q2from/b.txt")}, w.path("q2to")));
});

// ---- looking at the window ----

const fileem::bdd::Step both_questions("the progress window shows both questions", [](World& w, const StepArgs&) {
    ProgressState& s = state(w);
    expect(s.ops.size() == 2, "two operations were not started");
    expect(w.app().wait_until([&] {
        ProgressWindow* pw = ui_of(w).progress_window();
        return pw != nullptr && pw->is_asking(ui_of(w).row_id(s.ops[0])) && pw->is_asking(ui_of(w).row_id(s.ops[1]));
    }),
           "not both operations ask");
});

const fileem::bdd::Step no_modal("no modal dialog is open", [](World&, const StepArgs&) {
    expect(QApplication::activeModalWidget() == nullptr, "a modal window is open");
    for (QWidget* top : QApplication::topLevelWidgets()) {
        expect(!(top->isVisible() && top->objectName() == "dialog"), "a dialog is open");
    }
});

const fileem::bdd::Step press_in_main("I press {string} in the main window", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    // the progress window may hold the focus: a user clicks into the main window first
    d.main_window().activateWindow();
    d.wait_until([&] { return d.main_window().isActiveWindow(); }, 2s);
    d.press(a.str(0));  // not wait_idle: operations may be held
});

// The operation a user started (F5, paste ...) asks in its row; the answer is the row's button.
const fileem::bdd::Step answer_row("I answer the conflict in the progress row with {string}", [](World& w,
                                                                                                 const StepArgs& a) {
    Driver& d = w.app();
    fileem::ops::Handle asking;
    int id = 0;
    expect(d.wait_until([&] {
        for (const auto& h : ui_of(w).running()) {
            const int row = ui_of(w).row_id(h);
            ProgressWindow* pw = ui_of(w).progress_window();
            if (pw != nullptr && row != 0 && pw->is_asking(row)) {
                asking = h;
                id = row;
                return true;
            }
        }
        return false;
    }),
           "no operation asks");
    button(window_of(w).conflict_button(id, fileem::ui::qstr(a.str(0))), "\"" + a.str(0) + "\" button").click();
    expect(d.wait_until([&] { return asking.is_done(); }), "the operation did not finish");
    d.wait_idle();
});

const fileem::bdd::Step answer_nth("I answer the {word} question with {string}", [](World& w, const StepArgs& a) {
    const std::size_t index = a.str(0) == "first" ? 0 : 1;
    ProgressState& s = state(w);
    expect(s.ops.size() > index, "no such operation");
    button(window_of(w).conflict_button(row_of(w, s.ops[index]), fileem::ui::qstr(a.str(1))),
           "\"" + a.str(1) + "\" button")
        .click();
});

const fileem::bdd::Step first_done("the first operation finishes while the second still asks", [](World& w,
                                                                                                  const StepArgs&) {
    ProgressState& s = state(w);
    expect(w.app().wait_until([&] { return s.ops[0].is_done(); }), "the first operation did not finish");
    expect(s.ops[0].state() == fileem::ops::State::Succeeded, "the first failed");
    expect(ui_of(w).row_id(s.ops[1]) != 0 && window_of(w).is_asking(ui_of(w).row_id(s.ops[1])),
           "the second operation does not ask any more");
});

const fileem::bdd::Step second_done("the second operation finishes and its target holds the new content",
                                    [](World& w, const StepArgs&) {
                                        ProgressState& s = state(w);
                                        expect(w.app().wait_until([&] { return s.ops[1].is_done(); }),
                                               "the second operation did not finish");
                                        expect(s.ops[1].state() == fileem::ops::State::Succeeded, "the second failed");
                                        std::ifstream in(w.path("q2to/b.txt"), std::ios::binary);
                                        std::string text((std::istreambuf_iterator<char>(in)), {});
                                        expect(text == "b.txt", "b.txt holds \"" + text + "\"");
                                        std::ifstream first(w.path("q1to/a.txt"), std::ios::binary);
                                        std::string kept((std::istreambuf_iterator<char>(first)), {});
                                        expect(kept == "old", "the skipped a.txt holds \"" + kept + "\"");
                                    });

const fileem::bdd::Step window_closes("the progress window closes", [](World& w, const StepArgs&) {
    expect(window_closed(w), "the progress window is still shown");
});

const fileem::bdd::Step pause_disabled("its Pause button is disabled while it asks", [](World& w, const StepArgs&) {
    const int id = row_of(w, state(w).current());
    expect(!button(window_of(w).pause_button(id), "Pause button").isEnabled(), "the Pause button is enabled");
});

const fileem::bdd::Step click_cancel("I click its Cancel button", [](World& w, const StepArgs&) {
    const int id = row_of(w, state(w).current());
    button(window_of(w).cancel_button(id), "Cancel button").click();
});

const fileem::bdd::Step target_holds("the target {string} contains {string}", [](World& w, const StepArgs& a) {
    const fs::path p = state(w).targets.back() / a.str(0);
    std::ifstream in(p, std::ios::binary);
    expect(static_cast<bool>(in), p.string() + " does not exist");
    std::string text((std::istreambuf_iterator<char>(in)), {});
    expect(text == a.str(1), p.string() + " holds \"" + text + "\"");
});

const fileem::bdd::Step one_window("one progress window lists both, titled {string}, with the app icon",
                                   [](World& w, const StepArgs& a) {
                                       Driver& d = w.app();
                                       expect(d.wait_until([&] {
                                           ProgressWindow* pw = ui_of(w).progress_window();
                                           return pw != nullptr && pw->row_ids().size() == 2;
                                       }),
                                              "the window does not list two rows");
                                       ProgressWindow& pw = window_of(w);
                                       ProgressState& s = state(w);
                                       expect(
                                           pw.row_ids() == std::vector<int>({row_of(w, s.ops[0]), row_of(w, s.ops[1])}),
                                           "the rows are not the two operations in order");
                                       int windows = 0;
                                       for (QWidget* top : QApplication::topLevelWidgets()) {
                                           windows += top->objectName() == "progress-window" ? 1 : 0;
                                       }
                                       expect(windows == 1, "one shared window, not " + std::to_string(windows));
                                       expect(fileem::ui::utf8(pw.windowTitle()) == a.str(0),
                                              "the title is \"" + fileem::ui::utf8(pw.windowTitle()) + "\"");
                                       // the app icon is the main window's (M15 gives both the real one)
                                       expect(pw.windowIcon().cacheKey() == d.main_window().windowIcon().cacheKey(),
                                              "the window has another icon than the app");
                                   });

const fileem::bdd::Step cancel_first("I cancel the first", [](World& w, const StepArgs&) {
    ProgressState& s = state(w);
    button(window_of(w).cancel_button(row_of(w, s.ops[0])), "Cancel button").click();
    expect(w.app().wait_until([&] { return s.ops[0].is_cancelled() && ui_of(w).row_id(s.ops[0]) == 0; }),
           "the first operation was not cancelled and removed");
});

const fileem::bdd::Step second_runs("the second keeps running", [](World& w, const StepArgs&) {
    ProgressState& s = state(w);
    w.app().wait_until([&] { return false; }, 100ms);  // a moment for a wrong cancel to show
    expect(!s.ops[1].is_done(), "the second operation ended");
    expect(ui_of(w).progress_visible(), "the window closed");
});

// The Java title is `Copying "second.txt" to <target>`: the scenario's text is its start.
// a raw pattern: the text holds escaped quotes (\") that {string} can't take
const fileem::bdd::Step window_titled("^the window is titled \"(.*)\"$", [](World& w, const StepArgs& a) {
    std::string want = a.str(0);
    for (std::size_t at = want.find("\\\""); at != std::string::npos; at = want.find("\\\"", at)) {
        want.erase(at, 1);
    }
    const std::string ellipsis = "\xE2\x80\xA6";
    if (want.size() >= ellipsis.size() && want.compare(want.size() - ellipsis.size(), ellipsis.size(), ellipsis) == 0) {
        want.resize(want.size() - ellipsis.size());
    }
    const std::string title = fileem::ui::utf8(window_of(w).windowTitle());
    expect(title.rfind(want, 0) == 0, "the title is \"" + title + "\"");
});

// ---- Pause and resume ----

const fileem::bdd::Step row_button("its row's button says {string}", [](World& w, const StepArgs& a) {
    const int id = row_of(w, state(w).current());
    expect(fileem::ui::utf8(button(window_of(w).pause_button(id), "Pause button").text()) == a.str(0),
           "the button says \"" + fileem::ui::utf8(window_of(w).pause_button(id)->text()) + "\"");
});

const fileem::bdd::Step click_pause_resume("I click {string}", [](World& w, const StepArgs& a) {
    if (click_in_view(w, a.str(0))) {  // an item of the shown view or a size button, not this row's button
        return;
    }
    const int id = row_of(w, state(w).current());
    QPushButton& b = button(window_of(w).pause_button(id), "Pause button");
    expect(fileem::ui::utf8(b.text()) == a.str(0), "the button says \"" + fileem::ui::utf8(b.text()) + "\"");
    b.click();
});

const fileem::bdd::Step paused_resume("the operation is paused and the button says {string}", [](World& w,
                                                                                                 const StepArgs& a) {
    const auto h = state(w).current();
    const int id = row_of(w, h);
    expect(w.app().wait_until(
               [&] { return h.is_paused() && fileem::ui::utf8(window_of(w).pause_button(id)->text()) == a.str(0); }),
           "the operation is not paused or the button is wrong");
});

const fileem::bdd::Step waits_at_next("it waits at the next step without finishing", [](World& w, const StepArgs&) {
    const auto h = state(w).current();
    state(w).hold->release();  // the conflict is answered; the paused operation must now wait
    expect(w.app().wait_until([&] { return h.is_waiting_while_paused(); }), "it never waited while paused");
    expect(!h.is_done(), "a paused operation does not finish");
});

const fileem::bdd::Step it_finishes("it finishes", [](World& w, const StepArgs&) {
    const auto h = state(w).current();
    expect(w.app().wait_until([&] { return !h.is_paused() && h.state() == fileem::ops::State::Succeeded; }),
           "the operation did not resume and finish");
});

// ---- the fake clock ----

const fileem::bdd::Step stalled("a running copy whose progress has stalled, on a fake clock",
                                [](World& w, const StepArgs&) {
                                    const auto h = blocked_copy(w, "eta", true);
                                    expect(wait_row(w, h), "no progress row appeared");
                                    window_of(w).stop_ticker();  // from here on only the fake clock ticks
                                    state(w).targets.push_back({});
                                });

struct FakeClock {
    std::int64_t now = 100'000'000'000;  // 100 s
};

void pass(World& w, int seconds) {
    auto& clock = w.state<FakeClock>();
    for (int i = 0; i < seconds; ++i) {
        clock.now += 1'000'000'000;
        window_of(w).tick(clock.now);
    }
}

const fileem::bdd::Step seconds_pass("{int} s pass",
                                     [](World& w, const StepArgs& a) { pass(w, static_cast<int>(a.integer(0))); });

const fileem::bdd::Step no_estimate("its detail line shows neither a speed nor a time left", [](World& w,
                                                                                                const StepArgs&) {
    const std::string text = fileem::ui::utf8(window_of(w).detail_text(row_of(w, state(w).current())));
    expect(text.find("left") == std::string::npos && text.find("/s") == std::string::npos,
           "the detail line says \"" + text + "\"");
});

const fileem::bdd::Step pause_it("I pause it", [](World& w, const StepArgs&) {
    state(w).current().pause();
    pass(w, 15);
});

const fileem::bdd::Step paused_line("its detail line starts with {string} and has no time left", [](World& w,
                                                                                                    const StepArgs& a) {
    const std::string text = fileem::ui::utf8(window_of(w).detail_text(row_of(w, state(w).current())));
    expect(text.rfind(a.str(0), 0) == 0 && text.find("left") == std::string::npos,
           "the detail line says \"" + text + "\"");
});

// ---- Escape and closing ----

const fileem::bdd::Step press_escape("I press {string} in the progress window",
                                     [](World& w, const StepArgs& a) { w.app().press_in(window_of(w), a.str(0)); });

const fileem::bdd::Step close_window("I close the progress window",
                                     [](World& w, const StepArgs&) { window_of(w).close(); });

const fileem::bdd::Step both_cancelled("both are cancelled", [](World& w, const StepArgs&) {
    ProgressState& s = state(w);
    const std::size_t n = s.ops.size();
    expect(n >= 2, "fewer than two operations");
    for (std::size_t i = n - 2; i < n; ++i) {
        const auto h = s.ops[i];
        expect(w.app().wait_until([&] { return h.is_done(); }), "an operation did not stop");
        expect(h.state() == fileem::ops::State::Cancelled, "an operation did not end cancelled");
    }
    expect(window_closed(w), "the progress window is still shown");
});

// ---- quitting ----

const fileem::bdd::Step cancel_all("all operations are cancelled and waited for, up to {int} s", [](World& w,
                                                                                                    const StepArgs& a) {
    expect(ui_of(w).cancel_all_and_wait(std::chrono::seconds(a.integer(0))), "the operations did not stop in time");
});

const fileem::bdd::Step report_stopped("both report stopped", [](World& w, const StepArgs&) {
    for (const auto& h : state(w).ops) {
        expect(h.await_stopped(0ms), "an operation has not stopped");
    }
});

const fileem::bdd::Step never_copied("the second file of {string} was never copied", [](World& w, const StepArgs& a) {
    expect(!fs::exists(w.path(a.str(0) + "-dst/" + a.str(0) + "-2.txt")), "the second file was copied");
});

const fileem::bdd::Step close_main("I close the main window", [](World& w, const StepArgs&) {
    w.app().main_window().close();
    w.app().wait_until([] { return false; }, 50ms);
});

const fileem::bdd::Step quit_dialog("a dialog asks whether to stop the running operations", [](World& w,
                                                                                               const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return d.dialog() != nullptr; }), "no dialog opened");
    const std::string text = d.dialog_text();
    expect(text.find("still running") != std::string::npos && text.find("Stop") != std::string::npos,
           "the dialog says \"" + text + "\"");
});

const fileem::bdd::Step stays_open("the main window stays open and the copy keeps running",
                                   [](World& w, const StepArgs&) {
                                       Driver& d = w.app();
                                       d.wait_until([&] { return false; }, 100ms);
                                       expect(d.main_window_visible(), "the main window closed");
                                       expect(!state(w).current().is_done(), "the copy ended");
                                   });

// ---- both sides refresh after our own operations ----

const fileem::bdd::Step copy_into("a copy into {string} finishes", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    // the watcher must not be the one that shows the file: it is switched off
    d.main_window().services().watching = false;
    for (fileem::ui::ExplorerSide* side : {&d.main_window().left(), &d.main_window().right()}) {
        for (fileem::ui::FileTab* t : side->tabs()) {
            t->stop_watching();
        }
    }
    write_file(w.path("copy-source/copied.txt"), "x");
    d.main_window().run_operation(fileem::ops::Kind::Copy, {w.path("copy-source/copied.txt")}, w.path(a.str(0)));
    d.wait_operations();
});

const fileem::bdd::Step both_show("both lists show the copied file without waiting for the watcher",
                                  [](World& w, const StepArgs&) {
                                      Driver& d = w.app();
                                      for (fileem::ui::ExplorerSide* side :
                                           {&d.main_window().left(), &d.main_window().right()}) {
                                          const auto has = [&] {
                                              const auto names = side->active_tab()->shown_names();
                                              return std::find(names.begin(), names.end(), "copied.txt") != names.end();
                                          };
                                          expect(d.wait_until(has), "a list does not show the copied file");
                                      }
                                  });

// ---- SIGTERM (Java's shutdown hooks) ----

struct TerminationState {
    std::unique_ptr<fileem::ui::TerminationHandler> handler;
    fs::path moved;  // where the tab was taken before the signal: the session has to say so
    fs::path dst;
    std::chrono::steady_clock::time_point signalled;
};

const fileem::bdd::Step with_copy("fileEm with a long-running copy", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    const auto h = blocked_copy(w, "term", true);
    expect(wait_row(w, h), "no progress row appeared");
    auto& t = w.state<TerminationState>();
    t.dst = w.path("term-dst");
    t.handler = std::make_unique<fileem::ui::TerminationHandler>(d.main_window());
    // from here on only the signal can save the session: not the 2 s autosave
    d.main_window().autosave().stop();
    t.moved = w.path("moved");
    fs::create_directories(t.moved);
    d.tab().navigate_to(t.moved);
    expect(d.wait_until([&] { return d.tab().current_dir() == t.moved && !d.tab().navigating(); }),
           "the tab did not open the other folder");
});

const fileem::bdd::Step gets_sigterm("the process gets SIGTERM", [](World& w, const StepArgs&) {
#ifdef _WIN32
    (void)w;
    throw fileem::bdd::SkipScenario{"signals are POSIX"};
#else
    w.state<TerminationState>().signalled = std::chrono::steady_clock::now();
    ::kill(::getpid(), SIGTERM);
#endif
});

const fileem::bdd::Step saved_and_exits(
    "the session is saved, the copy is cancelled and cleaned up within 3 s, and fileEm exits",
    [](World& w, const StepArgs&) {
        Driver& d = w.app();
        auto& t = w.state<TerminationState>();
        const auto h = state(w).current();
        expect(d.wait_until([&] { return h.is_done() && !d.main_window_visible(); }, 5s),
               "the copy or the window is still there");
        expect(std::chrono::steady_clock::now() - t.signalled < 3s, "it took longer than 3 s");
        expect(h.state() == fileem::ops::State::Cancelled, "the copy was not cancelled");
        for (const auto& e : fs::directory_iterator(t.dst)) {
            expect(e.path().filename().string().rfind(".fileem-", 0) != 0, "a temp file is left: " + e.path().string());
        }
        const auto fresh = fileem::Session::load(w.config_dir() / "session.properties");
        expect(fresh->get("left.tab.0") == fileem::fs_util::to_utf8(t.moved), "the session lacks the last folder");
        for (QWidget* top : QApplication::topLevelWidgets()) {
            expect(!(top->isVisible() && top->testAttribute(Qt::WA_QuitOnClose)), "a window keeps the app running");
        }
        expect(!d.main_window().operations_abandoned(), "the copy was left behind");
    });

}  // namespace
