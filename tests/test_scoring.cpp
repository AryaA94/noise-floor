#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <sstream>

#include "noisefloor/bank.hpp"
#include "noisefloor/scoring.hpp"

using namespace noisefloor;
using Catch::Matchers::WithinAbs;

namespace {

// Weights sum to 100, so each prior share is weight / 100.
Prompt gates() {
    return parse_bank(
               "course T1 | Test\n"
               "prompt t-gates | Name a gate.\n"
               "answer 50 | NAND\n"
               "answer 20 | NOR\n"
               "answer 10 | XOR\n"
               "answer 10 | XNOR\n"
               "answer 5 | buffer\n"
               "answer 5 | inverter\n")
        .prompts[0];
}

}  // namespace

TEST_CASE("points_for_share is 10 points per halving of popularity, clamped to 10..100", "[scoring]") {
    REQUIRE(points_for_share(1.0) == 10);         // log2(1) = 0, clamped up
    REQUIRE(points_for_share(0.5) == 10);         // 1 bit
    REQUIRE(points_for_share(0.25) == 20);        // 2 bits
    REQUIRE(points_for_share(0.125) == 30);
    REQUIRE(points_for_share(0.1) == 33);         // log2(10) = 3.32
    REQUIRE(points_for_share(0.03) == 51);        // log2(33.3) = 5.06
    REQUIRE(points_for_share(1.0 / 1024) == 100); // 10 bits
    REQUIRE(points_for_share(1.0 / 4096) == 100); // 12 bits, clamped down
    REQUIRE_THROWS(points_for_share(0.0));
    REQUIRE_THROWS(points_for_share(1.5));
    REQUIRE_THROWS(points_for_share(-0.1));
}

TEST_CASE("with no answers recorded, the share is the bank's prior", "[scoring]") {
    Prompt p = gates();
    AnswerStats none;
    REQUIRE_THAT(estimated_share(p, 0, none), WithinAbs(0.50, 1e-12));
    REQUIRE_THAT(estimated_share(p, 4, none), WithinAbs(0.05, 1e-12));
}

TEST_CASE("recorded answers blend with the prior, worked by hand", "[scoring]") {
    Prompt p = gates();
    AnswerStats s;
    s.add("t-gates", "nand", 10);
    s.add("t-gates", "nor", 5);
    // total 15, prior strength 25, so the denominator is 40:
    //   NAND   (10 + 25*0.50) / 40 = 22.5 / 40 = 0.5625
    //   NOR    ( 5 + 25*0.20) / 40 = 10   / 40 = 0.25    -> 2 bits -> 20 pts
    //   buffer ( 0 + 25*0.05) / 40 = 1.25 / 40 = 1/32    -> 5 bits -> 50 pts
    REQUIRE_THAT(estimated_share(p, 0, s), WithinAbs(0.5625, 1e-12));
    REQUIRE_THAT(estimated_share(p, 1, s), WithinAbs(0.25, 1e-12));
    REQUIRE_THAT(estimated_share(p, 4, s), WithinAbs(1.0 / 32, 1e-12));
    REQUIRE(answer_points(p, 1, s) == 20);
    REQUIRE(answer_points(p, 4, s) == 50);
}

TEST_CASE("the prior acts exactly like extra recorded answers (Dirichlet pseudo-counts)", "[scoring]") {
    // A second route to the same number: add the prior as real counts
    // (strength 100 makes them whole: 50, 20, 10, 10, 5, 5) and estimate
    // with a negligible prior, i.e. plain counting.
    Prompt p = gates();
    AnswerStats real;
    real.add("t-gates", "xor", 7);
    real.add("t-gates", "buffer", 2);
    real.add("t-gates", "nand", 30);

    AnswerStats padded = real;
    for (const auto& a : p.answers) padded.add("t-gates", a.id(), static_cast<std::uint64_t>(a.weight));

    for (std::size_t i = 0; i < p.answers.size(); ++i) {
        REQUIRE_THAT(estimated_share(p, i, real, 100.0), WithinAbs(estimated_share(p, i, padded, 1e-9), 1e-9));
    }
}

TEST_CASE("shares of all answers sum to 1, and lots of data overrides the prior", "[scoring]") {
    Prompt p = gates();
    AnswerStats s;
    s.add("t-gates", "inverter", 1'000'000);
    double sum = 0;
    for (std::size_t i = 0; i < p.answers.size(); ++i) sum += estimated_share(p, i, s);
    REQUIRE_THAT(sum, WithinAbs(1.0, 1e-12));
    REQUIRE(estimated_share(p, 5, s) > 0.9999);
    REQUIRE(answer_points(p, 5, s) == 10);
    REQUIRE(answer_points(p, 0, s) == 100);  // NAND, once the obvious one, now nobody says it
}

TEST_CASE("counts for answers no longer in the bank still count toward the total", "[scoring]") {
    // A renamed answer leaves its old counts behind; they shouldn't make the
    // remaining answers look more popular than they are.
    Prompt p = gates();
    AnswerStats s;
    s.add("t-gates", "old name", 75);
    REQUIRE_THAT(estimated_share(p, 0, s), WithinAbs(12.5 / 100, 1e-12));
}

TEST_CASE("AnswerStats round-trips through save and load", "[scoring][stats]") {
    AnswerStats s;
    s.add("dl-gate", "nand", 3);
    s.add("dl-gate", "xnor");
    s.add("cs-plots", "bode plot", 12);
    std::stringstream file;
    s.save(file);

    AnswerStats loaded;
    loaded.add("dl-gate", "nand", 1);  // load adds, it doesn't replace
    loaded.load(file);
    REQUIRE(loaded.count("dl-gate", "nand") == 4);
    REQUIRE(loaded.count("dl-gate", "xnor") == 1);
    REQUIRE(loaded.count("cs-plots", "bode plot") == 12);
    REQUIRE(loaded.total("dl-gate") == 5);
    REQUIRE(loaded.total("missing") == 0);
    REQUIRE(loaded.count("dl-gate", "missing") == 0);
}

TEST_CASE("AnswerStats::load rejects malformed lines", "[scoring][stats]") {
    using Catch::Matchers::ContainsSubstring;
    for (const char* bad : {"a\tb\n", "a\tb\tx\n", "a\tb\t-1\n", "a\tb\t3x\n", "ok\tline\t1\na\tb\t\n"}) {
        AnswerStats s;
        std::istringstream in(bad);
        REQUIRE_THROWS_WITH(s.load(in), ContainsSubstring("stats line"));
    }
    AnswerStats s;
    std::istringstream crlf("a\tb\t2\r\n\n");
    s.load(crlf);
    REQUIRE(s.count("a", "b") == 2);
}

TEST_CASE("points become depth: a perfect daily set reaches the Challenger Deep", "[scoring][depth]") {
    REQUIRE(depth_metres(0) == 0);
    REQUIRE(depth_metres(700) == 10935);  // 7 prompts x 100 points
    REQUIRE(depth_metres(224) == 3499);   // 224 * 15.621 = 3499.2
    REQUIRE(depth_metres(1) == 16);       // 15.62 m per point
}

TEST_CASE("ocean_zone uses the standard depth bands, boundaries belonging to the deeper zone", "[scoring][depth]") {
    REQUIRE(std::string(ocean_zone(0)) == "Sunlight");
    REQUIRE(std::string(ocean_zone(199.9)) == "Sunlight");
    REQUIRE(std::string(ocean_zone(200)) == "Twilight");
    REQUIRE(std::string(ocean_zone(999)) == "Twilight");
    REQUIRE(std::string(ocean_zone(1000)) == "Midnight");
    REQUIRE(std::string(ocean_zone(4000)) == "Abyssal");
    REQUIRE(std::string(ocean_zone(5999)) == "Abyssal");
    REQUIRE(std::string(ocean_zone(6000)) == "Hadal");
    REQUIRE(std::string(ocean_zone(10935)) == "Hadal");
}
