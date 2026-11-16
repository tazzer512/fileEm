// Steps of spec/features/core/natural_order_and_formats.feature.
#include <algorithm>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/formats.h"
#include "core/natural_order.h"
#include "steps.h"
#include "world.h"

namespace {

using fileem::bdd::StepArgs;
using fileem::bdd::World;
namespace natural_order = fileem::natural_order;

struct State {
    std::vector<std::string> sorted;
    std::vector<std::string> samples;
};

std::vector<std::string> split_names(const std::string& list) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= list.size()) {
        const auto sep = list.find(", ", start);
        out.push_back(list.substr(start, sep == std::string::npos ? std::string::npos : sep - start));
        if (sep == std::string::npos) {
            break;
        }
        start = sep + 2;
    }
    return out;
}

std::string join(const std::vector<std::string>& names) {
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i) {
        out += (i > 0 ? ", " : "") + names[i];
    }
    return out;
}

void expect_equal(const std::string& actual, const std::string& expected, const std::string& what) {
    if (actual != expected) {
        throw std::runtime_error(what + ": expected \"" + expected + "\" but got \"" + actual + "\"");
    }
}

int sign(int v) {
    return (v > 0) - (v < 0);
}

const fileem::bdd::Step sort_step("I sort the names {string} naturally", [](World& w, const StepArgs& a) {
    auto names = split_names(a.str(0));
    std::sort(names.begin(), names.end(), natural_order::Less{});
    w.state<State>().sorted = names;
});

const fileem::bdd::Step order_step("the order is {string}", [](World& w, const StepArgs& a) {
    expect_equal(join(w.state<State>().sorted), a.str(0), "order");
});

const fileem::bdd::Step before_step("{string} sorts before {string}", [](World&, const StepArgs& a) {
    if (natural_order::compare(a.str(0), a.str(1)) >= 0) {
        throw std::runtime_error("\"" + a.str(0) + "\" does not sort before \"" + a.str(1) + "\"");
    }
});

const fileem::bdd::Step equal_step("{string} compares equal to {string}", [](World&, const StepArgs& a) {
    if (natural_order::compare(a.str(0), a.str(1)) != 0) {
        throw std::runtime_error("\"" + a.str(0) + "\" and \"" + a.str(1) + "\" do not compare equal");
    }
});

const fileem::bdd::Step mix_step("a mix of names with digits, case variants, leading zeros and empty strings",
                                 [](World& w, const StepArgs&) {
                                     std::mt19937 rng(42);
                                     const std::string alphabet = "aAbB019 ._-";
                                     auto& samples = w.state<State>().samples;
                                     samples = {"", "", "0", "00", "a0", "A00", "a000", "a1", "a01", "A1"};
                                     for (int i = 0; i < 300; ++i) {
                                         std::string s;
                                         for (int j = static_cast<int>(rng() % 8); j > 0; --j) {
                                             s += alphabet[rng() % alphabet.size()];
                                         }
                                         samples.push_back(s);
                                     }
                                 });

const fileem::bdd::Step opposite_step("comparing any two names in both directions gives opposite signs",
                                      [](World& w, const StepArgs&) {
                                          const auto& samples = w.state<State>().samples;
                                          for (const auto& a : samples) {
                                              for (const auto& b : samples) {
                                                  if (sign(natural_order::compare(a, b)) !=
                                                      -sign(natural_order::compare(b, a))) {
                                                      throw std::runtime_error("inconsistent: \"" + a + "\" vs \"" + b + "\"");
                                                  }
                                              }
                                          }
                                          auto sorted = samples;
                                          std::sort(sorted.begin(), sorted.end(), natural_order::Less{});
                                      });

const fileem::bdd::Step identical_step("only identical strings compare equal", [](World& w, const StepArgs&) {
    const auto& samples = w.state<State>().samples;
    for (const auto& a : samples) {
        for (const auto& b : samples) {
            if (natural_order::compare(a, b) == 0 && a != b) {
                throw std::runtime_error("\"" + a + "\" and \"" + b + "\" compare equal");
            }
        }
    }
});

const fileem::bdd::Step size_step("the size {int} is shown as {string}", [](World&, const StepArgs& a) {
    expect_equal(fileem::formats::size(std::stoll(a.str(0))), a.str(1), "size " + a.str(0));
});

const fileem::bdd::Step exact_step("the exact size {int} is shown as {string}", [](World&, const StepArgs& a) {
    expect_equal(fileem::formats::exact(std::stoll(a.str(0))), a.str(1), "exact size");
});

const fileem::bdd::Step count_step("the count {int} is shown as {string}", [](World&, const StepArgs& a) {
    expect_equal(fileem::formats::count(std::stoll(a.str(0))), a.str(1), "count");
});

const fileem::bdd::Step size_exact_step("the size with exact bytes of {int} is shown as {string}",
                                        [](World&, const StepArgs& a) {
                                            expect_equal(fileem::formats::size_with_exact(std::stoll(a.str(0))),
                                                         a.str(1), "size with exact bytes");
                                        });

const fileem::bdd::Step no_date_step("a missing date is shown as {string}", [](World&, const StepArgs& a) {
    expect_equal(fileem::formats::date(std::nullopt), a.str(0), "short date");
    expect_equal(fileem::formats::date_long(std::nullopt), a.str(0), "long date");
});

const fileem::bdd::Step epoch_step("the epoch is shown as a non-empty short date and a non-empty long date",
                                   [](World&, const StepArgs&) {
                                       const std::optional<fileem::FileTime> epoch = fileem::FileTime{};
                                       if (fileem::formats::date(epoch).empty() || fileem::formats::date_long(epoch).empty()) {
                                           throw std::runtime_error("the epoch has no date");
                                       }
                                   });

}  // namespace
