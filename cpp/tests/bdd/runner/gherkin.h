#pragma once
// A small Gherkin parser for the subset spec/features uses: Feature, Background, Scenario,
// Scenario Outline + Examples, data tables, doc strings, tags, comments. Qt-free.

#include <filesystem>
#include <string>
#include <vector>

namespace fileem::gherkin {

using Table = std::vector<std::vector<std::string>>;  // rows of cells, header row included

struct Step {
    std::string keyword;  // "Given", "When", "Then", "And", "But" or "*"
    std::string text;
    Table table;
    std::string doc_string;
    bool has_doc_string = false;
    int line = 0;
};

/// One runnable scenario: outlines are already expanded, the background steps are prepended and
/// the tags are the feature's, the scenario's and (for outlines) the examples block's.
struct Scenario {
    std::string feature;
    std::string name;
    std::string file;
    int line = 0;
    std::vector<std::string> tags;  // with the leading '@'
    std::vector<Step> steps;

    bool has_tag(const std::string& tag) const;
    /// The highest @M<n> tag, -1 when there is none.
    int milestone() const;
};

struct Feature {
    std::string name;
    std::string file;
    std::vector<Scenario> scenarios;
};

/// Parses one feature file; throws std::runtime_error ("file:line: message") on bad syntax.
Feature parse_feature(const std::filesystem::path& file);

/// All *.feature files below `dir`, sorted by path.
std::vector<std::filesystem::path> find_features(const std::filesystem::path& dir);

}  // namespace fileem::gherkin
