// Steps of the clipboard scenarios in spec/features/platform/clipboard_and_packaging.feature. A
// MemoryClipboard stands in for the system clipboard: no scenario touches the real one.
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/fs_util.h"
#include "platform/clipboard.h"
#include "platform/file_clipboard.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
using namespace fileem::platform;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct State {
    MemoryClipboard memory;
    FileClipboard clip{memory};
    std::vector<fs::path> paths;
    std::vector<fs::path> read_back;
};

State& st(World& w) {
    return w.state<State>();
}

std::vector<fs::path> make_files(World& w, const std::string& list) {
    std::vector<fs::path> out;
    std::size_t start = 0;
    while (start <= list.size()) {
        auto end = list.find(',', start);
        if (end == std::string::npos) {
            end = list.size();
        }
        std::string name = list.substr(start, end - start);
        name.erase(0, name.find_first_not_of(' '));
        if (!name.empty()) {
            const fs::path p = w.path(name);
            std::ofstream(p) << "x";
            out.push_back(p);
        }
        start = end + 1;
    }
    return out;
}

// Does `actual` match `pattern`, where "…" stands for any text?
bool matches_ellipsis(const std::string& actual, const std::string& pattern) {
    const std::string dots = "\xE2\x80\xA6";
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (auto at = pattern.find(dots); at != std::string::npos; at = pattern.find(dots, start)) {
        parts.push_back(pattern.substr(start, at - start));
        start = at + dots.size();
    }
    parts.push_back(pattern.substr(start));
    if (parts.size() == 1) {
        return actual == pattern;
    }
    if (actual.rfind(parts.front(), 0) != 0) {
        return false;
    }
    std::size_t pos = parts.front().size();
    for (std::size_t i = 1; i + 1 < parts.size(); ++i) {
        const auto at = actual.find(parts[i], pos);
        if (at == std::string::npos) {
            return false;
        }
        pos = at + parts[i].size();
    }
    const std::string& tail = parts.back();
    return actual.size() >= pos + tail.size() && actual.compare(actual.size() - tail.size(), tail.size(), tail) == 0;
}

std::string unescape_newlines(std::string s) {
    for (auto at = s.find("\\n"); at != std::string::npos; at = s.find("\\n", at + 1)) {
        s.replace(at, 2, "\n");
    }
    return s;
}

std::string format(World& w, const std::string& mime) {
    const auto formats = st(w).memory.get();
    const auto it = formats.find(mime);
    expect(it != formats.end(), "the clipboard has no " + mime);
    return it->second;
}

std::vector<std::string> utf8(const std::vector<fs::path>& paths) {
    std::vector<std::string> out;
    for (const auto& p : paths) {
        out.push_back(fileem::fs_util::to_utf8(p));
    }
    return out;
}

const fileem::bdd::Step s_copy("I put {string} on the clipboard as a copy", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    s.paths = make_files(w, a.str(0));
    s.clip.put(s.paths, false);
});

const fileem::bdd::Step s_cut("I put {string} on the clipboard as a cut", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    s.paths = make_files(w, a.str(0));
    s.clip.put(s.paths, true);
});

const fileem::bdd::Step s_has("the clipboard has {string} = {string}", [](World& w, const StepArgs& a) {
    const std::string actual = format(w, a.str(0));
    const std::string wanted = unescape_newlines(a.str(1));
    expect(matches_ellipsis(actual, wanted), "the clipboard has \"" + actual + "\"");
});

const fileem::bdd::Step s_uris("{string} lists both file URIs", [](World& w, const StepArgs& a) {
    const auto got = clipboard::parse_uri_list(format(w, a.str(0)), current_os());
    const auto wanted = utf8(st(w).paths);
    expect(wanted.size() == 2, "the scenario puts two files on the clipboard");
    expect(got == wanted, "the URI list holds " + std::to_string(got.size()) + " other entries");
});

const fileem::bdd::Step s_text("the plain text lists both paths", [](World& w, const StepArgs&) {
    const std::string text = format(w, clipboard::kText);
    for (const auto& p : utf8(st(w).paths)) {
        expect(text.find(p) != std::string::npos, "missing " + p);
    }
});

const fileem::bdd::Step s_starts("{string} starts with {string}", [](World& w, const StepArgs& a) {
    const std::string actual = format(w, a.str(0));
    expect(actual.rfind(a.str(1), 0) == 0, "it starts with \"" + actual.substr(0, 10) + "\"");
});

const fileem::bdd::Step s_hdrop("the clipboard has CF_HDROP with {string}", [](World& w, const StepArgs& a) {
    // Qt turns text/uri-list into CF_HDROP on Windows
    const auto list = clipboard::parse_uri_list(format(w, clipboard::kUriList), Os::Windows);
    expect(list.size() == 1 && fs::path(list[0]).filename() == a.str(0), "no CF_HDROP with " + a.str(0));
});

const fileem::bdd::Step s_effect("{string} is MOVE", [](World& w, const StepArgs& a) {
    expect(a.str(0) == "Preferred DropEffect", "unknown format " + a.str(0));
    expect(clipboard::drop_effect_is_move(format(w, clipboard::kDropEffect)), "not MOVE");
});

// Built by hand, not with our encoder: what another file manager writes.
const fileem::bdd::Step s_other("another application put {string} on the clipboard as a copy in the platform's format",
                                [](World& w, const StepArgs& a) {
                                    auto& s = st(w);
                                    s.paths = make_files(w, a.str(0));
                                    const std::string path = fileem::fs_util::to_utf8(s.paths.at(0));
                                    clipboard::Formats f;
                                    if (current_os() == Os::Windows) {
                                        std::string uri = "file:///";
                                        for (const char c : path) {
                                            uri += c == '\\' ? '/' : c;
                                        }
                                        f[clipboard::kUriList] = uri + "\r\n";
                                        f[clipboard::kDropEffect] = std::string("\x05\x00\x00\x00", 4);
                                    } else {
                                        f[clipboard::kGnomeFiles] = "copy\nfile://" + path;
                                        f[clipboard::kUriList] = "file://" + path + "\r\n";
                                    }
                                    s.memory.set(f);
                                });

const fileem::bdd::Step s_reads("fileEm reads the clipboard as a copy of {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    const auto files = s.clip.read();
    expect(files.has_value(), "no files on the clipboard");
    expect(!files->cut, "read as a cut");
    expect(files->paths.size() == 1 && files->paths[0] == w.path(a.str(0)), "other files than " + a.str(0));
});

const fileem::bdd::Step s_odd("a file named with spaces, \"#\", \"%\" and non-ASCII characters",
                              [](World& w, const StepArgs&) {
                                  auto& s = st(w);
                                  s.paths = make_files(w,
                                                       "my file #1 100% \xC3\xBCn\xC3\xAF"
                                                       "c\xC3\xB6"
                                                       "de.txt");
                                  expect(fs::exists(s.paths.at(0)), "the file could not be made");
                              });

const fileem::bdd::Step s_put_read("I put it on the clipboard and read it back", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.clip.put(s.paths, false);
    s.read_back = s.clip.files();
});

const fileem::bdd::Step s_same("the same path comes back", [](World& w, const StepArgs&) {
    auto& s = st(w);
    expect(s.read_back == s.paths, "another path came back");
});

}  // namespace
