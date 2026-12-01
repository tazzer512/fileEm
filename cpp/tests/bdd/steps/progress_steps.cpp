// Steps of spec/features/core/progress_estimates.feature (time-left estimates, the detail line).
#include <charconv>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

#include "core/eta.h"
#include "core/chars.h"
#include "core/progress_line.h"
#include "steps.h"
#include "world.h"

namespace {

using fileem::Eta;
using fileem::bdd::StepArgs;
using fileem::bdd::World;

constexpr std::int64_t kSecond = 1'000'000'000;
constexpr std::int64_t kMb = std::int64_t{1} << 20;

// The fake clock of the scenario: seconds since the start, and what was done so far.
struct State {
    Eta eta;
    std::int64_t now = 0;        // s
    std::int64_t done = 0;       // bytes
    std::int64_t last_step = 0;  // bytes per second of the last feeding
};

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// Locale independent (Qt sets the user's locale, where "0.25" would read as 0).
double parse_double(const std::string& text) {
    double value = 0;
    const auto result = fileem::chars::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size()) {
        throw std::runtime_error("not a number: " + text);
    }
    return value;
}

void sample(State& s) {
    s.eta.sample(s.now * kSecond, s.done);
}

// One sample per second at `mb` MB/s for `seconds` seconds.
void feed(State& s, std::int64_t mb, std::int64_t seconds) {
    s.last_step = mb * kMb;
    for (std::int64_t i = 0; i < seconds; ++i) {
        ++s.now;
        s.done += s.last_step;
        sample(s);
    }
}

void measure(State& s, std::int64_t mb, std::int64_t seconds) {
    s.eta.reset();
    s.now = 0;
    s.done = 0;
    sample(s);
    feed(s, mb, seconds);
}

const fileem::bdd::Step started_step("an estimate started at {int} s", [](World& w, const StepArgs& a) {
    auto& s = w.state<State>();
    s.eta.reset();
    s.now = a.integer(0);
    s.done = 0;
    sample(s);
});

const fileem::bdd::Step done_after_step("{int} MB are done after {int} s", [](World& w, const StepArgs& a) {
    auto& s = w.state<State>();
    s.now = a.integer(1);
    s.last_step = a.integer(0) * kMb;
    s.done += s.last_step;
    sample(s);
});

const fileem::bdd::Step every_second_step("{int} MB are done every second for {int} s",
                                          [](World& w, const StepArgs& a) {
                                              feed(w.state<State>(), a.integer(0), a.integer(1));
                                          });

const fileem::bdd::Step no_time_step("there is no time left for a {int} MB job", [](World& w, const StepArgs& a) {
    const auto left = w.state<State>().eta.seconds_left(a.integer(0) * kMb);
    expect(left == -1, "there are " + std::to_string(left) + " s left");
});

// After one second of measuring there is no estimate yet (the scenario's first step); the rate
// shows once the same speed went on for one more second, which this step lets pass.
const fileem::bdd::Step rate_positive_step("the rate is above zero", [](World& w, const StepArgs&) {
    auto& s = w.state<State>();
    ++s.now;
    s.done += s.last_step;
    sample(s);
    expect(s.eta.rate() > 0, "the rate is " + std::to_string(s.eta.rate()));
});

const fileem::bdd::Step rate_step("the rate is {int} MB/s", [](World& w, const StepArgs& a) {
    const double rate = w.state<State>().eta.rate();
    expect(std::abs(rate - static_cast<double>(a.integer(0) * kMb)) <= 1, "the rate is " + std::to_string(rate));
});

const fileem::bdd::Step seconds_left_step("{int} s are left of a {int} MB job", [](World& w, const StepArgs& a) {
    const auto left = w.state<State>().eta.seconds_left(a.integer(1) * kMb);
    expect(left == a.integer(0), "there are " + std::to_string(left) + " s left");
});

const fileem::bdd::Step measuring_step("an estimate measuring {int} MB/s for {int} s", [](World& w, const StepArgs& a) {
    measure(w.state<State>(), a.integer(0), a.integer(1));
});

const fileem::bdd::Step drop_step("the speed drops to {int} MB/s for {int} s", [](World& w, const StepArgs& a) {
    feed(w.state<State>(), a.integer(0), a.integer(1));
});

const fileem::bdd::Step rate_about_step("the rate is about {int} MB/s", [](World& w, const StepArgs& a) {
    const double rate = w.state<State>().eta.rate();
    const auto expected = static_cast<double>(a.integer(0) * kMb);
    expect(std::abs(rate - expected) <= expected * 0.15, "the rate is " + std::to_string(rate));
});

const fileem::bdd::Step left_about_step("about {int} s are left for {int} MB more", [](World& w, const StepArgs& a) {
    auto& s = w.state<State>();
    const auto left = s.eta.seconds_left(s.done + a.integer(1) * kMb);
    expect(std::abs(left - a.integer(0)) <= 10, "there are " + std::to_string(left) + " s left");
});

const fileem::bdd::Step pause_step("the estimate is reset for a pause of {int} s and progress resumes at {int} MB/s",
                                   [](World& w, const StepArgs& a) {
                                       auto& s = w.state<State>();
                                       s.eta.reset();
                                       s.now += a.integer(0);
                                       s.last_step = a.integer(1) * kMb;
                                       s.done += s.last_step;
                                       sample(s);
                                   });

const fileem::bdd::Step resumed_step("there is no time left right after resuming", [](World& w, const StepArgs&) {
    const auto left = w.state<State>().eta.seconds_left(200 * kMb);
    expect(left == -1, "there are " + std::to_string(left) + " s left");
});

const fileem::bdd::Step later_rate_step("after {int} s the rate is {int} MB/s again", [](World& w, const StepArgs& a) {
    auto& s = w.state<State>();
    const std::int64_t mb = a.integer(1);
    feed(s, mb, a.integer(0));
    expect(std::abs(s.eta.rate() - static_cast<double>(mb * kMb)) <= 1, "the rate is " + std::to_string(s.eta.rate()));
});

const fileem::bdd::Step formatted_empty_step("the formatted time left is {string}", [](World& w, const StepArgs& a) {
    const auto text = Eta::format(w.state<State>().eta.seconds_left(100 * kMb));
    expect(text == a.str(0), "the time left reads \"" + text + "\"");
});

const fileem::bdd::Step wording_step("{int} seconds left is shown as {string}", [](World&, const StepArgs& a) {
    const auto text = Eta::format(a.integer(0));
    expect(text == a.str(1), "\"" + text + "\" instead of \"" + a.str(1) + "\"");
});

const fileem::bdd::Step detail_step(
    "the detail line for fraction {float}, done {int}, total {int}, {word}, {word}, estimate {string} is {string}",
    [](World&, const StepArgs& a) {
        const bool bytes = a.str(3) == "bytes";
        if (!bytes && a.str(3) != "items") {
            throw std::runtime_error("unknown unit " + a.str(3));
        }
        const bool paused = a.str(4) == "paused";
        if (!paused && a.str(4) != "running") {
            throw std::runtime_error("unknown state " + a.str(4));
        }
        const auto text = fileem::progress_line::detail_text(parse_double(a.str(0)), a.integer(1), a.integer(2), bytes,
                                                             paused, a.str(5));
        expect(text == a.str(6), "\"" + text + "\" instead of \"" + a.str(6) + "\"");
    });

}  // namespace
