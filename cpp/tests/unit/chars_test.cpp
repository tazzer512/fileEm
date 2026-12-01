// chars::from_chars must read doubles like std::from_chars on every system (macOS has its own version).
#include "core/chars.h"

#include <catch2/catch_test_macros.hpp>
#include <clocale>
#include <cmath>
#include <string>

using fileem::chars::from_chars;

namespace {

struct Read {
    std::errc ec;
    std::size_t used;
    double value;
};

Read read(const std::string& s) {
    double v = -1;
    const auto r = from_chars(s.data(), s.data() + s.size(), v);
    return {r.ec, static_cast<std::size_t>(r.ptr - s.data()), v};
}

}  // namespace

TEST_CASE("doubles are read like std::from_chars", "[chars]") {
    CHECK(read("1.25").value == 1.25);
    CHECK(read("1.25").used == 4);
    CHECK(read("-0.5").value == -0.5);
    CHECK(read("1e3").value == 1000);
    CHECK(read("1100.0").value == 1100);
    CHECK(read(".5").value == 0.5);
    const Read partial = read("2.5px");
    CHECK(partial.ec == std::errc());
    CHECK(partial.used == 3);
    CHECK(read("0x10").used == 1);  // the "0", not hex
    CHECK(read("0x10").value == 0);
    CHECK(std::isinf(read("inf").value));
    CHECK(std::isnan(read("nan").value));
}

TEST_CASE("what std::from_chars refuses is refused", "[chars]") {
    for (const std::string bad : {"", " 1", "+1", "abc", "-", ".", "e5"}) {
        INFO(bad);
        const Read r = read(bad);
        CHECK(r.ec == std::errc::invalid_argument);
        CHECK(r.used == 0);
        CHECK(r.value == -1);  // left alone
    }
    const Read big = read("1e999");
    CHECK(big.ec == std::errc::result_out_of_range);  // (MSVC's std::from_chars still stores a value then)
}

TEST_CASE("doubles are read the same in a comma-decimal locale", "[chars]") {
    const std::string before = std::setlocale(LC_NUMERIC, nullptr);
    const bool german = std::setlocale(LC_NUMERIC, "de_DE.UTF-8") != nullptr;
    const Read r = read("0.25");
    std::setlocale(LC_NUMERIC, before.c_str());
    if (!german) {
        SKIP("no de_DE locale here");
    }
    CHECK(r.value == 0.25);
    CHECK(r.used == 4);
}
