// Steps of spec/features/core/bookmarks_and_history.feature (BookmarksTest, SearchHistoryTest).
#include <filesystem>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "core/fs_util.h"
#include "driver.h"
#include "ui/main_window.h"
#include "session_state.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
using fileem::Bookmarks;
using fileem::Session;
using fileem::bdd::SessionWorld;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

SessionWorld& sw(World& w) {
    return w.state<SessionWorld>();
}

std::string join(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& p : parts) {
        out += out.empty() ? "" : ", ";
        out += p;
    }
    return out;
}

std::vector<std::string> split(const std::string& list) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= list.size()) {
        const auto comma = list.find(", ", start);
        parts.push_back(list.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 2;
    }
    return parts;
}

std::string bookmark_names(World& w) {
    std::vector<std::string> names;
    // the app's own list once it runs (ui/bookmarks_and_eject.feature), else the feature's own session
    const Bookmarks& bookmarks = w.app_running() ? w.app().main_window().bookmarks() : sw(w).get_bookmarks(w);
    for (const auto& b : bookmarks.items()) {
        names.push_back(b.name);
    }
    return join(names);
}

// --- bookmarks ---

const fileem::bdd::Step bookmark_one("I bookmark {string}", [](World& w, const StepArgs& a) {
    expect(sw(w).get_bookmarks(w).add(w.path(a.str(0))), a.str(0) + " was refused");
});

const fileem::bdd::Step names_are("the bookmarks are {string}", [](World& w, const StepArgs& a) {
    const std::string got = bookmark_names(w);
    expect(got == a.str(0), "the bookmarks are \"" + got + "\"");
});

const fileem::bdd::Step refused_again("bookmarking {string} again is refused", [](World& w, const StepArgs& a) {
    expect(!sw(w).get_bookmarks(w).add(w.path(a.str(0))), "the same folder was bookmarked twice");
});

const fileem::bdd::Step refused_same("bookmarking {string} is refused as the same folder", [](World& w,
                                                                                              const StepArgs& a) {
    expect(!sw(w).get_bookmarks(w).add(w.path(a.str(0))), "another spelling of the same folder was accepted");
});

const fileem::bdd::Step counts_as("{string} counts as bookmarked", [](World& w, const StepArgs& a) {
    expect(sw(w).get_bookmarks(w).contains(w.path(a.str(0))), a.str(0) + " is not bookmarked");
});

const fileem::bdd::Step given_plain("the bookmarks {string}", [](World& w, const StepArgs& a) {
    Bookmarks& b = sw(w).get_bookmarks(w);
    for (const auto& name : split(a.str(0))) {
        b.add(w.path(name));
    }
});

const fileem::bdd::Step given_named_second("the bookmarks {string} named {string} and {string}",
                                           [](World& w, const StepArgs& a) {
                                               Bookmarks& b = sw(w).get_bookmarks(w);
                                               b.add(w.path(a.str(0)), a.str(1));
                                               b.add(w.path(a.str(2)));
                                           });

const fileem::bdd::Step given_named_middle("the bookmarks {string}, {string} named {string} and {string}",
                                           [](World& w, const StepArgs& a) {
                                               Bookmarks& b = sw(w).get_bookmarks(w);
                                               b.add(w.path(a.str(0)));
                                               b.add(w.path(a.str(1)), a.str(2));
                                               b.add(w.path(a.str(3)));
                                           });

const fileem::bdd::Step rename_it("I rename the bookmark {string} to {string}", [](World& w, const StepArgs& a) {
    sw(w).get_bookmarks(w).rename(w.path(a.str(0)), a.str(1));
});

const fileem::bdd::Step named("the bookmark of {string} is named {string}", [](World& w, const StepArgs& a) {
    const auto found = sw(w).get_bookmarks(w).find(w.path(a.str(0)));
    expect(found.has_value(), a.str(0) + " is not bookmarked");
    expect(found->name == a.str(1), "it is named \"" + found->name + "\"");
});

const fileem::bdd::Step move_down("I move {string} down by {int}", [](World& w, const StepArgs& a) {
    sw(w).get_bookmarks(w).move(w.path(a.str(0)), static_cast<int>(a.integer(1)));
});

const fileem::bdd::Step move_up("I move {string} up by {int}", [](World& w, const StepArgs& a) {
    sw(w).get_bookmarks(w).move(w.path(a.str(0)), -static_cast<int>(a.integer(1)));
});

const fileem::bdd::Step remove_one("I remove {string}", [](World& w, const StepArgs& a) {
    sw(w).get_bookmarks(w).remove(w.path(a.str(0)));
});

const fileem::bdd::Step written_without_save("the session file was written without an explicit save",
                                             [](World& w, const StepArgs&) {
                                                 sw(w).get_bookmarks(w).wait_for_save();  // written in the background
                                                 expect(fs::is_regular_file(sw(w).session_file(w)),
                                                        "no session file after changing the bookmarks");
                                             });

const fileem::bdd::Step move_up_and_load("I move {string} up by {int} and load the bookmarks from the file",
                                         [](World& w, const StepArgs& a) {
                                             SessionWorld& s = sw(w);
                                             s.get_bookmarks(w).move(w.path(a.str(0)), -static_cast<int>(a.integer(1)));
                                             s.get_bookmarks(w).wait_for_save();  // written in the background
                                             s.reload(w);
                                         });

const fileem::bdd::Step remove_and_load("I remove {string} and load the bookmarks from the file",
                                        [](World& w, const StepArgs& a) {
                                            SessionWorld& s = sw(w);
                                            s.get_bookmarks(w).remove(w.path(a.str(0)));
                                            s.get_bookmarks(w).wait_for_save();
                                            s.reload(w);
                                        });

// The feature says "without a path, with an empty path and one valid"; the entries of the Java
// test (a duplicate of the valid one, a path text Java's Path.of rejects) come along.
const fileem::bdd::Step broken_entries(
    "a session with bookmark entries without a path, with an empty path and one valid {string}",
    [](World& w, const StepArgs& a) {
        Session& s = sw(w).get_session(w);
        const std::string ok = fileem::fs_util::to_utf8(w.path(a.str(0)));
        s.put_int("bookmarks.count", 6);
        s.put("bookmarks.0.name", "no path");
        s.put("bookmarks.1.path", "");
        s.put("bookmarks.2.path", ok);
        s.put("bookmarks.3.path", ok);  // duplicate
        s.put("bookmarks.4.path", "   ");
        s.put("bookmarks.5.path", std::string("\0invalid", 8));
    });

const fileem::bdd::Step read_only("the bookmark list handed out cannot be modified", [](World& w, const StepArgs&) {
    Bookmarks& b = sw(w).get_bookmarks(w);
    static_assert(std::is_const_v<std::remove_reference_t<decltype(b.items())>>, "items() must be read-only");
    (void)b;  // used only in decltype, which MSVC (C4189) does not count
});

const fileem::bdd::Step folder_renamed("the folder {string} is renamed to {string}", [](World& w, const StepArgs& a) {
    sw(w).get_bookmarks(w).relocate(w.path(a.str(0)), w.path(a.str(1)));
});

const fileem::bdd::Step points_at("the bookmark {string} points at {string}", [](World& w, const StepArgs& a) {
    for (const auto& b : sw(w).get_bookmarks(w).items()) {
        if (b.name == a.str(0)) {
            expect(b.path == Bookmarks::normalize(w.path(a.str(1))), "it points at " + b.path.string());
            return;
        }
    }
    throw std::runtime_error("no bookmark named \"" + a.str(0) + "\"");
});

const fileem::bdd::Step no_longer("{string} is no longer bookmarked", [](World& w, const StepArgs& a) {
    expect(!sw(w).get_bookmarks(w).contains(w.path(a.str(0))), a.str(0) + " is still bookmarked");
});

// --- search history ---

const fileem::bdd::Step search_three("I search for {string}, then {string}, then {string}",
                                     [](World& w, const StepArgs& a) {
                                         auto& h = sw(w).get_history(w);
                                         h.add(a.str(0));
                                         h.add(a.str(1));
                                         h.add(a.str(2));
                                     });

const fileem::bdd::Step search_two("I search for {string} then {string}", [](World& w, const StepArgs& a) {
    auto& h = sw(w).get_history(w);
    h.add(a.str(0));
    h.add(a.str(1));
});

const fileem::bdd::Step search_many("I search for {int} different patterns", [](World& w, const StepArgs& a) {
    auto& h = sw(w).get_history(w);
    for (long i = 1; i <= a.integer(0); ++i) {
        h.add("p" + std::to_string(i));
    }
});

const fileem::bdd::Step history_is("the history is {string}", [](World& w, const StepArgs& a) {
    const std::string got = join(sw(w).get_history(w).items());
    expect(got == a.str(0), "the history is \"" + got + "\"");
});

const fileem::bdd::Step blank_ignored("blank patterns are not added", [](World& w, const StepArgs&) {
    auto& h = sw(w).get_history(w);
    const auto before = h.items();
    h.add("");
    h.add("   ");
    expect(h.items() == before, "a blank pattern was added");
});

const fileem::bdd::Step last_fifteen("the history holds the last 15, newest first", [](World& w, const StepArgs&) {
    std::vector<std::string> expected;
    for (int i = 20; i >= 6; --i) {
        expected.push_back("p" + std::to_string(i));
    }
    const std::string got = join(sw(w).get_history(w).items());
    expect(got == join(expected), "the history is \"" + got + "\"");
});

const fileem::bdd::Step reloaded("the history is loaded again from the session", [](World& w, const StepArgs&) {
    SessionWorld& s = sw(w);
    s.get_session(w).save();
    s.reload(w);  // a restart: new session from the file, new history over it
});

}  // namespace
