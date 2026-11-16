// Port of FormatsTest (the digit group separator is fixed to the US one).
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>

#include "core/formats.h"

using namespace fileem;

TEST_CASE("sizesUseBinaryUnitsWithThreeSignificantDigits", "[formats]") {
    CHECK(formats::size(-1) == "");
    CHECK(formats::size(0) == "0 bytes");
    CHECK(formats::size(1) == "1 byte");
    CHECK(formats::size(1023) == "1023 bytes");
    CHECK(formats::size(1024) == "1.00 KB");
    CHECK(formats::size(1536) == "1.50 KB");
    CHECK(formats::size(10 * 1024) == "10.0 KB");
    CHECK(formats::size(100 * 1024) == "100 KB");
    CHECK(formats::size(std::int64_t{1} << 20) == "1.00 MB");
    CHECK(formats::size(std::int64_t{1} << 30) == "1.00 GB");
    CHECK(formats::size(std::numeric_limits<std::int64_t>::max()) == "8.00 EB");
}

TEST_CASE("sizes round half up like Java's String.format", "[formats]") {
    CHECK(formats::size(1152) == "1.13 KB");   // 1.125 exactly
    CHECK(formats::size(10 * 1024 + 51) == "10.0 KB");
    CHECK(formats::size(102 * 1024 - 1) == "102 KB");  // 101.999 rounds up to 102
}

TEST_CASE("exactAndCountUseGrouping", "[formats]") {
    CHECK(formats::exact(1'234'567) == "1,234,567 bytes");
    CHECK(formats::count(1000) == "1,000");
    CHECK(formats::count(999) == "999");
    CHECK(formats::count(-1234567) == "-1,234,567");
    CHECK(formats::size_with_exact(1'234'567) == "1.18 MB (1,234,567 bytes)");
    CHECK(formats::size_with_exact(12) == "12 bytes");
}

TEST_CASE("datesHandleNull", "[formats]") {
    CHECK(formats::date(std::nullopt) == "");
    CHECK(formats::date_long(std::nullopt) == "");
    const std::optional<FileTime> epoch = FileTime{};
    CHECK_FALSE(formats::date(epoch).empty());
    CHECK_FALSE(formats::date_long(epoch).empty());
}
