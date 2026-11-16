// Steps of spec/features/core/file_names.feature.
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/fs_util.h"
#include "core/os.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
namespace fs_util = fileem::fs_util;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

struct State {
    fs_util::NameMatcher matcher;
};

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_path(const fs::path& actual, const fs::path& expected) {
    expect(actual == expected, "expected " + expected.string() + " but got " + actual.string());
}

const fileem::bdd::Step free_name_step("the free name for {string} is {string}", [](World& w, const StepArgs& a) {
    check_path(fs_util::unique_name(w.path(a.str(0)), false), w.path(a.str(1)));
});

const fileem::bdd::Step free_folder_name_step("the free name for the folder {string} is {string}",
                                              [](World& w, const StepArgs& a) {
                                                  check_path(fs_util::unique_name(w.path(a.str(0)), false), w.path(a.str(1)));
                                              });

const fileem::bdd::Step free_copy_name_step("the free copy name for {string} is {string}",
                                            [](World& w, const StepArgs& a) {
                                                check_path(fs_util::unique_name(w.path(a.str(0)), true), w.path(a.str(1)));
                                            });

const fileem::bdd::Step refused_step("the name {string} is refused", [](World&, const StepArgs& a) {
    expect(fs_util::validate_name(a.str(0)).has_value(), "\"" + a.str(0) + "\" was accepted");
});

const fileem::bdd::Step accepted_step("the name {string} is accepted", [](World&, const StepArgs& a) {
    const auto error = fs_util::validate_name(a.str(0));
    expect(!error.has_value(), "\"" + a.str(0) + "\" was refused: " + error.value_or(""));
});

const fileem::bdd::Step spaces_step("a name of three spaces is refused", [](World&, const StepArgs&) {
    expect(fs_util::validate_name("   ").has_value(), "three spaces were accepted");
});

const fileem::bdd::Step tab_step("a name containing a tab character is refused", [](World&, const StepArgs&) {
    expect(fs_util::validate_name("tab\there").has_value(), "a name with a tab was accepted");
});

const fileem::bdd::Step pattern_step("the name pattern {string}", [](World& w, const StepArgs& a) {
    w.state<State>().matcher = fs_util::name_matcher(a.str(0));
});

const fileem::bdd::Step matches_step("it matches {string} and {string}", [](World& w, const StepArgs& a) {
    const auto& m = w.state<State>().matcher;
    for (const std::size_t i : {std::size_t{0}, std::size_t{1}}) {
        expect(m(a.str(i)), "it does not match \"" + a.str(i) + "\"");
    }
});

const fileem::bdd::Step no_match_step("it does not match {string}", [](World& w, const StepArgs& a) {
    expect(!w.state<State>().matcher(a.str(0)), "it matches \"" + a.str(0) + "\"");
});

const fileem::bdd::Step empty_pattern_step("an empty or missing pattern matches anything", [](World&, const StepArgs&) {
    expect(fs_util::name_matcher("")("anything"), "the empty pattern does not match");
    expect(fs_util::name_matcher("   ")("anything"), "a blank pattern does not match");
});

const fileem::bdd::Step wildcard_step("the pattern {string} matches {string} but not {string}",
                                      [](World&, const StepArgs& a) {
                                          const auto m = fs_util::name_matcher(a.str(0));
                                          expect(m(a.str(1)), "\"" + a.str(0) + "\" does not match \"" + a.str(1) + "\"");
                                          expect(!m(a.str(2)), "\"" + a.str(0) + "\" matches \"" + a.str(2) + "\"");
                                      });

const fileem::bdd::Step literal_step("the pattern {string} matches {string}", [](World&, const StepArgs& a) {
    expect(fs_util::name_matcher(a.str(0))(a.str(1)), "\"" + a.str(0) + "\" does not match \"" + a.str(1) + "\"");
});

const fileem::bdd::Step inside_step("{string} is inside {string}", [](World& w, const StepArgs& a) {
    expect(fs_util::is_same_or_inside(w.path(a.str(0)), w.path(a.str(1))),
           "\"" + a.str(0) + "\" is not inside \"" + a.str(1) + "\"");
});

const fileem::bdd::Step not_inside_step("{string} is not inside {string}", [](World& w, const StepArgs& a) {
    expect(!fs_util::is_same_or_inside(w.path(a.str(0)), w.path(a.str(1))),
           "\"" + a.str(0) + "\" is inside \"" + a.str(1) + "\"");
});

const fileem::bdd::Step hidden_linux_step("{string} is hidden on Linux and {string} is not",
                                          [](World& w, const StepArgs& a) {
                                              if (fileem::os::is_windows()) {
                                                  throw fileem::bdd::SkipScenario{"Linux rules"};
                                              }
                                              expect(fs_util::is_hidden(w.path(a.str(0))), "\"" + a.str(0) + "\" is not hidden");
                                              expect(!fs_util::is_hidden(w.path(a.str(1))), "\"" + a.str(1) + "\" is hidden");
                                          });

const fileem::bdd::Step no_junction_step("no folder in <tmp> is a junction on Linux", [](World& w, const StepArgs&) {
    if (fileem::os::is_windows()) {
        throw fileem::bdd::SkipScenario{"Linux rules"};
    }
    expect(!fs_util::is_junction(w.tmp()), "<tmp> is a junction");
    for (const auto& entry : fs::directory_iterator(w.tmp())) {
        expect(!fs_util::is_junction(entry.path()), entry.path().string() + " is a junction");
    }
});

const fileem::bdd::Step is_hidden_step("{string} is hidden", [](World& w, const StepArgs& a) {
    expect(fs_util::is_hidden(w.path(a.str(0))), "\"" + a.str(0) + "\" is not hidden");
});

const fileem::bdd::Step root_name_step("the display name of the file system root is its path", [](World& w, const StepArgs&) {
    const fs::path root = w.tmp().root_path();
    expect(fs_util::display_name(root) == fs_util::to_utf8(root), "the root does not show its path");
});

const fileem::bdd::Step display_name_step("the display name of {string} is {string}", [](World& w, const StepArgs& a) {
    const std::string name = fs_util::display_name(w.path(a.str(0)));
    expect(name == a.str(1), "expected \"" + a.str(1) + "\" but got \"" + name + "\"");
});

}  // namespace
