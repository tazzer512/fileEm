// Steps of spec/features/core/file_entries.feature.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>

#include "core/file_entry.h"
#include "core/file_types.h"
#include "core/listing.h"
#include "core/os.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
namespace ft = fileem::file_types;
using fileem::FileEntry;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

struct State {
    std::optional<FileEntry> entry;
    std::uint64_t lookups_before = 0;
    std::uint64_t lookups_after = 0;
};

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void expect_equal(const std::string& actual, const std::string& expected, const std::string& what) {
    expect(actual == expected, what + ": expected \"" + expected + "\" but got \"" + actual + "\"");
}

const FileEntry& entry_of(World& w) {
    auto& e = w.state<State>().entry;
    expect(e.has_value(), "no entry was read");
    return *e;
}

std::int64_t millis(const FileEntry& e) {
    expect(e.modified().has_value(), "the entry has no modification time");
    return std::chrono::duration_cast<std::chrono::milliseconds>(e.modified()->time_since_epoch()).count();
}

const fileem::bdd::Step ext_file_step("the extension of file {string} is {string}", [](World&, const StepArgs& a) {
    expect_equal(ft::extension(a.str(0), false), a.str(1), "extension of " + a.str(0));
});

const fileem::bdd::Step ext_folder_step("the extension of folder {string} is {string}", [](World&, const StepArgs& a) {
    expect_equal(ft::extension(a.str(0), true), a.str(1), "extension of " + a.str(0));
});

const fileem::bdd::Step folder_cat_step("a folder has category {string} and type {string}",
                                        [](World&, const StepArgs& a) {
                                            const ft::Category c = ft::category("", true);
                                            expect_equal(ft::id(c), a.str(0), "category of a folder");
                                            expect_equal(ft::description("", c), a.str(1), "type of a folder");
                                        });

const fileem::bdd::Step ext_cat_type_step("{string} has category {string} and type {string}", [](World&,
                                                                                                 const StepArgs& a) {
    const ft::Category c = ft::category(a.str(0), false);
    expect_equal(ft::id(c), a.str(1), "category of " + a.str(0));
    expect_equal(ft::description(a.str(0), c), a.str(2), "type of " + a.str(0));
});

const fileem::bdd::Step ext_cat_step("{string} has category {string}", [](World&, const StepArgs& a) {
    expect_equal(ft::id(ft::category(a.str(0), false)), a.str(1), "category of " + a.str(0));
});

const fileem::bdd::Step no_ext_type_step("a file without extension has type {string}", [](World&, const StepArgs& a) {
    expect_equal(ft::description("", ft::category("", false)), a.str(0), "type");
});

const fileem::bdd::Step ext_type_step("{string} has type {string}", [](World&, const StepArgs& a) {
    expect_equal(ft::description(a.str(0), ft::category(a.str(0), false)), a.str(1), "type of " + a.str(0));
});

const fileem::bdd::Step read_step("I read the entry {string}", [](World& w, const StepArgs& a) {
    w.state<State>().entry = FileEntry::read(w.path(a.str(0)));
});

const fileem::bdd::Step basics_step("its name is {string}, size {int}, not a folder, not a link",
                                    [](World& w, const StepArgs& a) {
                                        const FileEntry& e = entry_of(w);
                                        expect_equal(e.name(), a.str(0), "name");
                                        expect(e.size() == a.integer(1), "size is " + std::to_string(e.size()));
                                        expect(!e.is_directory(), "it is a folder");
                                        expect(!e.is_symlink(), "it is a link");
                                    });

const fileem::bdd::Step ext_cat_entry_step("its extension is {string} and its category {string}",
                                           [](World& w, const StepArgs& a) {
                                               const FileEntry& e = entry_of(w);
                                               expect_equal(e.extension(), a.str(0), "extension");
                                               expect_equal(ft::id(e.category()), a.str(1), "category");
                                           });

const fileem::bdd::Step mtime_step("its modification time is {int} ms since the epoch", [](World& w,
                                                                                           const StepArgs& a) {
    expect(millis(entry_of(w)) == std::stoll(a.str(0)), "modification time is " + std::to_string(millis(entry_of(w))));
});

const fileem::bdd::Step folder_entry_step("it is a folder with size {int}, type {string} and extension {string}",
                                          [](World& w, const StepArgs& a) {
                                              const FileEntry& e = entry_of(w);
                                              expect(e.is_directory(), "it is not a folder");
                                              expect(e.size() == a.integer(0), "size is " + std::to_string(e.size()));
                                              expect_equal(e.type(), a.str(1), "type");
                                              expect_equal(e.extension(), a.str(2), "extension");
                                          });

const fileem::bdd::Step vanished_step(
    "its name is {string}, it has no modification time and its attributes are {string}",
    [](World& w, const StepArgs& a) {
        const FileEntry& e = entry_of(w);
        expect_equal(e.name(), a.str(0), "name");
        expect(!e.modified().has_value(), "it has a modification time");
        expect_equal(e.attributes(), a.str(1), "attributes");
    });

const fileem::bdd::Step hidden_step("it is hidden", [](World& w, const StepArgs&) {
    expect(entry_of(w).is_hidden(), "it is not hidden");
});

// The Java app shows "-rw-r--r--  owner": the kind, nine permission characters, two spaces, the
// owner. The scenario's "owner group" is a placeholder for the names; the permissions depend on
// the umask, so only their shape is checked.
const fileem::bdd::Step attributes_like_step("its attributes look like {string}", [](World& w, const StepArgs&) {
    const std::string& attributes = entry_of(w).attributes();
    expect(std::regex_match(attributes, std::regex("-[rwx-]{9}  .+")), "attributes are \"" + attributes + "\"");
});

const fileem::bdd::Step folder_attributes_step("the attributes of a folder start with {string}", [](World& w,
                                                                                                    const StepArgs& a) {
    const std::string attributes = FileEntry::read(w.tmp()).attributes();
    expect(attributes.rfind(a.str(0), 0) == 0, "attributes are \"" + attributes + "\"");
});

const fileem::bdd::Step dos_flags_step("its attributes contain {string}", [](World& w, const StepArgs& a) {
    expect(entry_of(w).attributes().find(a.str(0)) != std::string::npos,
           "attributes are \"" + entry_of(w).attributes() + "\"");
});

const fileem::bdd::Step link_entry_step(
    "the entry {string} is a link of size {int} whose attributes start with {string} on Linux",
    [](World& w, const StepArgs& a) {
        const FileEntry e = FileEntry::read(w.path(a.str(0)));
        expect(e.is_symlink(), "it is not a link");
        expect(e.size() == a.integer(1), "size is " + std::to_string(e.size()));
        if (fileem::os::is_posix()) {
            expect(e.attributes().rfind(a.str(2), 0) == 0, "attributes are \"" + e.attributes() + "\"");
        }
    });

const fileem::bdd::Step link_folder_step("the entry {string} is a folder of type {string}",
                                         [](World& w, const StepArgs& a) {
                                             const FileEntry e = FileEntry::read(w.path(a.str(0)));
                                             expect(e.is_directory(), "it is not a folder");
                                             expect_equal(e.type(), a.str(1), "type");
                                         });

const fileem::bdd::Step broken_step("the entry {string} is a link and not a folder", [](World& w, const StepArgs& a) {
    const FileEntry e = FileEntry::read(w.path(a.str(0)));
    expect(e.is_symlink(), "it is not a link");
    expect(!e.is_directory(), "it is a folder");
});

const fileem::bdd::Step many_files_step("a folder with {int} files", [](World& w, const StepArgs& a) {
    const fs::path dir = w.path("many");
    fs::create_directories(dir);
    for (long i = 0; i < a.integer(0); ++i) {
        std::ofstream(dir / ("file" + std::to_string(i) + ".txt")) << "x";
    }
});

// Only the core listing exists at M1; the Details view uses the same call from M6 on.
const fileem::bdd::Step list_step("the folder is listed for the Details view without the Attributes column",
                                  [](World& w, const StepArgs&) {
                                      auto& s = w.state<State>();
                                      s.lookups_before = FileEntry::owner_lookups();
                                      const auto result = fileem::listing::list(w.path("many"));
                                      expect(!result.error && !result.entries.empty(),
                                             "the folder could not be listed");
                                      s.lookups_after = FileEntry::owner_lookups();
                                  });

const fileem::bdd::Step no_lookups_step("no owner lookups were made", [](World& w, const StepArgs&) {
    const auto& s = w.state<State>();
    expect(s.lookups_after == s.lookups_before,
           std::to_string(s.lookups_after - s.lookups_before) + " owner lookups were made");
});

}  // namespace
