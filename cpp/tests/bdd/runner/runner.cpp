#include "runner.h"

#include <exception>
#include <iostream>
#include <vector>

#include "gherkin.h"
#include "steps.h"
#include "world.h"

namespace fileem::bdd {

namespace {

enum class Outcome { Passed, Failed, Pending, Skipped };

struct Result {
    Outcome outcome = Outcome::Passed;
    std::string message;
};

constexpr bool on_windows() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

/// Why this scenario never runs on this machine; empty when it runs.
std::string skip_reason(const gherkin::Scenario& s) {
    if (s.has_tag("@manual")) {
        return "@manual";
    }
    if (on_windows() ? s.has_tag("@linux") : s.has_tag("@windows")) {
        return on_windows() ? "@linux scenario" : "@windows scenario";
    }
    return {};
}

Result run_scenario(const gherkin::Scenario& scenario, bool undefined_fails) {
    Result result;
    std::vector<std::string> undefined;
    World world;
    world.set_scenario_milestone(scenario.milestone());
    bool stopped = false;  // after the first failing/undefined step the rest is not run
    for (const auto& step : scenario.steps) {
        std::vector<std::string> captures;
        const StepDefinition* def = nullptr;
        try {
            def = StepRegistry::instance().find(step.text, captures);
        } catch (const std::exception& e) {
            result = {Outcome::Failed, std::string(e.what()) + " (line " + std::to_string(step.line) + ")"};
            return result;
        }
        if (def == nullptr) {
            undefined.push_back(step.keyword + " " + step.text);
            stopped = true;
            continue;
        }
        if (stopped) {
            continue;
        }
        StepArgs args;
        args.args = std::move(captures);
        args.table = step.table.empty() ? nullptr : &step.table;
        args.doc_string = step.has_doc_string ? &step.doc_string : nullptr;
        try {
            def->fn(world, args);
        } catch (const SkipScenario& skip) {
            return {Outcome::Skipped, skip.reason};
        } catch (const UndefinedScenario& undef) {
            return {undefined_fails ? Outcome::Failed : Outcome::Pending, "undefined step: " + undef.reason};
        } catch (const std::exception& e) {
            return {Outcome::Failed, "line " + std::to_string(step.line) + ": " + step.keyword + " " + step.text +
                                         "\n      " + e.what()};
        } catch (...) {
            return {Outcome::Failed,
                    "line " + std::to_string(step.line) + ": " + step.text + "\n      unknown exception"};
        }
    }
    if (!undefined.empty()) {
        result.outcome = undefined_fails ? Outcome::Failed : Outcome::Pending;
        result.message = "undefined step: " + undefined.front();
    }
    return result;
}

}  // namespace

int run(const Options& options) {
    namespace fs = std::filesystem;
    std::vector<gherkin::Feature> features;
    int parse_errors = 0;
    for (const auto& file : gherkin::find_features(options.features)) {
        const std::string rel = fs::relative(file, options.features).generic_string();
        try {
            gherkin::Feature f = gherkin::parse_feature(file);
            f.file = rel;
            for (auto& s : f.scenarios) {
                s.file = rel;
            }
            features.push_back(std::move(f));
        } catch (const std::exception& e) {
            std::cerr << "PARSE ERROR " << e.what() << "\n";
            ++parse_errors;
        }
    }

    int passed = 0;
    int failed = 0;
    int pending = 0;
    int skipped = 0;
    int total = 0;
    std::vector<std::string> failures;
    for (const auto& feature : features) {
        if (!options.feature_filter.empty() && feature.file.find(options.feature_filter) == std::string::npos &&
            feature.name.find(options.feature_filter) == std::string::npos) {
            continue;
        }
        for (const auto& scenario : feature.scenarios) {
            if (!options.scenario_filter.empty() && scenario.name.find(options.scenario_filter) == std::string::npos) {
                continue;
            }
            const bool finished = scenario.milestone() <= options.milestone;
            if ((options.select == Select::Finished && !finished) || (options.select == Select::Open && finished)) {
                continue;
            }
            ++total;
            Result r;
            const std::string why = skip_reason(scenario);
            if (!why.empty()) {
                r = {Outcome::Skipped, why};
            } else {
                if (options.trace) {
                    std::cout << "RUNNING " << scenario.file << ":" << scenario.line << " " << scenario.name
                              << std::endl;
                }
                r = run_scenario(scenario, /*undefined_fails=*/options.select == Select::Finished);
            }
            switch (r.outcome) {
                case Outcome::Passed:
                    ++passed;
                    break;
                case Outcome::Failed:
                    ++failed;
                    break;
                case Outcome::Pending:
                    ++pending;
                    break;
                case Outcome::Skipped:
                    ++skipped;
                    break;
            }
            static const char* const labels[] = {"PASSED ", "FAILED ", "PENDING", "SKIPPED"};
            const std::string where = scenario.file + ":" + std::to_string(scenario.line) + " " + scenario.name;
            if (options.verbose || r.outcome == Outcome::Failed) {
                std::cout << labels[static_cast<int>(r.outcome)] << " " << where;
                if (!r.message.empty()) {
                    std::cout << "\n      " << r.message;
                }
                std::cout << "\n";
            }
            if (r.outcome == Outcome::Failed) {
                failures.push_back(where);
            }
        }
    }

    const char* mode = options.select == Select::Finished ? "finished milestones (blocking)"
                       : options.select == Select::Open   ? "open milestones (report only)"
                                                          : "all";
    std::cout << "\nBDD " << mode << ": milestone <= " << options.milestone << ", " << features.size() << " features, "
              << total << " scenarios: " << passed << " passed, " << failed << " failed, " << pending << " pending, "
              << skipped << " skipped";
    if (parse_errors > 0) {
        std::cout << ", " << parse_errors << " files with parse errors";
    }
    std::cout << "\n";
    if (options.report_only) {
        return parse_errors > 0 ? 1 : 0;  // unparsable features are a bug in the specs: always fail
    }
    return (failed > 0 || parse_errors > 0) ? 1 : 0;
}

}  // namespace fileem::bdd
