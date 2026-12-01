// Steps of spec/features/core/session.feature (port of SessionTest). The state lives in
// session_state.h; bookmarks_history_steps.cpp shares it.
#include <QString>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#include <stdlib.h>
#endif
#include <optional>
#include <string>
#include <vector>

#include "core/os.h"
#include "core/chars.h"
#include "driver.h"
#include "session_state.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
using fileem::Session;
using fileem::bdd::SessionWorld;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using namespace std::chrono_literals;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

SessionWorld& sw(World& w) {
    return w.state<SessionWorld>();
}

// Locale independent (Qt sets the user's locale, where "0.25" would read as 0).
double number(const std::string& text) {
    double value = 0;
    const auto result = fileem::chars::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size()) {
        throw std::runtime_error("not a number: " + text);
    }
    return value;
}

bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

void write_bytes(const fs::path& p, const std::string& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}

bool flag(const std::string& word) {
    expect(word == "true" || word == "false", "expected true or false, got " + word);
    return word == "true";
}

const fileem::bdd::Step missing_file("a session file {string} that does not exist yet",
                                     [](World& w, const StepArgs& a) {
                                         SessionWorld& s = sw(w);
                                         s.file = w.path(a.str(0));
                                         s.session = Session::load(s.file);
                                     });

const fileem::bdd::Step put_all("I put text {string}, int {int}, double {float} and bool {word} and save",
                                [](World& w, const StepArgs& a) {
                                    Session& s = sw(w).get_session(w);
                                    s.put("text", a.str(0));
                                    s.put_int("int", a.integer(1));
                                    s.put_double("double", number(a.str(2)));
                                    s.put_bool("bool", flag(a.str(3)));
                                    s.save();
                                });

const fileem::bdd::Step file_exists_with_parents("the file exists, its missing parent folders created",
                                                 [](World& w, const StepArgs&) {
                                                     SessionWorld& s = sw(w);
                                                     expect(fs::is_regular_file(s.session_file(w)),
                                                            "no session file at " + s.session_file(w).string());
                                                 });

const fileem::bdd::Step loading_gives_all(
    "loading it gives text {string}, int {int}, double {float} and bool {word}", [](World& w, const StepArgs& a) {
        SessionWorld& s = sw(w);
        s.wait_pending();
        auto loaded = Session::load(s.session_file(w));
        expect(loaded->get("text") == a.str(0), "text is " + loaded->get("text", "<missing>"));
        expect(loaded->get_int("int", -1) == a.integer(1), "int differs");
        expect(near(loaded->get_double("double", -1), number(a.str(2))), "double differs");
        expect(loaded->get_bool("bool", !flag(a.str(3))) == flag(a.str(3)), "bool differs");
    });

const fileem::bdd::Step session_with_one("a session with {string} = {string}", [](World& w, const StepArgs& a) {
    sw(w).get_session(w).put(a.str(0), a.str(1));
});

const fileem::bdd::Step int_default("int {string} with default {int} is {int}", [](World& w, const StepArgs& a) {
    const int got = sw(w).get_session(w).get_int(a.str(0), static_cast<int>(a.integer(1)));
    expect(got == a.integer(2), "got " + std::to_string(got));
});

const fileem::bdd::Step double_default("double {string} with default {float} is {float}", [](World& w,
                                                                                             const StepArgs& a) {
    const double got = sw(w).get_session(w).get_double(a.str(0), number(a.str(1)));
    expect(near(got, number(a.str(2))), "got " + std::to_string(got));
});

const fileem::bdd::Step bool_default("bool {string} with default {word} is {word}", [](World& w, const StepArgs& a) {
    const bool got = sw(w).get_session(w).get_bool(a.str(0), flag(a.str(1)));
    expect(got == flag(a.str(2)), std::string("got ") + (got ? "true" : "false"));
});

const fileem::bdd::Step text_missing("text {string} with no default is missing", [](World& w, const StepArgs& a) {
    expect(!sw(w).get_session(w).get(a.str(0)).has_value(), a.str(0) + " has a value");
});

const fileem::bdd::Step text_default("text {string} with default {string} is {string}",
                                     [](World& w, const StepArgs& a) {
                                         const std::string got = sw(w).get_session(w).get(a.str(0), a.str(1));
                                         expect(got == a.str(2), "got \"" + got + "\"");
                                     });

const fileem::bdd::Step prefix_keys("a session with {string}, {string} and {string} = {string}",
                                    [](World& w, const StepArgs& a) {
                                        Session& s = sw(w).get_session(w);
                                        s.put(a.str(0), "/a");
                                        s.put(a.str(1), "/b");
                                        s.put(a.str(2), a.str(3));
                                    });

const fileem::bdd::Step remove_prefix("I remove the prefix {string}", [](World& w, const StepArgs& a) {
    sw(w).get_session(w).remove_prefix(a.str(0));
});

const fileem::bdd::Step both_gone("{string} and {string} are gone", [](World& w, const StepArgs& a) {
    Session& s = sw(w).get_session(w);
    expect(!s.get(a.str(0)).has_value(), a.str(0) + " is still there");
    expect(!s.get(a.str(1)).has_value(), a.str(1) + " is still there");
});

const fileem::bdd::Step still_there("{string} is still {int}", [](World& w, const StepArgs& a) {
    const int got = sw(w).get_session(w).get_int(a.str(0), -1);
    expect(got == a.integer(1), a.str(0) + " is " + std::to_string(got));
});

const fileem::bdd::Step corrupt_file("a session file containing invalid escapes and binary garbage",
                                     [](World& w, const StepArgs&) {
                                         SessionWorld& s = sw(w);
                                         write_bytes(s.session_file(w),
                                                     std::string("k=\\uZZ\n\xff\xfe\x00\x80garbage\\u12\n", 22));
                                     });

const fileem::bdd::Step load_it("I load it", [](World& w, const StepArgs&) {
    SessionWorld& s = sw(w);
    s.session = Session::load(s.session_file(w));
});

const fileem::bdd::Step saved_session("a saved session with {string} = {string}", [](World& w, const StepArgs& a) {
    Session& s = sw(w).get_session(w);
    s.put(a.str(0), a.str(1));
    s.save();
});

const fileem::bdd::Step delete_and_save("I delete the file and save again without changes",
                                        [](World& w, const StepArgs&) {
                                            SessionWorld& s = sw(w);
                                            fs::remove(s.session_file(w));
                                            s.get_session(w).save();
                                        });

const fileem::bdd::Step not_written("the file is not written", [](World& w, const StepArgs&) {
    expect(!fs::exists(sw(w).session_file(w)), "the unchanged session was written again");
});

const fileem::bdd::Step nothing_in_background("a background save has nothing to write either", [](World& w,
                                                                                                  const StepArgs&) {
    expect(!sw(w).get_session(w).save_in_background().valid(), "a background write was queued");
});

const fileem::bdd::Step put_and_save("I put {string} = {string} and save", [](World& w, const StepArgs& a) {
    Session& s = sw(w).get_session(w);
    s.put(a.str(0), a.str(1));
    s.save();
});

const fileem::bdd::Step put_and_save_sync("I put {string} = {string} and save synchronously",
                                          [](World& w, const StepArgs& a) {
                                              Session& s = sw(w).get_session(w);
                                              s.put(a.str(0), a.str(1));
                                              s.save();
                                          });

const fileem::bdd::Step put_and_save_bg("I put {string} = {string} and save in the background",
                                        [](World& w, const StepArgs& a) {
                                            SessionWorld& s = sw(w);
                                            s.get_session(w).put(a.str(0), a.str(1));
                                            s.pending = s.get_session(w).save_in_background();
                                            expect(s.pending.valid(), "nothing was queued");
                                        });

const fileem::bdd::Step loading_gives_one("loading it gives {string} = {string}", [](World& w, const StepArgs& a) {
    SessionWorld& s = sw(w);
    s.wait_pending();
    const auto value = Session::load(s.session_file(w))->get(a.str(0));
    expect(value == a.str(1), "\"" + a.str(0) + "\" is " + (value ? "\"" + *value + "\"" : "missing"));
});

const fileem::bdd::Step folder_holds_only("the session's folder holds only {string}", [](World& w, const StepArgs& a) {
    SessionWorld& s = sw(w);
    s.wait_pending();
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(s.session_file(w).parent_path())) {
        names.push_back(entry.path().filename().string());
    }
    expect(names.size() == 1 && names[0] == a.str(0), "the folder holds " + std::to_string(names.size()) + " entries");
});

const fileem::bdd::Step held_save("a background save of {string} = {string} that is held before writing",
                                  [](World& w, const StepArgs& a) {
                                      SessionWorld& s = sw(w);
                                      Session& session = s.get_session(w);
                                      s.held = std::make_shared<fileem::bdd::HeldWrite>();
                                      auto held = s.held;
                                      session.set_before_background_write([held] {
                                          std::unique_lock lock(held->mutex);
                                          held->reached = true;
                                          held->cv.notify_all();
                                          held->cv.wait(lock, [&] { return held->released; });
                                      });
                                      session.put(a.str(0), a.str(1));
                                      s.pending = session.save_in_background();
                                      expect(s.pending.valid(), "nothing was queued");
                                      std::unique_lock lock(held->mutex);
                                      expect(held->cv.wait_for(lock, 10s, [&] { return held->reached; }),
                                             "the writer never reached the hold");
                                  });

const fileem::bdd::Step release_held("the held background save is released", [](World& w, const StepArgs&) {
    SessionWorld& s = sw(w);
    expect(s.held != nullptr, "no held save");
    s.held->release();
    expect(s.pending.wait_for(10s) == std::future_status::ready, "the held save did not finish");
});

const fileem::bdd::Step blocked_path("the session's folder path is blocked by a file", [](World& w, const StepArgs&) {
    SessionWorld& s = sw(w);
    write_bytes(w.path("blocker"), "not a folder");
    s.file = w.path("blocker/session.properties");
    s.session = Session::load(s.file);
});

const fileem::bdd::Step fails_quietly("the save fails without an error dialog", [](World& w, const StepArgs&) {
    // save() returned (never threw) and wrote nothing; the failure only goes to stderr
    expect(!fs::exists(sw(w).session_file(w)), "the save did not fail");
});

const fileem::bdd::Step unblock_and_save("the blocking file is removed and I save again without changes",
                                         [](World& w, const StepArgs&) {
                                             SessionWorld& s = sw(w);
                                             fs::remove(w.path("blocker"));
                                             s.get_session(w).save();
                                         });

// "Then the session has ..." is the common step of the spec; the app's own session joins it with
// the UI milestones.
const fileem::bdd::Step session_has("the session has {string} = {string}", [](World& w, const StepArgs& a) {
    // once the app runs, the session is the app's own (UI scenarios); otherwise the scenario's
    std::optional<std::string> value;
    if (w.app_running()) {
        value = w.app().session().get(a.str(0));
    } else {
        value = sw(w).get_session(w).get(a.str(0));
    }
    expect(value == a.str(1), "\"" + a.str(0) + "\" is " + (value ? "\"" + *value + "\"" : "missing"));
});

void set_env(const char* name, const std::optional<std::string>& value) {
#ifdef _WIN32
    _putenv_s(name, value ? value->c_str() : "");  // an empty value removes the variable
#else
    if (value) {
        ::setenv(name, value->c_str(), 1);
    } else {
        ::unsetenv(name);
    }
#endif
}

std::optional<std::string> get_env(const char* name) {
    // Qt's: MSVC deprecates std::getenv (C4996)
    return qEnvironmentVariableIsSet(name) ? std::optional<std::string>(qEnvironmentVariable(name).toStdString())
                                           : std::nullopt;
}

// Runs `body` with only these variables set among the ones the config folder depends on, then
// puts the scenario's environment back.
template <class Body>
void with_environment(const std::vector<std::pair<const char*, std::string>>& vars, Body body) {
    const char* const names[] = {"FILEEM_CONFIG_DIR", "XDG_CONFIG_HOME", "HOME", "APPDATA", "USERPROFILE"};
    std::vector<std::pair<const char*, std::optional<std::string>>> saved;
    for (const char* name : names) {
        saved.emplace_back(name, get_env(name));
        set_env(name, std::nullopt);
    }
    for (const auto& [name, value] : vars) {
        set_env(name, value);
    }
    const auto restore = [&] {
        for (const auto& [name, old] : saved) {
            set_env(name, old);
        }
    };
    try {
        body();
    } catch (...) {
        restore();
        throw;
    }
    restore();
}

const fileem::bdd::Step linux_config("on Linux the session lives in {string} (default {string})", [](World& w,
                                                                                                     const StepArgs&) {
    if (!fileem::os::is_linux()) {
        return;  // the other step checks this platform's rule
    }
    const std::string xdg = w.path("xdg").string();
    const std::string home = w.path("home").string();
    with_environment({{"XDG_CONFIG_HOME", xdg}, {"HOME", home}}, [&] {
        expect(fileem::os::config_dir() == fs::path(xdg) / "fileem", "XDG_CONFIG_HOME is not honoured");
    });
    with_environment({{"HOME", home}}, [&] {
        expect(fileem::os::config_dir() == fs::path(home) / ".config" / "fileem",
               "the default is not ~/.config/fileem");
    });
});

// Not run on Linux; written for Windows CI, which is its first check.
const fileem::bdd::Step windows_config("on Windows the session lives in {string}", [](World& w, const StepArgs&) {
    if (!fileem::os::is_windows()) {
        return;
    }
    const std::string app_data = w.path("appdata").string();
    with_environment({{"APPDATA", app_data}}, [&] {
        expect(fileem::os::config_dir() == fs::path(app_data) / "fileEm", "%APPDATA%\\fileEm is not used");
    });
});

}  // namespace
