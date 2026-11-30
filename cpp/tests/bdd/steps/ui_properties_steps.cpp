// Steps of the Properties scenarios of ui/themes_session_properties.feature (M7b).
#include <filesystem>
#include <fstream>

#include "core/formats.h"
#include "core/fs_util.h"
#include "ui/main_window.h"
#include "ui/properties_window.h"
#include "ui/qt_text.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::PropertiesWindow;
using namespace fileem::bdd::ui_steps;

PropertiesWindow& newest(World& w) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return !d.main_window().properties_windows().empty(); }), "no Properties window opened");
    return *d.main_window().properties_windows().back();
}

std::string value(PropertiesWindow& p, const char* field) {
    return fileem::ui::utf8(p.value(QString::fromLatin1(field)));
}

std::vector<fs::path> paths_of(World& w, const std::string& names) {
    std::vector<fs::path> out;
    for (const std::string& n : split_names(names)) {
        out.push_back(w.path(n));
    }
    return out;
}

const fileem::bdd::Step shown("a Properties window for {string} is shown", [](World& w, const StepArgs& a) {
    PropertiesWindow& p = newest(w);
    expect(p.isVisible(), "the window is not shown");
    expect(p.paths() == std::vector<fs::path>{w.path(a.str(0))}, "the window shows other items");
    expect(!p.isModal(), "the Properties window is modal");
    expect(fileem::ui::utf8(p.windowTitle()) == a.str(0) + " Properties",
           "the title is \"" + fileem::ui::utf8(p.windowTitle()) + "\"");
});

const fileem::bdd::Step big_folder("a folder {string} with {int} files of {int} bytes in {int} subfolders",
                                   [](World& w, const StepArgs& a) {
                                       const long folders = a.integer(3);
                                       for (long i = 0; i < a.integer(1); ++i) {
                                           write_file(w.path(a.str(0)) / ("sub" + std::to_string(i % folders)) /
                                                          ("f" + std::to_string(i) + ".bin"),
                                                      std::string(static_cast<std::size_t>(a.integer(2)), 'x'));
                                       }
                                   });

const fileem::bdd::Step open_props("I open the Properties of {string}", [](World& w, const StepArgs& a) {
    w.app().main_window().show_properties(paths_of(w, a.str(0)));
});

const fileem::bdd::Step open_together("I open the Properties of {string} together", [](World& w, const StepArgs& a) {
    w.app().main_window().show_properties(paths_of(w, a.str(0)));
});

const fileem::bdd::Step type_location("it shows type {string}, the location, and the dates", [](World& w,
                                                                                                const StepArgs& a) {
    PropertiesWindow& p = newest(w);
    // the window reads the item in its job (nothing on the UI thread) unless it came with the listed entry
    w.app().wait_until([&] { return !value(p, "type").empty(); });
    expect(value(p, "type") == a.str(0), "the type is \"" + value(p, "type") + "\"");
    expect(value(p, "location") == fileem::fs_util::to_utf8(w.tmp()),
           "the location is \"" + value(p, "location") + "\"");
    for (const char* f : {"modified", "accessed"}) {
        expect(!value(p, f).empty(), std::string("no ") + f + " date");
    }
});

const fileem::bdd::Step soon_shows("it soon shows {string} in {int} files and {int} folders", [](World& w,
                                                                                                 const StepArgs& a) {
    PropertiesWindow& p = newest(w);
    const std::string contains = std::to_string(a.integer(1)) + " files, " + std::to_string(a.integer(2)) + " folders";
    expect(w.app().wait_until([&] { return value(p, "size") == a.str(0) && value(p, "contains") == contains; }),
           "the window shows \"" + value(p, "size") + "\" / \"" + value(p, "contains") + "\"");
});

const fileem::bdd::Step closing_stops("closing the window stops the counting", [](World& w, const StepArgs&) {
    PropertiesWindow& p = newest(w);
    const fileem::JobHandle job = p.measure_job();
    QPointer<PropertiesWindow> guard(&p);
    p.close();
    expect(w.app().wait_until([&] { return guard.isNull(); }), "the window did not go away");
    expect(job.cancelled(), "the counting was not cancelled");
});

const fileem::bdd::Step link_target("it shows the link's target", [](World& w, const StepArgs&) {
    PropertiesWindow& p = newest(w);
    w.app().wait_until([&] { return value(p, "link-target") == fileem::fs_util::to_utf8(w.path("t.txt")); });
    expect(value(p, "link-target") == fileem::fs_util::to_utf8(w.path("t.txt")),
           "the link target is \"" + value(p, "link-target") + "\"");
});

const fileem::bdd::Step total_size("it shows the total size of both", [](World& w, const StepArgs&) {
    PropertiesWindow& p = newest(w);
    std::error_code ec;
    const auto size = fs::exists(w.path("t.txt"), ec) ? fs::file_size(w.path("t.txt"), ec) : 0;  // the link counts 0
    const std::string want = fileem::formats::size_with_exact(static_cast<std::int64_t>(size));
    expect(w.app().wait_until([&] { return value(p, "size") == want; }),
           "the size is \"" + value(p, "size") + "\", wanted \"" + want + "\"");
});

}  // namespace
