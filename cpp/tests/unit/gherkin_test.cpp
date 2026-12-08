#include "gherkin.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <set>

using namespace fileem::gherkin;

namespace {

std::filesystem::path write_feature(const std::string& name, const std::string& text) {
    const auto dir = std::filesystem::temp_directory_path() / "fileem-gherkin-test";
    std::filesystem::create_directories(dir);
    const auto file = dir / name;
    std::ofstream(file, std::ios::binary) << text;
    return file;
}

}  // namespace

TEST_CASE("tags add up: feature, scenario and examples; the highest milestone counts", "[gherkin]") {
    const auto file = write_feature("tags.feature", R"(@M1 @linux
Feature: Tags
  Free text that says Given nothing.

  Background:
    Given a folder "bg"

  @M3 @java:Foo.bar
  Scenario Outline: Outline <x>
    When I do "<x>"
    Then there is:
      | a   | b   |
      | <x> | one \| two |

    @M5
    Examples:
      | x |
      | p |
      | q |

  Scenario: Plain
    Then done
)");
    const Feature f = parse_feature(file);
    REQUIRE(f.scenarios.size() == 3);
    const Scenario& p = f.scenarios[0];
    CHECK(p.name == "Outline p (example 1)");
    CHECK(p.milestone() == 5);
    CHECK(p.has_tag("@linux"));
    CHECK(p.has_tag("@java:Foo.bar"));
    REQUIRE(p.steps.size() == 3);  // the background step first
    CHECK(p.steps[0].text == "a folder \"bg\"");
    CHECK(p.steps[1].text == "I do \"p\"");
    REQUIRE(p.steps[2].table.size() == 2);
    CHECK(p.steps[2].table[1][0] == "p");
    CHECK(p.steps[2].table[1][1] == "one | two");
    CHECK(f.scenarios[1].steps[1].text == "I do \"q\"");
    CHECK(f.scenarios[2].milestone() == 1);
}

TEST_CASE("doc strings and bad files", "[gherkin]") {
    const Feature f = parse_feature(write_feature("doc.feature",
                                                  "@M0\nFeature: Doc\n  Scenario: S\n    Given text:\n      \"\"\"\n   "
                                                  "   line 1\n        line 2\n      \"\"\"\n"));
    REQUIRE(f.scenarios.size() == 1);
    CHECK(f.scenarios[0].steps[0].doc_string == "line 1\n  line 2");
    // blank lines inside are empty lines of the text, also first and last (they crashed the parser, 2026-12-08)
    const Feature blank = parse_feature(write_feature("blank.feature",
                                                      "@M0\nFeature: Doc\n  Scenario: S\n    Given text:\n      \"\"\"\n\n"
                                                      "      a\tb\n\n      c\n\n      \"\"\"\n"));
    CHECK(blank.scenarios[0].steps[0].doc_string == "\na\tb\n\nc\n");

    CHECK_THROWS(parse_feature(write_feature("bad.feature", "Feature: Bad\n  Scenario: Empty\n")));
    CHECK_THROWS(parse_feature(write_feature("bad2.feature", "Feature: Bad\n  Scenario Outline: O\n    Given x\n")));
}

TEST_CASE("every feature file in spec/features parses", "[gherkin]") {
    const auto files = find_features(std::filesystem::path(FILEEM_REPO_ROOT) / "spec" / "features");
    REQUIRE(files.size() > 20);
    std::set<std::string> definitions;  // an outline counts once, however many examples it has
    std::size_t runnable = 0;
    for (const auto& file : files) {
        const Feature f = parse_feature(file);
        runnable += f.scenarios.size();
        for (const auto& s : f.scenarios) {
            definitions.insert(s.file + ":" + std::to_string(s.line));
            CHECK(s.milestone() >= 0);
        }
    }
    // what spec/check_coverage.py counts (376 from the Java app), plus the C++-only preview_text_check.feature (6) and
    // preview_documents_and_tools.feature (7)
    CHECK(definitions.size() == 389);
    CHECK(runnable >= definitions.size());
}
