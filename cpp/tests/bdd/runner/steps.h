#pragma once
// Step definitions: a cucumber-expression-like pattern ({string} = "quoted text", {int}, {float},
// {word}, {} = anything) or a raw regex ("^...$") bound to a function.

#include <functional>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

#include "gherkin.h"

namespace fileem::bdd {

class World;

struct StepArgs {
    std::vector<std::string> args;          // the captured parameters, in order
    const gherkin::Table* table = nullptr;  // header row included; null without a table
    const std::string* doc_string = nullptr;

    const std::string& str(std::size_t i) const { return args.at(i); }
    /// 32 bits on Windows: parse bigger numbers (milliseconds since the epoch) with std::stoll(str(i)).
    long integer(std::size_t i) const { return std::stol(args.at(i)); }
};

using StepFn = std::function<void(World&, const StepArgs&)>;

struct StepDefinition {
    std::string pattern;
    std::regex regex;
    StepFn fn;
    /// Per capture group: a {string}, whose \" and \\ are unescaped (Cucumber's rule).
    std::vector<bool> strings;
};

/// Registers at static-initialisation time: `static fileem::bdd::Step s("a file {string}", [](World& w, const StepArgs&
/// a) {...});`
class Step {
public:
    Step(const std::string& pattern, StepFn fn);
};

class StepRegistry {
public:
    static StepRegistry& instance();
    void add(const std::string& pattern, StepFn fn);
    /// The one definition matching `text`; null when none; throws std::runtime_error when ambiguous.
    const StepDefinition* find(const std::string& text, std::vector<std::string>& captures) const;
    std::size_t size() const { return defs_.size(); }

private:
    std::vector<StepDefinition> defs_;
};

}  // namespace fileem::bdd
