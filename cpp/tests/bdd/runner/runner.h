#pragma once

#include <filesystem>
#include <string>

namespace fileem::bdd {

enum class Select { Finished, Open, All };

struct Options {
    std::filesystem::path features;
    int milestone = 0;            // scenarios with a highest @M tag <= this belong to finished milestones
    Select select = Select::All;  // finished: blocking (undefined steps fail); open: the rest
    bool report_only = false;     // always exit 0 (the non-blocking pending report)
    bool verbose = false;         // one line per scenario
    bool trace = false;  // names each scenario before it runs (a crash then shows which one)
    std::string feature_filter;   // substring of the feature file path or feature name
    std::string scenario_filter;  // substring of the scenario name
};

/// Parses and runs the selected scenarios, prints the report; returns the process exit code.
int run(const Options& options);

}  // namespace fileem::bdd
