// Checks on the real prompt banks in game/banks/, so a bad edit to a bank
// fails CI instead of failing in the middle of someone's game.

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "noisefloor/bank.hpp"
#include "noisefloor/daily.hpp"
#include "noisefloor/text.hpp"

using namespace noisefloor;

namespace {

const std::vector<Course>& banks() {
    static const std::vector<Course> courses = load_bank_dir(NOISEFLOOR_BANKS_DIR);
    return courses;
}

}  // namespace

TEST_CASE("the shipped banks load and cover the expected courses", "[content]") {
    std::set<std::string> codes;
    for (const auto& c : banks()) {
        codes.insert(c.code);
        REQUIRE(c.prompts.size() >= 10);
    }
    REQUIRE(codes.count("ECE2277"));
    REQUIRE(codes.count("ECE3330"));
}

TEST_CASE("every prompt has a study note", "[content]") {
    for (const auto& c : banks()) {
        for (const auto& p : c.prompts) {
            CAPTURE(p.id);
            REQUIRE_FALSE(p.note.empty());
        }
    }
}

TEST_CASE("every alias, typed exactly, gives back its own answer", "[content]") {
    for (const auto& c : banks()) {
        for (const auto& p : c.prompts) {
            for (std::size_t i = 0; i < p.answers.size(); ++i) {
                for (const auto& alias : p.answers[i].aliases) {
                    CAPTURE(p.id, alias);
                    auto m = match_answer(p, alias);
                    REQUIRE(m.kind == Match::Kind::Exact);
                    REQUIRE(m.answer == i);
                }
            }
        }
    }
}

TEST_CASE("one swapped pair of letters never credits a different answer", "[content]") {
    // The worst thing the typo matcher could do is quietly score a player for
    // an answer they didn't mean. For every alias long enough to get a typo
    // budget, try every adjacent swap: the result must be the same answer,
    // or rejected (ambiguous / no match), never someone else's.
    for (const auto& c : banks()) {
        for (const auto& p : c.prompts) {
            for (std::size_t i = 0; i < p.answers.size(); ++i) {
                for (const auto& alias : p.answers[i].aliases) {
                    if (max_typos(alias.size()) == 0) continue;
                    for (std::size_t k = 0; k + 1 < alias.size(); ++k) {
                        std::string typo = alias;
                        std::swap(typo[k], typo[k + 1]);
                        if (typo == alias) continue;
                        auto m = match_answer(p, typo);
                        CAPTURE(p.id, alias, typo);
                        if (m.kind == Match::Kind::Exact || m.kind == Match::Kind::Typo) REQUIRE(m.answer == i);
                    }
                }
            }
        }
    }
}

TEST_CASE("a daily set from the real banks has 7 distinct prompts", "[content]") {
    auto picks = daily_prompts(banks(), *parse_date("2026-10-21"));
    REQUIRE(picks.size() == 7);
    std::set<std::string> ids;
    for (auto* p : picks) ids.insert(p->id);
    REQUIRE(ids.size() == 7);
}
