// The shared file assertions of spec/README.md ("Then the file ... exists | contains ...") and the
// helpers every operation feature uses.
#include <fstream>
#include <stdexcept>

#include "core/fs_util.h"
#include "ops_state.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::expect;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

bool exists_nofollow(const fs::path& p) {
    std::error_code ec;
    const auto st = fs::symlink_status(p, ec);
    return !ec && st.type() != fs::file_type::not_found;
}

const fileem::bdd::Step file_exists("the file {string} exists", [](World& w, const StepArgs& a) {
    expect(fs::is_regular_file(w.path(a.str(0))), "the file \"" + a.str(0) + "\" does not exist");
});

const fileem::bdd::Step file_missing("the file {string} does not exist", [](World& w, const StepArgs& a) {
    expect(!exists_nofollow(w.path(a.str(0))), "the file \"" + a.str(0) + "\" exists");
});

const fileem::bdd::Step file_contains("the file {string} contains {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    expect(fs::is_regular_file(p), "the file \"" + a.str(0) + "\" does not exist");
    const std::string content = fileem::bdd::read_all(p);
    expect(content == a.str(1),
           "the file \"" + a.str(0) + "\" contains \"" + content.substr(0, 80) + "\", not \"" + a.str(1) + "\"");
});

const fileem::bdd::Step item_exists("{string} exists", [](World& w, const StepArgs& a) {
    expect(exists_nofollow(w.path(a.str(0))), "\"" + a.str(0) + "\" does not exist");
});

const fileem::bdd::Step item_missing("{string} does not exist", [](World& w, const StepArgs& a) {
    expect(!exists_nofollow(w.path(a.str(0))), "\"" + a.str(0) + "\" exists");
});

const fileem::bdd::Step item_exists_containing("{string} exists containing {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    expect(fs::is_regular_file(p), "\"" + a.str(0) + "\" does not exist");
    expect(fileem::bdd::read_all(p) == a.str(1), "\"" + a.str(0) + "\" does not contain \"" + a.str(1) + "\"");
});

}  // namespace
