#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <memory>
#include <sstream>

#include "noisefloor/bank.hpp"
#include "noisefloor/session.hpp"

using namespace noisefloor;
using Catch::Matchers::ContainsSubstring;

namespace {

const Course& gates_course() {
    static const Course c = parse_bank(
        "course T1 | Test Course\n"
        "prompt t-gates | Name a gate.\n"
        "note NAND is universal.\n"
        "answer 50 | NAND\n"
        "answer 20 | NOR\n"
        "answer 10 | XOR | exclusive or\n"
        "answer 10 | XNOR | exclusive nor\n"
        "answer 5 | buffer\n"
        "answer 5 | inverter\n");
    return c;
}

// A clock that moves forward 1 s every time it's read.
Clock ticking() {
    auto t = std::make_shared<double>(0.0);
    return [t] { return (*t)++; };
}

struct Run {
    std::vector<PlayerResult> results;
    std::string output;
    AnswerStats stats;
};

Run play(const std::string& input, std::vector<std::string> players, SessionOptions options = {}) {
    Run run;
    std::istringstream in(input);
    std::ostringstream out;
    run.results = play_session({&gates_course().prompts[0]}, players, run.stats, options, in, out, ticking());
    run.output = out.str();
    return run;
}

SessionOptions untimed() {
    SessionOptions o;
    o.time_limit_s = 0;
    return o;
}

}  // namespace

TEST_CASE("a solo player's answer is recorded, scored and revealed", "[session]") {
    Run r = play("NAND\n", {"Arya"}, untimed());
    // After recording it: NAND (1 + 12.5) / 26 = 0.519 -> 0.95 bits -> 10 (the floor).
    REQUIRE(r.results.size() == 1);
    REQUIRE(r.results[0].points == std::vector<int>{10});
    REQUIRE(r.stats.count("t-gates", "nand") == 1);
    REQUIRE_THAT(r.output, ContainsSubstring("Name a gate."));
    REQUIRE_THAT(r.output, ContainsSubstring("Most common answers"));
    REQUIRE_THAT(r.output, ContainsSubstring("...and 1 rarer ones."));
    REQUIRE_THAT(r.output, ContainsSubstring("Note: NAND is universal."));
}

TEST_CASE("players in one game count toward each other's rarity", "[session]") {
    // Second line is the "pass to the next player" Enter.
    Run r = play("buffer\n\nxnor\n", {"Arya", "Sam"}, untimed());
    // Both answers recorded before scoring: total 2, denominator 27.
    //   buffer (1 + 1.25) / 27 = 0.0833 -> 3.58 bits -> 36
    //   XNOR   (1 + 2.5)  / 27 = 0.1296 -> 2.95 bits -> 29
    REQUIRE(r.results[0].points == std::vector<int>{36});
    REQUIRE(r.results[1].points == std::vector<int>{29});
    REQUIRE_THAT(r.output, ContainsSubstring("Pass to Sam"));
    REQUIRE(r.stats.total("t-gates") == 2);
}

TEST_CASE("wrong answers cost time until the timer runs out", "[session]") {
    SessionOptions o;
    o.time_limit_s = 12;
    o.wrong_penalty_s = 5;
    // The clock reads 0 at the start, then 1, 2, 3, 4 at each later read.
    //   "zzz": used 1 s. Wrong: penalty 5, left = 12 - (2 + 5) = 5.
    //   "yyy": used 3 + 5 = 8 s, still in time. Wrong: penalty 10, left = 12 - (4 + 10) < 0.
    Run r = play("zzz\nyyy\nNAND\n", {"Arya"}, o);
    REQUIRE_THAT(r.output, ContainsSubstring("Not on the list (-5 s, 5 s left)."));
    REQUIRE_THAT(r.output, ContainsSubstring("that's your time"));
    REQUIRE(r.results[0].points == std::vector<int>{0});
    REQUIRE(r.stats.total("t-gates") == 0);
}

TEST_CASE("a correct answer typed after the time limit doesn't count", "[session]") {
    SessionOptions o;
    o.time_limit_s = 0.5;  // the first read after the start is already at 1 s
    Run r = play("NAND\n", {"Arya"}, o);
    REQUIRE_THAT(r.output, ContainsSubstring("Time's up."));
    REQUIRE(r.results[0].points == std::vector<int>{0});
}

TEST_CASE("a typo is counted and the player is told what it counted as", "[session]") {
    Run r = play("exlcusive or\n", {"Arya"}, untimed());
    REQUIRE_THAT(r.output, ContainsSubstring("Counted as \"XOR\"."));
    REQUIRE(r.stats.count("t-gates", "xor") == 1);
}

TEST_CASE("an ambiguous answer asks again without a penalty", "[session]") {
    Run r = play("exclusive xor\nxor\n", {"Arya"});
    REQUIRE_THAT(r.output, ContainsSubstring("close to more than one answer (XOR, XNOR)"));
    REQUIRE_THAT(r.output, !ContainsSubstring("Not on the list"));
    REQUIRE(r.stats.count("t-gates", "xor") == 1);
}

TEST_CASE("a blank line passes", "[session]") {
    Run r = play("\n", {"Arya"});
    REQUIRE_THAT(r.output, ContainsSubstring("Passed."));
    REQUIRE(r.results[0].points == std::vector<int>{0});
}

TEST_CASE("running out of input mid-game throws InputClosed", "[session]") {
    REQUIRE_THROWS_AS(play("zzz\n", {"Arya"}, untimed()), InputClosed);
    REQUIRE_THROWS_AS(play("NAND\n", {"Arya", "Sam"}, untimed()), InputClosed);  // no "pass" Enter
}

TEST_CASE("practice mode reveals every accepted answer", "[session]") {
    SessionOptions o = untimed();
    o.reveal_all = true;
    Run r = play("NAND\n", {"Arya"}, o);
    REQUIRE_THAT(r.output, ContainsSubstring("Every accepted answer"));
    REQUIRE_THAT(r.output, ContainsSubstring("inverter"));
    REQUIRE_THAT(r.output, !ContainsSubstring("rarer ones"));
}

TEST_CASE("share_line draws one bar per prompt", "[session]") {
    // 0 -> '_'; 10 -> level 0; 100 -> level 7; 55 -> (45 * 7) / 90 = 3.
    // Depth: 165 * 10935 / 700 = 2577.6 -> 2,578 m.
    PlayerResult r{"Arya", {0, 10, 100, 55}};
    REQUIRE(share_line(r) == "Arya  _▁█▄  165 pts  2,578 m");
}

TEST_CASE("format_metres groups thousands", "[session]") {
    REQUIRE(format_metres(0) == "0 m");
    REQUIRE(format_metres(999) == "999 m");
    REQUIRE(format_metres(1000) == "1,000 m");
    REQUIRE(format_metres(10935) == "10,935 m");
    REQUIRE(format_metres(1234567) == "1,234,567 m");
}

namespace {

Problem fixed_problem() {
    Problem p;
    p.kind = "test";
    p.course_code = "T1";
    p.text = "What is 1 kΩ in parallel with 1 kΩ?";
    p.answer = 500;
    p.unit = "Ω";
    p.working = "R = 500 Ω";
    return p;
}

}  // namespace

TEST_CASE("exam prep: answers are scored on accuracy, non-numbers asked again", "[session][precision]") {
    SessionOptions o;
    o.time_limit_s = 0;
    std::istringstream in("half a k\n0.5k\n\n505 ohm\n");
    std::ostringstream out;
    auto results = play_precision_session({fixed_problem()}, {"Arya", "Sam"}, o, in, out, ticking());
    // Arya: exact -> 100. Sam: 1% off -> 100 - 33.3 = 67.
    REQUIRE(results[0].points == std::vector<int>{100});
    REQUIRE(results[1].points == std::vector<int>{67});
    std::string text = out.str();
    REQUIRE_THAT(text, ContainsSubstring("Type a number"));
    REQUIRE_THAT(text, ContainsSubstring("Answer in Ω. Prefixes like k, m and u work"));
    REQUIRE_THAT(text, ContainsSubstring("Answer: 500 Ω"));
    REQUIRE_THAT(text, ContainsSubstring("505 Ω (off by 1%)"));
    REQUIRE_THAT(text, ContainsSubstring("Working: R = 500 Ω"));
    REQUIRE_THAT(text, ContainsSubstring("Final scores"));
}

TEST_CASE("exam prep: a late answer scores nothing", "[session][precision]") {
    SessionOptions o;
    o.time_limit_s = 0.5;  // the first read after the start is at 1 s
    std::istringstream in("500\n");
    std::ostringstream out;
    auto results = play_precision_session({fixed_problem()}, {"Arya"}, o, in, out, ticking());
    REQUIRE(results[0].points == std::vector<int>{0});
    REQUIRE_THAT(out.str(), ContainsSubstring("Time's up."));
}
