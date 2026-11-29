// Shared steps that build files, folders and links in <tmp> (spec/README.md "Common steps").
// Later feature areas reuse them; the Windows attribute steps only run on Windows.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <regex>
#include <stdexcept>
#include <string>
#include <system_error>

#include "core/formats.h"
#include "steps.h"
#include "world.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

namespace fs = std::filesystem;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

void make_parent(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
}

// "1 MB of random bytes" / "64 KB of random bytes" as table content: that many pseudo-random bytes
// (the same ones for the same size, so a failing run can be repeated).
std::string expand_content(const std::string& content) {
    static const std::regex pattern(R"(^([0-9]+) (KB|MB) of random bytes$)");
    std::smatch m;
    if (!std::regex_match(content, m, pattern)) {
        return content;
    }
    const std::size_t size =
        static_cast<std::size_t>(std::stoul(m[1].str())) * (m[2].str() == "MB" ? (1u << 20) : 1024u);
    std::mt19937_64 rng(size);
    std::string out(size, '\0');
    for (std::size_t i = 0; i < size; ++i) {
        out[i] = static_cast<char>(rng() & 0xFF);
    }
    return out;
}

void write_text(const fs::path& p, const std::string& content) {
    make_parent(p);
    std::ofstream out(p, std::ios::binary);
    if (!out) {
        throw std::runtime_error("cannot create " + p.string());
    }
    out << content;
    out.close();
    fileem::bdd::hide_dot_names(p);
}

void make_folder(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p, ec);
    if (ec) {
        throw std::runtime_error("cannot create folder " + p.string() + ": " + ec.message());
    }
    fileem::bdd::hide_dot_names(p);
}

void set_attribute(const fs::path& p, unsigned long flag) {
#ifdef _WIN32
    const DWORD current = GetFileAttributesW(p.c_str());
    if (current == INVALID_FILE_ATTRIBUTES || !SetFileAttributesW(p.c_str(), current | flag)) {
        throw std::runtime_error("cannot set the attribute of " + p.string());
    }
#else
    (void)p;
    (void)flag;
    throw fileem::bdd::SkipScenario{"Windows file attributes"};
#endif
}

const fileem::bdd::Step folder_step("a folder {string}",
                                    [](World& w, const StepArgs& a) { make_folder(w.path(a.str(0))); });

const fileem::bdd::Step file_text_step("a file {string} containing {string}",
                                       [](World& w, const StepArgs& a) { write_text(w.path(a.str(0)), a.str(1)); });

const fileem::bdd::Step file_size_step("a file {string} of {int} bytes", [](World& w, const StepArgs& a) {
    write_text(w.path(a.str(0)), std::string(static_cast<std::size_t>(a.integer(1)), 'x'));
});

const fileem::bdd::Step file_time_step("a file {string} of {int} bytes modified at {int} ms since the epoch",
                                       [](World& w, const StepArgs& a) {
                                           const fs::path p = w.path(a.str(0));
                                           write_text(p, std::string(static_cast<std::size_t>(a.integer(1)), 'x'));
                                           // milliseconds, not FileTime's nanoseconds: those overflow on the way to
                                           // MSVC's file clock epoch (1601); clock_cast: that clock has no from_sys
                                           const std::chrono::sys_time<std::chrono::milliseconds> when{
                                               std::chrono::milliseconds(std::stoll(a.str(2)))};
                                           fs::last_write_time(p, std::chrono::time_point_cast<fs::file_time_type::duration>(
                                                                      std::chrono::clock_cast<fs::file_time_type::clock>(when)));
                                       });

const fileem::bdd::Step files_step("the files:", [](World& w, const StepArgs& a) {
    if (a.table == nullptr || a.table->empty()) {
        throw std::runtime_error("the files: needs a table");
    }
    for (std::size_t row = 1; row < a.table->size(); ++row) {
        const auto& cells = (*a.table)[row];
        const std::string& path = cells.at(0);
        const std::string content = cells.size() > 1 ? cells[1] : "";
        if (!path.empty() && path.back() == '/') {
            make_folder(w.path(path));
        } else {
            write_text(w.path(path), expand_content(content));
        }
    }
});

const fileem::bdd::Step link_step("a link {string} to {string}", [](World& w, const StepArgs& a) {
    const fs::path link = w.path(a.str(0));
    // "../x" and "./x" are kept as written, a relative link read from the link's own folder; any
    // other target names a path below <tmp> and the link points at its absolute form
    const std::string& text = a.str(1);
    const bool relative = text.rfind("../", 0) == 0 || text.rfind("./", 0) == 0;
    const fs::path target = relative ? fs::path(text) : w.path(text);
    make_parent(link);
    std::error_code ec;
    if (fs::is_directory(relative ? link.parent_path() / target : target, ec)) {
        fs::create_directory_symlink(target, link, ec);
    } else {
        fs::create_symlink(target, link, ec);
    }
    if (ec) {
        throw fileem::bdd::SkipScenario{"the OS refuses symbolic links: " + ec.message()};
    }
});

const fileem::bdd::Step hidden_file_step("a file {string} containing {string} with the hidden attribute",
                                         [](World& w, const StepArgs& a) {
                                             const fs::path p = w.path(a.str(0));
                                             write_text(p, a.str(1));
                                             set_attribute(p, 0x2);  // FILE_ATTRIBUTE_HIDDEN
                                         });

const fileem::bdd::Step read_only_file_step("a file {string} containing {string} with the read-only attribute",
                                            [](World& w, const StepArgs& a) {
                                                const fs::path p = w.path(a.str(0));
                                                write_text(p, a.str(1));
                                                set_attribute(p, 0x1);  // FILE_ATTRIBUTE_READONLY
                                            });

}  // namespace
