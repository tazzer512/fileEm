// Steps of spec/features/core/preview_content.feature (PreviewTest) and core/file_search.feature
// (FileSearchTest). Everything happens in <tmp>.
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "search_dispatch.h"
#include "core/file_search.h"
#include "core/fs_util.h"
#include "core/preview_text.h"
#include "core/text.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
using namespace fileem;
using fileem::bdd::SkipScenario;
using fileem::bdd::Step;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    for (auto at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) {
        s.replace(at, from.size(), to);
    }
    return s;
}

/// "\n" in a feature file's text is a newline.
std::string unescape(const std::string& s) {
    return replace_all(s, "\\n", "\n");
}

void write_file(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << content;
}

std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        out += (i > 0 ? sep : "") + v[i];
    }
    return out;
}

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> out;
    std::stringstream in(s);
    std::string part;
    while (std::getline(in, part, ',')) {
        const auto a = part.find_first_not_of(' ');
        if (a != std::string::npos) {
            out.push_back(part.substr(a, part.find_last_not_of(' ') - a + 1));
        }
    }
    return out;
}

// ---- preview ----

struct PreviewState {
    fs::path file;
    std::optional<preview::Text> text;
};

const Step kind_step("a {word} with extension {string} previews as {string}", [](World&, const StepArgs& a) {
    const bool folder = a.str(0) == "folder";
    const auto kind = preview::kind_of(a.str(1), folder);
    const std::string name = [&] {
        switch (kind) {
            case preview::Kind::Folder:
                return "folder";
            case preview::Kind::Image:
                return "image";
            case preview::Kind::Psd:
                return "psd";
            case preview::Kind::Raw:
                return "raw";
            case preview::Kind::ImageIo:
                return "imageio";
            case preview::Kind::Video:
                return "video";
            case preview::Kind::Audio:
                return "audio";
            case preview::Kind::Module:
                return "module";
            case preview::Kind::Sid:
                return "sid";
            case preview::Kind::Pdf:
                return "pdf";
            case preview::Kind::Mail:
                return "mail";
            case preview::Kind::Office:
                return "word";
            case preview::Kind::Model3d:
                return "model3d";
            case preview::Kind::Archive:
                return "archive";
            case preview::Kind::Certificate:
                return "certificate";
            case preview::Kind::JavaClass:
                return "class";
            case preview::Kind::Text:
                return "text";
            case preview::Kind::Other:
                return "other";
        }
        return "?";
    }();
    expect(name == a.str(2), "previews as " + name);
});

const Step utf8_file("a file {string} containing {string} in UTF-8", [](World& w, const StepArgs& a) {
    write_file(w.path(a.str(0)), a.str(1));
    w.state<PreviewState>().file = w.path(a.str(0));
});

const Step read_as_text("reading {string} as text gives {string}, not truncated", [](World& w, const StepArgs& a) {
    // the Given wrote the feature's "\n" as two characters: turn them into newlines first
    const fs::path p = w.path(a.str(0));
    std::string content;
    {
        std::ifstream in(p, std::ios::binary);
        content.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    write_file(p, unescape(content));
    const auto t = preview::read_text(p, 1000);
    expect(t.has_value(), "not read as text");
    expect(t->content == unescape(a.str(1)), "content is \"" + t->content + "\"");
    expect(!t->truncated, "truncated");
});

const Step nul_file("a file with NUL bytes is not text", [](World& w, const StepArgs&) {
    write_file(w.path("b.bin"), std::string("\x01\x02\0\x04\x05", 5));
    expect(!preview::read_text(w.path("b.bin"), 1000).has_value(), "read as text");
});
const Step control_file("a file of control characters is not text", [](World& w, const StepArgs&) {
    write_file(w.path("c.bin"), std::string(100, '\x03'));
    expect(!preview::read_text(w.path("c.bin"), 1000).has_value(), "read as text");
});
const Step folder_not_text("a folder is not text", [](World& w, const StepArgs&) {
    expect(!preview::read_text(w.tmp(), 1000).has_value(), "a folder was read as text");
});

const Step read_limit("I read it as text with a limit of {int} bytes", [](World& w, const StepArgs& a) {
    auto& s = w.state<PreviewState>();
    s.text = preview::read_text(s.file, static_cast<std::size_t>(a.integer(0)));
});
const Step text_cut("the text is {string} and it says it was truncated", [](World& w, const StepArgs& a) {
    const auto& t = w.state<PreviewState>().text;
    expect(t.has_value() && t->truncated && t->content == a.str(0), "the text is \"" + (t ? t->content : "") + "\"");
});

const Step latin1("{string} written in Latin-1 reads as {string}", [](World& w, const StepArgs& a) {
    // the file holds one byte per character: every code point below 256 as itself
    std::string bytes;
    for (const char32_t c : text::decode(a.str(0))) {
        bytes.push_back(static_cast<char>(c));
    }
    write_file(w.path("latin.txt"), bytes);
    const auto t = preview::read_text(w.path("latin.txt"), 100);
    expect(t.has_value() && t->content == a.str(1), "reads as \"" + (t ? t->content : "") + "\"");
});
const Step bom("{string} with a UTF-8 BOM reads as {string}", [](World& w, const StepArgs& a) {
    write_file(w.path("bom.txt"), "\xef\xbb\xbf" + a.str(0));
    const auto t = preview::read_text(w.path("bom.txt"), 100);
    expect(t.has_value() && t->content == a.str(1), "reads as \"" + (t ? t->content : "") + "\"");
});
const Step empty_text("an empty file is text", [](World& w, const StepArgs&) {
    write_file(w.path("empty.txt"), "");
    expect(preview::read_text(w.path("empty.txt"), 100).has_value(), "an empty file is not text");
});

// ---- search ----

struct Found final : file_search::Listener {
    std::vector<fs::path> paths;
    std::vector<fs::path> unreadable;
    std::size_t wanted = SIZE_MAX;
    std::stop_source* stop_after_first = nullptr;

    void found(const FileEntry& e) override {
        paths.push_back(e.path());
        if (stop_after_first != nullptr) {
            stop_after_first->request_stop();
        }
    }
    void failed(const fs::path& p) override { unreadable.push_back(p); }
    bool wants_more() override { return paths.size() < wanted; }
};

struct SearchState {
    Found result;
    bool complete = false;
    std::vector<fs::path> locked;

    ~SearchState() {
        std::error_code ec;
        for (const auto& p : locked) {
            fs::permissions(p, fs::perms::owner_all, fs::perm_options::add, ec);
        }
    }
};

/// `p` relative to the test's folder, with / as the features write it (also on Windows).
std::string rel(World& w, const fs::path& p) {
    std::string r = fs_util::to_utf8(p.lexically_relative(w.tmp()));
    std::replace(r.begin(), r.end(), '\\', '/');
    return r;
}

std::vector<std::string> rel_sorted(World& w, const std::vector<fs::path>& paths) {
    std::vector<std::string> out;
    for (const auto& p : paths) {
        out.push_back(rel(w, p));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> wanted_list(const std::string& s) {
    auto v = split(s);
    std::sort(v.begin(), v.end());
    return v;
}

SearchState& run_search(World& w, const fs::path& root, const std::string& pattern, bool hidden) {
    auto& s = w.state<SearchState>();
    s.result = Found{};
    const auto m = file_search::matcher(pattern);
    expect(m.has_value(), "the pattern \"" + pattern + "\" has nothing to look for");
    s.complete = file_search::search(root, *m, hidden, s.result);
    return s;
}

void expect_found(World& w, const SearchState& s, const std::string& wanted) {
    const auto got = rel_sorted(w, s.result.paths);
    const auto want = wanted_list(wanted);
    expect(got == want, "found \"" + join(got, ", ") + "\"");
}

const Step find_in_tmp("searching <tmp> for {string} finds {string}", [](World& w, const StepArgs& a) {
    expect_found(w, run_search(w, w.tmp(), a.str(0), false), a.str(1));
});
const Step find_hidden("searching <tmp> for {string} with hidden items finds {string}",
                       [](World& w, const StepArgs& a) {
                           expect_found(w, run_search(w, w.tmp(), a.str(0), true), a.str(1));
                       });
const Step find_except_jpgs("searching <tmp> for {string} finds every item except the jpgs", [](World& w,
                                                                                                const StepArgs& a) {
    const auto& s = run_search(w, w.tmp(), a.str(0), false);
    std::vector<std::string> want;
    for (fs::recursive_directory_iterator it(w.tmp()), end; it != end; ++it) {
        const std::string name = fs_util::to_utf8(it->path().filename());
        if (name[0] == '.') {
            if (it->is_directory()) {
                it.disable_recursion_pending();
            }
            continue;
        }
        const std::string lower = text::to_lower(name);
        if (lower.size() < 4 || lower.substr(lower.size() - 4) != ".jpg") {
            want.push_back(rel(w, it->path()));
        }
    }
    std::sort(want.begin(), want.end());
    const auto got = rel_sorted(w, s.result.paths);
    expect(!want.empty() && got == want, "found \"" + join(got, ", ") + "\", wanted \"" + join(want, ", ") + "\"");
});
const Step find_no_ending("searching <tmp> for {string} finds nothing ending in {string}",
                          [](World& w, const StepArgs& a) {
                              const auto& s = run_search(w, w.tmp(), a.str(0), false);
                              expect(!s.result.paths.empty(), "nothing at all was found");
                              for (const auto& p : s.result.paths) {
                                  expect(!fs_util::to_utf8(p).ends_with(a.str(1)), "found " + fs_util::to_utf8(p));
                              }
                          });
const Step find_folder("searching <tmp> for {string} finds the folder {string}", [](World& w, const StepArgs& a) {
    const auto& s = run_search(w, w.tmp(), a.str(0), false);
    const auto got = rel_sorted(w, s.result.paths);
    expect(std::find(got.begin(), got.end(), a.str(1)) != got.end(),
           "the folder was not found, only \"" + join(got, ", ") + "\"");
    expect(fs::is_directory(w.path(a.str(1))), a.str(1) + " is no folder");
});

const Step quoted_term("^a quoted term \"(.*)\" matches \"([^\"]*)\"$", [](World&, const StepArgs& a) {
    const std::string pattern = replace_all(a.str(0), "\\\"", "\"");
    const auto m = file_search::matcher(pattern);
    expect(m.has_value() && (*m)(a.str(1)), "\"" + pattern + "\" does not match " + a.str(1));
    expect(!(*m)("file 1.txt"), "split into \"my\" and \"file*\"");
});

const Step find_nothing("searching {string} for {string} finds nothing", [](World& w, const StepArgs& a) {
    expect_found(w, run_search(w, w.path(a.str(0)), a.str(1), false), "");
});
const Step find_in("searching {string} for {string} finds {string}", [](World& w, const StepArgs& a) {
    expect_found(w, run_search(w, w.path(a.str(0)), a.str(1), false), a.str(2));
});
const Step find_link_only("searching {string} for {string} finds {string} but nothing below it",
                          [](World& w, const StepArgs& a) {
                              const fs::path root = w.path(a.str(0));
                              const auto& s = run_search(w, root, a.str(1), false);
                              const auto got = rel_sorted(w, s.result.paths);
                              expect(std::find(got.begin(), got.end(), a.str(2)) != got.end(),
                                     "the link was not found: \"" + join(got, ", ") + "\"");
                              for (const auto& g : got) {
                                  expect(g.rfind(a.str(2) + "/", 0) != 0, "found " + g + " below the link");
                                  expect(g.find("inside.jpg") == std::string::npos, "followed the link to " + g);
                              }
                              expect(s.complete, "the search did not finish (a loop?)");
                          });

const Step folder_unreadable("the folder {string} cannot be read", [](World& w, const StepArgs& a) {
    if (::geteuid() == 0) {
        throw SkipScenario{"root can read any folder"};
    }
    const fs::path p = w.path(a.str(0));
    fs::permissions(p, fs::perms::none);
    w.state<SearchState>().locked.push_back(p);
});
const Step search_tmp("I search <tmp> for {string}", [](World& w, const StepArgs& a) {
    if (const auto& ui = w.state<fileem::bdd::SearchDispatch>().run) {
        ui(w, a.str(0));  // a scenario of the search window
        return;
    }
    run_search(w, w.tmp(), a.str(0), false);
});
const Step is_found("{string} is found", [](World& w, const StepArgs& a) {
    const auto got = rel_sorted(w, w.state<SearchState>().result.paths);
    expect(std::find(got.begin(), got.end(), a.str(0)) != got.end(), a.str(0) + " was not found");
});
const Step n_unreadable("{int} unreadable folder is reported", [](World& w, const StepArgs& a) {
    const auto& u = w.state<SearchState>().result.unreadable;
    expect(static_cast<long>(u.size()) == a.integer(0), std::to_string(u.size()) + " reported");
});
const Step finishes("the search finishes normally", [](World& w, const StepArgs&) {
    expect(w.state<SearchState>().complete, "the search was cut short");
});

const Step many_files("{int} files in {string}", [](World& w, const StepArgs& a) {
    for (long i = 0; i < a.integer(0); ++i) {
        write_file(w.path(a.str(1)) / ("f" + std::to_string(i) + ".txt"), "x");
    }
});
const Step search_wants("I search {string} with a listener that wants {int} results", [](World& w, const StepArgs& a) {
    auto& s = w.state<SearchState>();
    s.result = Found{};
    s.result.wanted = static_cast<std::size_t>(a.integer(1));
    s.complete = file_search::search(w.path(a.str(0)), *file_search::matcher("*"), false, s.result);
});
const Step stops_about("it stops after about {int} results", [](World& w, const StepArgs& a) {
    const auto& s = w.state<SearchState>();
    expect(!s.complete, "the search reports it finished");
    expect(static_cast<long>(s.result.paths.size()) >= a.integer(0) &&
               static_cast<long>(s.result.paths.size()) <= a.integer(0) + 1,
           std::to_string(s.result.paths.size()) + " results");
});
const Step search_interrupt("I search {string} and interrupt the thread after the first result", [](World& w,
                                                                                                    const StepArgs& a) {
    auto& s = w.state<SearchState>();
    s.result = Found{};
    std::stop_source stop;
    s.result.stop_after_first = &stop;
    s.complete = file_search::search(w.path(a.str(0)), *file_search::matcher("*"), false, s.result, stop.get_token());
    s.result.stop_after_first = nullptr;
});
const Step stops_quiet("it stops without reporting the rest", [](World& w, const StepArgs&) {
    const auto& s = w.state<SearchState>();
    expect(!s.complete && s.result.paths.size() == 1,
           std::to_string(s.result.paths.size()) + " results, complete: " + std::to_string(s.complete));
});

const Step search_fails("searching {string} for {string} fails", [](World& w, const StepArgs& a) {
    Found sink;
    bool threw = false;
    try {
        file_search::search(w.path(a.str(0)), *file_search::matcher(a.str(1)), false, sink);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    expect(threw, "searching " + a.str(0) + " did not fail");
});

}  // namespace
