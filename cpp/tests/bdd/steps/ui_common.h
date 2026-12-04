#pragma once
// Helpers shared by the steps of the UI features (browsing, columns, folder tree).
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/fs_util.h"
#include "driver.h"
#include "steps.h"
#include "ui/file_tab.h"
#include "world.h"

namespace fileem::ui {
class SearchWindow;
}

namespace fileem::bdd::ui_steps {

/// The search window opened last, or null (steps/ui_search_steps.cpp): steps shared with the file list act on it
/// while one is open.
fileem::ui::SearchWindow* current_search(World& w);

inline void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/// A step whose real definition belongs to milestone `needed`, used in a scenario of an earlier one
/// (a feature file is frozen, so its milestone tag can be lower than what one of its steps needs).
/// It skips that scenario with the reason; a scenario of milestone `needed` or later must have the
/// real step, so there the step is undefined (pending, and a failure once that milestone is finished).
[[noreturn]] inline void needs_milestone(World& w, int needed, const std::string& what) {
    if (w.scenario_milestone() < needed) {
        throw SkipScenario{"needs M" + std::to_string(needed) + ": " + what};
    }
    throw UndefinedScenario{"needs " + what};
}

/// Lets a fake eject that is held while it runs go on (steps/ui_bookmarks_eject_steps.cpp; nothing without one).
void release_ejector(World& w);

/// "I click ...": the size buttons ("+", "\xE2\x88\x92") or an item of the shown view; false when it is neither
/// (steps/ui_views_steps.cpp).
bool click_in_view(World& w, const std::string& text);

/// "I click ..." on the preview pane's buttons ("Zoom in", "100%", "Rotate left" ...) while the preview shows; false
/// when the text is none of them (steps/ui_preview_steps.cpp).
bool click_preview_button(World& w, const std::string& text);

/// "a, b, c" -> {"a", "b", "c"} (an empty text is an empty list).
inline std::vector<std::string> split_names(const std::string& text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size() && !text.empty()) {
        const auto comma = text.find(',', start);
        std::string part = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        const auto b = part.find_first_not_of(' ');
        const auto e = part.find_last_not_of(' ');
        out.push_back(b == std::string::npos ? std::string() : part.substr(b, e - b + 1));
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return out;
}

inline std::string join(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& n : names) {
        out += (out.empty() ? "" : ", ") + n;
    }
    return out;
}

/// "f01.txt" and "f50.txt" -> f01.txt, f02.txt ... f50.txt (the first run of digits counts up).
inline std::vector<std::string> expand_range(const std::string& first, const std::string& last) {
    const auto b = first.find_first_of("0123456789");
    if (b == std::string::npos) {
        throw std::runtime_error("no number in \"" + first + "\"");
    }
    const auto e = first.find_first_not_of("0123456789", b);
    const std::string prefix = first.substr(0, b);
    const std::string suffix = e == std::string::npos ? "" : first.substr(e);
    const std::size_t width = (e == std::string::npos ? first.size() : e) - b;
    const int from = std::stoi(first.substr(b, width));
    const auto lb = last.find_first_of("0123456789");
    const int to = std::stoi(last.substr(lb));
    std::vector<std::string> out;
    for (int i = from; i <= to; ++i) {
        std::string digits = std::to_string(i);
        digits.insert(0, width > digits.size() ? width - digits.size() : 0, '0');
        out.push_back(prefix + digits + suffix);
    }
    return out;
}

/// A whole file's bytes (empty when it can't be read).
inline std::string read_whole_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

inline void write_file(const std::filesystem::path& p, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary);
    if (!out) {
        throw std::runtime_error("cannot create " + p.string());
    }
    out << text;
    out.close();
    fileem::bdd::hide_dot_names(p);
}

/// The list's names (the scenario's config folder lives next to `<tmp>`, not in it).
inline std::vector<std::string> visible_list(World& w) {
    return w.app().list_names();
}

/// Shows `dir` in the left tab: the session names it when the app isn't started yet.
inline void show_folder(World& w, const std::filesystem::path& dir) {
    if (!w.app_running()) {
        Driver::edit_session(w.config_dir(), [&](Session& s) {
            s.put("left.tabs", "1");
            s.put("left.selected", "0");
            s.put("left.tab.0", fileem::fs_util::to_utf8(dir));
        });
    }
    Driver& d = w.app();
    if (d.tab().current_dir() != dir) {
        d.tab().navigate_to(dir);
    }
    expect(d.wait_until([&] { return d.tab().current_dir() == dir && !d.tab().navigating(); }),
           "the tab doesn't show " + dir.string());
    d.wait_idle();
}

}  // namespace fileem::bdd::ui_steps
