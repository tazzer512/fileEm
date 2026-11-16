// Port of NaturalOrderTest.
#include "core/natural_order.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <random>
#include <string>
#include <vector>

using fileem::natural_order::compare;

TEST_CASE("comparesDigitRunsNumerically", "[natural_order]") {
    std::vector<std::string> names{"file10.txt", "file2.txt", "file1.txt", "file02.txt", "file100"};
    std::sort(names.begin(), names.end(), fileem::natural_order::Less{});
    // equal numbers with different leading zeros are ordered deterministically by their text
    CHECK(names == std::vector<std::string>{"file1.txt", "file02.txt", "file2.txt", "file10.txt", "file100"});
}

TEST_CASE("ignoresCase", "[natural_order]") {
    CHECK(compare("apple", "Banana") < 0);
    CHECK(compare("Apple", "banana") < 0);
    CHECK(compare("ABC", "abd") < 0);
}

TEST_CASE("shorterPrefixSortsFirstAndEqualIsZero", "[natural_order]") {
    CHECK(compare("abc", "abcd") < 0);
    CHECK(compare("same", "same") == 0);
    CHECK(compare("", "a") < 0);
}

TEST_CASE("handlesHugeNumbersWithoutOverflow", "[natural_order]") {
    CHECK(compare("x99999999999999999999", "x100000000000000000000") < 0);
    // far beyond any integer type
    const std::string nines(500, '9');
    CHECK(compare("n" + nines, "n1" + std::string(500, '0')) < 0);
}

TEST_CASE("isAConsistentComparator", "[natural_order]") {
    const std::string alphabet = "aAbB019 ._-";
    for (const unsigned seed : {42u, 7u, 1234u}) {
        std::mt19937 rng(seed);
        std::vector<std::string> samples;
        for (int i = 0; i < 300; ++i) {
            std::string s;
            for (int j = static_cast<int>(rng() % 8); j > 0; --j) {
                s += alphabet[rng() % alphabet.size()];
            }
            samples.push_back(s);
        }
        const auto sign = [](int v) { return (v > 0) - (v < 0); };
        for (const auto& a : samples) {
            for (const auto& b : samples) {
                INFO(a << " vs " << b);
                REQUIRE(sign(compare(a, b)) == -sign(compare(b, a)));
                if (compare(a, b) == 0) {
                    REQUIRE(a == b);  // only identical strings compare equal
                }
            }
        }
        // transitivity of the strict weak ordering, on a sample of triples
        for (std::size_t i = 0; i + 2 < samples.size(); i += 3) {
            auto t = std::vector<std::string>{samples[i], samples[i + 1], samples[i + 2]};
            std::sort(t.begin(), t.end(), fileem::natural_order::Less{});
            REQUIRE(compare(t[0], t[1]) <= 0);
            REQUIRE(compare(t[1], t[2]) <= 0);
            REQUIRE(compare(t[0], t[2]) <= 0);
        }
        std::sort(samples.begin(), samples.end(), fileem::natural_order::Less{});
        CHECK(std::is_sorted(samples.begin(), samples.end(), fileem::natural_order::Less{}));
    }
}

TEST_CASE("non-ASCII letters fold and undecodable bytes keep a total order", "[natural_order]") {
    CHECK(compare("\xC3\x89t\xC3\xA9", "\xC3\xA9t\xC3\xA9") != 0);  // "Été" vs "été": different strings
    CHECK(compare("\xC3\xA9"
                  "a",
                  "\xC3\x89"
                  "b") < 0);  // é a  before  É b: case ignored
    CHECK(compare("\xD0\x96", "\xD0\xB6") != 0);
    const std::string raw1 = "a\xFF";
    const std::string raw2 = "a\xFE";
    CHECK(compare(raw1, raw2) == -compare(raw2, raw1));
    CHECK(compare(raw1, raw2) != 0);
    CHECK(compare(raw1, raw1) == 0);
}
