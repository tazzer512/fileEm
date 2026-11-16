// Steps of spec/features/operations/archives.feature. Zips the scenarios need are built by
// zip_fixtures.h (hand-made bytes), the archives under test by the engine itself.
#include <algorithm>
#include <chrono>

#include "../../unit/zip_fixtures.h"
#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"
#include "ops_state.h"

namespace {

namespace fs = std::filesystem;
using namespace fileem;
using namespace fileem::bdd;
using fileem::testing::build_zip;
using fileem::testing::ZipEntrySpec;

bool mentions(const ops::Handle& h, const std::string& text) {
    for (const auto& e : h.errors()) {
        if (e.find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string errors_text(const ops::Handle& h) {
    auto errors = h.errors();
    if (!h.failure().empty()) {
        errors.push_back("failed: " + h.failure());
    }
    return describe(errors);
}

void extract(World& w, ops::Kind kind, const std::string& zips, const fs::path& target) {
    fs::create_directories(target);
    OpsState& s = ops_state(w);
    s.last_target = target;
    const auto sources = world_paths(w, zips);
    s.last_zip = sources.front();
    run_now(w, kind, sources, target);
}

/// Whether `name` came out of the last extraction (as the extracted item or inside the folder it made).
bool extracted_has(World& w, const std::string& name) {
    OpsState& s = ops_state(w);
    const auto result = s.handle.result();
    if (result) {
        if (result->filename() == fs_util::from_utf8(name)) {
            return fs::exists(*result);
        }
        if (fs::is_directory(*result) && fs::exists(*result / fs_util::from_utf8(name))) {
            return true;
        }
    }
    return fs::exists(s.last_target / fs_util::from_utf8(name));
}

/// The CP437 bytes of `utf8` for the few non-ASCII letters the scenario uses.
std::string to_cp437(const std::string& utf8) {
    std::string out;
    for (const char32_t c : text::decode(utf8)) {
        if (c < 0x80) {
            out += static_cast<char>(c);
            continue;
        }
        switch (c) {
            case U'ü':
                out += '\x81';
                break;
            case U'é':
                out += '\x82';
                break;
            case U'ä':
                out += '\x84';
                break;
            case U'ï':
                out += '\x8B';
                break;
            case U'ö':
                out += '\x94';
                break;
            default:
                fail("no CP437 byte for a letter of \"" + utf8 + "\"");
        }
    }
    return out;
}

// ---- names ----

const Step name_of_file("compressing {string} makes {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    if (!fs::exists(p)) {
        write_all(p, "x");
    }
    expect(ops::FileOperation::archive_name({p}) == a.str(1),
           "the archive is called " + ops::FileOperation::archive_name({p}));
});

const Step name_of_folder("compressing the folder {string} makes {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    fs::create_directories(p);
    expect(ops::FileOperation::archive_name({p}) == a.str(1),
           "the archive is called " + ops::FileOperation::archive_name({p}));
});

const Step name_of_both("compressing a file and a folder together makes {string}", [](World& w, const StepArgs& a) {
    write_all(w.path("some file.txt"), "x");
    fs::create_directories(w.path("some folder"));
    const std::string name = ops::FileOperation::archive_name({w.path("some file.txt"), w.path("some folder")});
    expect(name == a.str(0), "the archive is called " + name);
});

// ---- compress ----

const Step compress_in("I compress {string} in {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    s.compressed = world_paths(w, a.str(0));
    fs::create_directories(w.path(a.str(1)));
    run_now(w, ops::Kind::Compress, s.compressed, w.path(a.str(1)));
});

const Step compress_in_tmp("I compress {string} in <tmp>", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    s.compressed = world_paths(w, a.str(0));
    run_now(w, ops::Kind::Compress, s.compressed, w.tmp());
});

const Step result_is("{string} exists and is the operation's result", [](World& w, const StepArgs& a) {
    const auto result = ops_state(w).handle.result();
    expect(result.has_value(), "the operation made nothing: " + errors_text(ops_state(w).handle));
    expect(*result == w.path(a.str(0)), "the result is " + result->string());
    expect(fs::is_regular_file(*result), "the archive does not exist");
});

const Step archive_holds("the archive holds {string} but not {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    const auto archive = s.handle.result();
    expect(archive.has_value(), "no archive was made");
    // look inside by unpacking it into a scratch folder with the engine itself
    const fs::path scratch = w.path(".check");
    fs::create_directories(scratch);
    const ops::Handle compressed = s.handle;
    ops::FileOperation op(ops::Kind::ExtractToFolder, {*archive}, scratch, nullptr);
    op.run();
    const fs::path out = *op.handle().result();
    expect(fs::exists(out / fs_util::from_utf8(a.str(0))), "the archive lacks \"" + a.str(0) + "\"");
    expect(!fs::exists(out / fs_util::from_utf8(a.str(1))), "the archive holds \"" + a.str(1) + "\"");
    s.handle = compressed;
});

// ---- extract ----

const Step extract_into("I extract {string} into {string}", [](World& w, const StepArgs& a) {
    extract(w, ops::Kind::Extract, a.str(0), w.path(a.str(1)));
});

const Step extract_it_into("I extract it into {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    expect(!s.last_zip.empty(), "there is no zip");
    fs::create_directories(w.path(a.str(0)));
    s.last_target = w.path(a.str(0));
    run_now(w, ops::Kind::Extract, {s.last_zip}, s.last_target);
});

const Step extract_here("I extract {string} here", [](World& w, const StepArgs& a) {
    extract(w, ops::Kind::Extract, a.str(0), w.path(a.str(0)).parent_path());
});

const Step extract_to_folder("I extract {string} to a folder", [](World& w, const StepArgs& a) {
    extract(w, ops::Kind::ExtractToFolder, a.str(0), w.path(a.str(0)).parent_path());
});

// ---- zips to extract ----

const Step zip_holding("a zip {string} holding {string} containing {string}", [](World& w, const StepArgs& a) {
    write_all(w.path(a.str(0)), build_zip({{a.str(1), a.str(2)}}));
    ops_state(w).last_zip = w.path(a.str(0));
});

const Step zip_escaping("a zip {string} with entries {string}, {string} and {string}", [](World& w, const StepArgs& a) {
    write_all(w.path(a.str(0)), build_zip({{a.str(1), "x"}, {a.str(2), "x"}, {a.str(3), "x"}}));
});

const Step zip_bomb("a zip {string} whose entry declares {int} bytes but inflates to {int} MB",
                    [](World& w, const StepArgs& a) {
                        ZipEntrySpec bomb;
                        bomb.name = "big.bin";
                        bomb.zeros = static_cast<std::uint64_t>(a.integer(2)) << 20;
                        bomb.declared_size = a.integer(1);
                        write_all(w.path(a.str(0)), build_zip({bomb}));
                    });

const Step zip_nul("a zip {string} with an entry whose name contains a NUL character and an entry {string}",
                   [](World& w, const StepArgs& a) {
                       write_all(w.path(a.str(0)),
                                 build_zip({{std::string("bad\0name.txt", 12), "x"}, {a.str(1), "x"}}));
                   });

const Step zip_names("a zip with a CP437 name {string} and a UTF-8 flagged name {string}",
                     [](World& w, const StepArgs& a) {
                         ZipEntrySpec legacy;
                         legacy.name = to_cp437(a.str(0));
                         legacy.data = "legacy";
                         ZipEntrySpec utf8;
                         utf8.name = a.str(1);
                         utf8.data = "utf8";
                         utf8.utf8_flag = true;
                         const fs::path p = w.path("names.zip");
                         write_all(p, build_zip({legacy, utf8}));
                         ops_state(w).last_zip = p;
                     });

// ---- results ----

const Step round_trip("{string} holds the same files, contents and modification times (2 s precision)",
                      [](World& w, const StepArgs& a) {
                          const OpsState& s = ops_state(w);
                          const fs::path out = w.path(a.str(0));
                          expect(fs::is_directory(out), "\"" + a.str(0) + "\" does not exist");
                          std::vector<std::string> expected;
                          for (const auto& src : s.compressed) {
                              expected.push_back(fs_util::to_utf8(src.filename()));
                          }
                          std::sort(expected.begin(), expected.end());
                          std::string want;
                          for (const auto& n : expected) {
                              want += want.empty() ? n : ", " + n;
                          }
                          expect(names_in(out) == want,
                                 "\"" + a.str(0) + "\" holds " + names_in(out) + ", not " + want);
                          for (const auto& src : s.compressed) {
                              expect_same_tree(src, out / src.filename(), 2000);
                          }
                      });

const Step a_is_still_empty("{string} is still empty", [](World& w, const StepArgs& a) {
    expect(fs::is_directory(w.path(a.str(0))) && fs::is_empty(w.path(a.str(0))), "\"" + a.str(0) + "\" is not empty");
});

const Step nothing_outside(
    "{string} does not exist and no {string} was written outside {string}", [](World& w, const StepArgs& a) {
        expect(!fs::exists(w.path(a.str(0))), "\"" + a.str(0) + "\" was written");
        expect(!fs::exists(fs::path("/") / a.str(1)) || os::is_windows(), "/" + a.str(1) + " was written");
        const fs::path inside = w.path(a.str(2));
        std::error_code ec;
        for (fs::recursive_directory_iterator it(w.tmp(), ec), end; !ec && it != end; it.increment(ec)) {
            if (it->path().filename() == a.str(1) && it->path().string().rfind(inside.string(), 0) != 0) {
                fail(it->path().string() + " was written outside \"" + a.str(2) + "\"");
            }
        }
    });

const Step was_extracted("{string} was extracted", [](World& w, const StepArgs& a) {
    expect(extracted_has(w, a.str(0)), "\"" + a.str(0) + "\" was not extracted: " + errors_text(ops_state(w).handle));
});

const Step holds_nothing("{string} holds nothing", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    expect(fs::is_directory(p) && fs::is_empty(p),
           "\"" + a.str(0) + "\" holds " + (fs::is_directory(p) ? names_in(p) : "(not a folder)"));
});

const Step no_temp_folder("no temp folder is left", [](World& w, const StepArgs&) {
    const auto left = temp_files_below(w.tmp());
    expect(left.empty(), "temp items left: " + describe(left));
});

const Step nothing_larger("no extracted file is larger than {int} bytes", [](World& w, const StepArgs& a) {
    for (const auto& e : fs::recursive_directory_iterator(w.tmp())) {
        if (e.is_regular_file() && e.path().extension() != ".zip") {
            expect(static_cast<long long>(e.file_size()) <= a.integer(0),
                   e.path().string() + " has " + std::to_string(e.file_size()) + " bytes");
        }
    }
});

const Step errors_mention_entry("the errors mention the entry", [](World& w, const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    expect(mentions(h, "big.bin"), "no error mentions the entry: " + errors_text(h));
});

const Step invalid_reported("the invalid entry is reported", [](World& w, const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    expect(mentions(h, "invalid name"), "no error about the invalid name: " + errors_text(h));
});

const Step both_names_exist("{string} and {string} exist in the extracted folder", [](World& w, const StepArgs& a) {
    const auto result = ops_state(w).handle.result();
    expect(result && fs::is_directory(*result), "no folder was extracted");
    for (const auto& name : {a.str(0), a.str(1)}) {
        expect(fs::exists(*result / fs_util::from_utf8(name)),
               "\"" + name + "\" is missing; the folder holds " + names_in(*result));
    }
});

}  // namespace
