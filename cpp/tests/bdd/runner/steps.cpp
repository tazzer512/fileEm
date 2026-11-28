#include "steps.h"

namespace fileem::bdd {

namespace {

std::string to_regex(const std::string& pattern, std::vector<bool>& strings) {
    if (pattern.size() > 1 && pattern.front() == '^') {
        return pattern;  // raw regex
    }
    std::string re = "^";
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        if (c == '{') {
            const auto close = pattern.find('}', i);
            if (close == std::string::npos) {
                throw std::logic_error("unclosed { in step pattern: " + pattern);
            }
            const std::string kind = pattern.substr(i + 1, close - i - 1);
            strings.push_back(kind == "string");
            if (kind == "string") {
                re += "\"((?:[^\"\\\\]|\\\\.)*)\"";  // a quote inside is written \"
            } else if (kind == "int") {
                re += "(-?[0-9]+)";
            } else if (kind == "float") {
                re += "(-?[0-9]+(?:\\.[0-9]+)?)";
            } else if (kind == "word") {
                re += "([^\\s]+)";
            } else if (kind.empty()) {
                re += "(.*)";
            } else {
                throw std::logic_error("unknown parameter type {" + kind + "} in step pattern: " + pattern);
            }
            i = close;
        } else if (std::string("\\^$.|?*+()[]").find(c) != std::string::npos) {
            re += '\\';
            re += c;
        } else {
            re += c;
        }
    }
    return re + "$";
}

std::string unescape(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == '"' || s[i + 1] == '\\')) {
            ++i;
        }
        out += s[i];
    }
    return out;
}

}  // namespace

Step::Step(const std::string& pattern, StepFn fn) {
    StepRegistry::instance().add(pattern, std::move(fn));
}

StepRegistry& StepRegistry::instance() {
    static StepRegistry registry;
    return registry;
}

void StepRegistry::add(const std::string& pattern, StepFn fn) {
    std::vector<bool> strings;
    std::regex re(to_regex(pattern, strings));
    defs_.push_back({pattern, std::move(re), std::move(fn), std::move(strings)});
}

const StepDefinition* StepRegistry::find(const std::string& text, std::vector<std::string>& captures) const {
    const StepDefinition* found = nullptr;
    for (const auto& def : defs_) {
        std::smatch m;
        if (std::regex_match(text, m, def.regex)) {
            if (found != nullptr) {
                throw std::runtime_error("ambiguous step \"" + text + "\": \"" + found->pattern + "\" and \"" +
                                         def.pattern + "\"");
            }
            found = &def;
            captures.assign(m.begin() + 1, m.end());
            for (std::size_t i = 0; i < captures.size() && i < def.strings.size(); ++i) {
                if (def.strings[i]) {
                    captures[i] = unescape(captures[i]);
                }
            }
        }
    }
    return found;
}

}  // namespace fileem::bdd
