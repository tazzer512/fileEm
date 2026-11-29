// Steps of spec/features/platform/folder_watching.feature (DirWatcherTest and the new scenarios).
// Real OS watches on temp folders; the "dropped events" scenario uses the watcher's own entry point.
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

#include "core/dispatcher.h"
#include "core/jobs.h"
#include "platform/dir_watcher.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::platform::DirWatcher;
using fileem::platform::WatchHandle;
using namespace std::chrono_literals;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Watched {
    WatchHandle handle;
    std::atomic<int> changes{0};
};

struct State {
    fileem::QueueDispatcher ui;
    fileem::Jobs jobs{ui};
    DirWatcher watcher{jobs, ui};                             // the app's own 400 ms debounce
    std::map<std::string, std::unique_ptr<Watched>> watches;  // by the name the scenario uses
    int snapshot = 0;
    std::string last;
    fs::path link_target;
    std::error_code rename_error;

    // The watches go before the watcher and the jobs.
    ~State() { watches.clear(); }

    Watched& watch(World& w, const std::string& name, const std::string& key) {
        auto entry = std::make_unique<Watched>();
        Watched* raw = entry.get();
        entry->handle = watcher.watch(w.path(name), [raw] { ++raw->changes; });
        expect(entry->handle.active(), "the folder could not be watched: " + name);
        last = key;
        return *(watches[key] = std::move(entry));
    }

    void pump(std::chrono::milliseconds ms) {
        ui.run_until([] { return false; }, ms);
    }
};

State& st(World& w) {
    return w.state<State>();
}

void write(const fs::path& p, const std::string& content = "x") {
    std::ofstream(p, std::ios::binary) << content;
}

const fileem::bdd::Step s_watch("I watch the folder {string}", [](World& w, const StepArgs& a) {
    fs::create_directories(w.path(a.str(0)));
    st(w).watch(w, a.str(0), a.str(0));
});

const fileem::bdd::Step s_created("a file {string} is created",
                                  [](World& w, const StepArgs& a) { write(w.path(a.str(0))); });

const fileem::bdd::Step s_reported("a change of {string} is reported within {int} s", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    auto& watched = *s.watches.at(a.str(0));
    expect(s.ui.run_until([&] { return watched.changes > 0; }, std::chrono::seconds(a.integer(1))),
           "no change was reported");
});

const fileem::bdd::Step s_close_create("I close the watch and create {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    auto& watched = *s.watches.at(s.last);
    s.pump(800ms);  // a report already on its way arrives first, as the Java test lets it
    watched.handle.close();
    s.snapshot = watched.changes;
    write(w.path(a.str(0)));
});

const fileem::bdd::Step s_no_further("no further change is reported", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.pump(1500ms);
    expect(s.watches.at(s.last)->changes == s.snapshot, "a change was reported after the watch was closed");
});

const fileem::bdd::Step s_recreated("{string} is deleted and created again", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    const fs::path dir = w.path(a.str(0));
    s.pump(100ms);
    fs::remove_all(dir);
    fs::create_directory(dir);  // no waiting for the watcher to notice
    // what the app does after the folder's listing reloads: watch the folder again
    s.watch(w, a.str(0), "new folder");
});

const fileem::bdd::Step s_new_folder("a change of {string} is reported for the new folder", [](World& w,
                                                                                               const StepArgs&) {
    auto& s = st(w);
    auto& watched = *s.watches.at("new folder");
    expect(s.ui.run_until([&] { return watched.changes > 0; }, 15s), "the new folder was not watched");
});

const fileem::bdd::Step s_watch_both("I watch {string} and {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    fs::create_directories(w.path(a.str(1)));  // the link's target (the link may have been made before it existed)
#ifdef _WIN32
    // made before its target existed, the link is a file link, which Windows won't open as a folder: make it again
    const fs::path link = w.path(a.str(0));
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(link, ec)) && !fs::is_directory(link, ec)) {
        const fs::path target = fs::read_symlink(link, ec);
        fs::remove(link, ec);
        fs::create_directory_symlink(target, link, ec);
    }
#endif
    s.watch(w, a.str(0), "via " + a.str(0));
    s.watch(w, a.str(1), "direct " + a.str(1));
});

const fileem::bdd::Step s_both_report("both watches report a change", [](World& w, const StepArgs&) {
    auto& s = st(w);
    expect(s.ui.run_until([&] { return s.watches.at("via l")->changes > 0 && s.watches.at("direct w")->changes > 0; },
                          15s),
           "not both watches reported");
});

const fileem::bdd::Step s_close_link("I close the watch through {string} and create {string}",
                                     [](World& w, const StepArgs& a) {
                                         auto& s = st(w);
                                         s.pump(800ms);
                                         s.watches.at("via " + a.str(0))->handle.close();
                                         s.snapshot = s.watches.at("direct w")->changes;
                                         write(w.path(a.str(1)));
                                     });

const fileem::bdd::Step s_direct("the direct watch still reports a change", [](World& w, const StepArgs&) {
    auto& s = st(w);
    expect(s.ui.run_until([&] { return s.watches.at("direct w")->changes > s.snapshot; }, 15s),
           "the direct watch went quiet when the link's watch closed");
});

const fileem::bdd::Step s_burst("{int} files are written into {string} quickly", [](World& w, const StepArgs& a) {
    for (long i = 0; i < a.integer(0); ++i) {
        write(w.path(a.str(1) + "/f" + std::to_string(i)));
    }
});

const fileem::bdd::Step s_at_most("at most {int} changes are reported", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    auto& watched = *s.watches.at(s.last);
    expect(s.ui.run_until([&] { return watched.changes > 0; }, 15s), "no change at all");
    s.pump(1200ms);
    expect(watched.changes <= a.integer(0), std::to_string(watched.changes.load()) + " changes for the burst");
});

const fileem::bdd::Step s_holding("I watch the folder {string} holding {string}", [](World& w, const StepArgs& a) {
    fs::create_directories(w.path(a.str(0)));
    write(w.path(a.str(0) + "/" + a.str(1)), "content");
    auto& s = st(w);
    s.watch(w, a.str(0), a.str(0));
    s.pump(100ms);
});

const fileem::bdd::Step s_read("{string} is opened and read", [](World& w, const StepArgs& a) {
    std::ifstream in(w.path(a.str(0)), std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    expect(!content.empty(), "nothing to read");
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(w.path(a.str(0)).parent_path(), ec)) {  // a listing reads too
        (void)e;
    }
});

const fileem::bdd::Step s_none_reported("no change is reported", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.pump(1500ms);
    for (const auto& [name, watched] : s.watches) {
        expect(watched->changes == 0, "a read counted as a change of " + name);
    }
});

const fileem::bdd::Step s_two("I watch the folders {string} and {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    for (const auto& name : {a.str(0), a.str(1)}) {
        fs::create_directories(w.path(name));
        s.watch(w, name, name);
    }
});

const fileem::bdd::Step s_dropped("the OS reports that events were dropped",
                                  [](World& w, const StepArgs&) { st(w).watcher.report_dropped_events(); });

const fileem::bdd::Step s_both_changed("both {string} and {string} are reported as changed", [](World& w,
                                                                                                const StepArgs& a) {
    auto& s = st(w);
    expect(
        s.ui.run_until([&] { return s.watches.at(a.str(0))->changes > 0 && s.watches.at(a.str(1))->changes > 0; }, 15s),
        "not both folders were reported");
});

const fileem::bdd::Step s_rename("I rename {string} to {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    fs::rename(w.path(a.str(0)), w.path(a.str(1)), s.rename_error);
});

const fileem::bdd::Step s_rename_ok("the rename succeeds", [](World& w, const StepArgs&) {
    expect(!st(w).rename_error, "the rename failed: " + st(w).rename_error.message());
});

}  // namespace
