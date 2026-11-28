// core/theme (M15, Java's ThemeTest and the Rust port's theme.rs tests): ids, sheet names, the colour and token parsing,
// and the real theme files in src/ui/themes (every token defined in both modes, readable text).
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/theme.h"

using namespace fileem;
namespace fs = std::filesystem;

namespace {

std::string read(const std::string& name) {
    std::ifstream in(fs::path(FILEEM_REPO_ROOT) / "cpp" / "src" / "ui" / "themes" / name, std::ios::binary);
    REQUIRE(in);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

}  // namespace

TEST_CASE("theme ids round-trip, and unknown or missing ones are Classic", "[theme]") {
    for (theme::Family f : theme::kFamilies) {
        CHECK(theme::by_id(theme::id(f)) == f);
    }
    CHECK(theme::by_id("nope") == theme::Family::Classic);
    CHECK(theme::by_id("") == theme::Family::Classic);
    CHECK(theme::by_id("Windows") == theme::Family::Classic);  // ids are exact, like the Java app's
    CHECK(theme::label(theme::Family::Adwaita) == "Adwaita (GNOME)");
    CHECK(theme::label(theme::Family::Windows) == "Windows 11");
}

TEST_CASE("Classic adds no sheets; the others a shape sheet and a colour sheet per mode", "[theme]") {
    CHECK(theme::sheets(theme::Family::Classic, false).empty());
    CHECK(theme::sheets(theme::Family::Classic, true).empty());
    CHECK(theme::sheets(theme::Family::Aurora, false) == std::vector<std::string>{"aurora.qss", "aurora-light.colors"});
    CHECK(theme::sheets(theme::Family::Aurora, true) == std::vector<std::string>{"aurora.qss", "aurora-dark.colors"});
}

TEST_CASE("colours parse as hex, rgb, rgba and gradients (their first stop)", "[theme]") {
    CHECK(theme::parse_color("#0a64E1") == theme::Rgba{10, 100, 225, 1.0});
    CHECK(theme::parse_color(" #fff ") == theme::Rgba{255, 255, 255, 1.0});
    CHECK(theme::parse_color("rgb(1, 2, 3)") == theme::Rgba{1, 2, 3, 1.0});
    CHECK(theme::parse_color("rgba(53, 132, 228, 0.15)") == theme::Rgba{53, 132, 228, 0.15});
    CHECK(theme::parse_color("qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0, stop: 0 #ff7a59, stop: 1 #14b8a6)") ==
          theme::Rgba{255, 122, 89, 1.0});
    CHECK(theme::parse_color("qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0, stop: 0 rgba(1, 2, 3, 0.5), stop: 1 #000)") ==
          theme::Rgba{1, 2, 3, 0.5});
    for (const char* bad : {"", "#12", "#gggggg", "rgb(1, 2)", "rgba(1, 2, 3)", "rgb(300, 0, 0)", "rgba(0, 0, 0, 2)",
                            "red", "rgb(1, 2, 3", "qlineargradient(x1: 0)"}) {
        INFO(bad);
        CHECK_FALSE(theme::parse_color(bad).has_value());
    }
}

TEST_CASE("colour sheets: comments and blank lines skipped, bad lines reported", "[theme]") {
    std::vector<std::string> errors;
    const auto colors = theme::parse_colors(
        "/* a comment\n   over two lines */\ntext: #111111;\n\n// a line comment\nbase: rgba(0, 0, 0, 0.5)\n"
        "nonsense\nbad: blue;\n bad name: #fff;\n",
        &errors);
    CHECK(colors == std::map<std::string, std::string>{{"text", "#111111"}, {"base", "rgba(0, 0, 0, 0.5)"}});
    REQUIRE(errors.size() == 3);
    CHECK(errors[0].find("nonsense") != std::string::npos);
}

TEST_CASE("tokens are found and filled; missing ones are reported and left", "[theme]") {
    const std::string sheet = "QWidget { color: @text; background: @base-2; } /* mail@ */";
    CHECK(theme::tokens_used(sheet) == std::set<std::string>{"text", "base-2"});
    std::set<std::string> missing;
    CHECK(theme::fill(sheet, {{"text", "#000"}}, &missing) == "QWidget { color: #000; background: @base-2; } /* mail@ */");
    CHECK(missing == std::set<std::string>{"base-2"});
}

TEST_CASE("colours mix and contrast like WCAG", "[theme]") {
    const theme::Rgba white{255, 255, 255, 1.0};
    const theme::Rgba black{0, 0, 0, 1.0};
    CHECK(theme::over(theme::Rgba{0, 0, 0, 0.5}, white) == theme::Rgba{128, 128, 128, 1.0});
    CHECK(theme::contrast(black, white) > 20.99);
    CHECK(theme::contrast(white, white) < 1.0001);
    // a failing pair is reported (the positive control of the check below)
    std::map<std::string, std::string> grey;
    for (const auto& [fg, bg] : theme::text_pairs()) {
        grey[fg] = "#999999";
        grey[bg] = "#aaaaaa";
    }
    CHECK_FALSE(theme::low_contrast(grey, false, 4.5).empty());
    CHECK(theme::low_contrast({}, false, 4.5).size() == theme::text_pairs().size());  // all missing
}

TEST_CASE("the theme files: both modes define every token the shapes use, and text is readable", "[theme]") {
    for (theme::Family f : theme::kFamilies) {
        if (f == theme::Family::Classic) {
            continue;
        }
        const auto shapes = read(theme::sheets(f, false)[0]);
        const auto used = theme::tokens_used(shapes);
        CHECK_FALSE(used.empty());
        std::set<std::string> keys[2];
        for (const bool dark : {false, true}) {
            INFO(std::string(theme::id(f)) + (dark ? " dark" : " light"));
            std::vector<std::string> errors;
            const auto colors = theme::parse_colors(read(theme::sheets(f, dark)[1]), &errors);
            CHECK(errors.empty());
            std::set<std::string> missing;
            const std::string filled = theme::fill(shapes, colors, &missing);
            CHECK(missing.empty());
            CHECK(filled.find('@') == std::string::npos);
            CHECK(theme::low_contrast(colors, dark, 4.5).empty());
            for (const auto& [k, v] : colors) {
                keys[dark ? 1 : 0].insert(k);
            }
        }
        CHECK(keys[0] == keys[1]);  // the modes define the same tokens
    }
}
