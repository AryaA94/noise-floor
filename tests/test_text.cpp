#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <random>
#include <string>
#include <vector>

#include "noisefloor/text.hpp"

using namespace noisefloor;

TEST_CASE("normalize folds case, punctuation and spacing", "[text]") {
    REQUIRE(normalize("  De Morgan's   Theorem ") == "de morgans theorem");
    REQUIRE(normalize("K-map") == "k map");
    REQUIRE(normalize("k map") == "k map");
    REQUIRE(normalize("G(s)") == "g s");
    REQUIRE(normalize("%OS") == "os");
    REQUIRE(normalize("up/down counter") == "up down counter");
    REQUIRE(normalize("don't care") == "dont care");
    REQUIRE(normalize("") == "");
    REQUIRE(normalize("-- !") == "");
}

TEST_CASE("normalize keeps UTF-8 bytes as they are", "[text]") {
    REQUIRE(normalize("ζ") == "ζ");
    REQUIRE(normalize("  ωn ") == "ωn");
}

TEST_CASE("edit_distance matches hand-worked cases", "[text]") {
    REQUIRE(edit_distance("", "") == 0);
    REQUIRE(edit_distance("", "abc") == 3);
    REQUIRE(edit_distance("abc", "") == 3);
    REQUIRE(edit_distance("abc", "abc") == 0);
    REQUIRE(edit_distance("kitten", "sitting") == 3);  // k->s, e->i, insert g
    REQUIRE(edit_distance("flaw", "lawn") == 2);       // delete f, insert n
    REQUIRE(edit_distance("teh", "the") == 1);         // one adjacent swap
    REQUIRE(edit_distance("ca", "ac") == 1);
    // The case that separates optimal string alignment from full
    // Damerau-Levenshtein: the latter gives 2 (swap, then insert between the
    // swapped pair), OSA doesn't allow editing a swapped pair again, so 3.
    REQUIRE(edit_distance("ca", "abc") == 3);
}

namespace {

// Plain Levenshtein (no swaps), written separately with the two-row method,
// as an independent upper bound for the OSA distance.
std::size_t levenshtein(const std::string& a, const std::string& b) {
    std::vector<std::size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0u : 1u)});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

}  // namespace

TEST_CASE("edit_distance: one random edit is distance 1, and never above Levenshtein", "[text]") {
    std::mt19937 rng(12345);  // only drives the test inputs; any sequence is fine
    auto rand_below = [&](std::size_t n) { return static_cast<std::size_t>(rng() % n); };
    const std::string alphabet = "abcd";

    for (int trial = 0; trial < 5000; ++trial) {
        std::string a;
        std::size_t len = 1 + rand_below(10);
        for (std::size_t i = 0; i < len; ++i) a.push_back(alphabet[rand_below(alphabet.size())]);

        std::string b = a;
        switch (rand_below(4)) {
            case 0: b.insert(b.begin() + static_cast<long>(rand_below(b.size() + 1)), alphabet[rand_below(4)]); break;
            case 1: b.erase(b.begin() + static_cast<long>(rand_below(b.size()))); break;
            case 2: b[rand_below(b.size())] = alphabet[rand_below(4)]; break;
            case 3:
                if (b.size() >= 2) {
                    std::size_t i = rand_below(b.size() - 1);
                    std::swap(b[i], b[i + 1]);
                }
                break;
        }
        std::size_t d = edit_distance(a, b);
        REQUIRE(d == (a == b ? 0u : 1u));
        REQUIRE(edit_distance(b, a) == d);

        std::string c;
        for (std::size_t i = 0, n = rand_below(10); i < n; ++i) c.push_back(alphabet[rand_below(4)]);
        REQUIRE(edit_distance(a, c) <= levenshtein(a, c));
        REQUIRE(edit_distance(a, c) == edit_distance(c, a));
    }
}

TEST_CASE("max_typos grows with alias length", "[text]") {
    REQUIRE(max_typos(0) == 0);
    REQUIRE(max_typos(4) == 0);
    REQUIRE(max_typos(5) == 1);
    REQUIRE(max_typos(8) == 1);
    REQUIRE(max_typos(9) == 2);
    REQUIRE(max_typos(40) == 2);
}
