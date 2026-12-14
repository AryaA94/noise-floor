#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <string>

#include "noisefloor/daily.hpp"

using namespace noisefloor;

namespace {

// Two courses of ten prompts each, ids p00..p19.
std::vector<Course> synthetic_courses() {
    std::vector<Course> courses(2);
    for (int i = 0; i < 20; ++i) {
        Prompt p;
        p.id = (i < 10 ? "p0" : "p1") + std::to_string(i % 10);
        courses[static_cast<std::size_t>(i / 10)].prompts.push_back(p);
    }
    return courses;
}

std::vector<std::string> ids(const std::vector<const Prompt*>& prompts) {
    std::vector<std::string> out;
    for (auto* p : prompts) out.push_back(p->id);
    return out;
}

Date date(const char* iso) { return *parse_date(iso); }

}  // namespace

TEST_CASE("fnv1a64 matches the published FNV-1a test vectors", "[daily][hash]") {
    REQUIRE(fnv1a64("") == 0xcbf29ce484222325ULL);
    REQUIRE(fnv1a64("a") == 0xaf63dc4c8601ec8cULL);
    REQUIRE(fnv1a64("foobar") == 0x85944171f73967e8ULL);
}

TEST_CASE("SplitMix64 matches the reference implementation's output", "[daily][rng]") {
    SplitMix64 zero(0);
    REQUIRE(zero.next() == 0xe220a8397b1dcdafULL);
    REQUIRE(zero.next() == 0x6e789e6aa1b965f4ULL);
    REQUIRE(zero.next() == 0x06c45d188009454fULL);
    SplitMix64 r(1234567);
    REQUIRE(r.next() == 0x599ed017fb08fc85ULL);
    REQUIRE(r.next() == 0x2c73f08458540fa5ULL);
}

TEST_CASE("SplitMix64::below stays in range and is close to uniform", "[daily][rng]") {
    SplitMix64 r(42);
    for (int i = 0; i < 100; ++i) REQUIRE(r.below(1) == 0);

    // Chi-square over 7 buckets (6 degrees of freedom). 22.46 is the 0.1%
    // critical value, so a correct generator fails this about 1 run in 1000;
    // the seed is fixed, so it either always passes or always fails.
    const int n = 70000, k = 7;
    std::vector<int> hits(k);
    for (int i = 0; i < n; ++i) {
        auto v = r.below(k);
        REQUIRE(v < static_cast<std::uint64_t>(k));
        ++hits[v];
    }
    double expected = static_cast<double>(n) / k, chi2 = 0;
    for (int h : hits) chi2 += (h - expected) * (h - expected) / expected;
    REQUIRE(chi2 < 22.46);
}

TEST_CASE("parse_date accepts real calendar days only", "[daily][date]") {
    auto d = parse_date("2026-10-21");
    REQUIRE(d);
    REQUIRE(d->year == 2026);
    REQUIRE(d->month == 10);
    REQUIRE(d->day == 21);
    REQUIRE(d->iso() == "2026-10-21");

    REQUIRE(parse_date("2024-02-29"));   // leap year
    REQUIRE(parse_date("2000-02-29"));   // divisible by 400: leap
    REQUIRE_FALSE(parse_date("1900-02-29"));  // divisible by 100: not leap
    REQUIRE_FALSE(parse_date("2023-02-29"));
    REQUIRE_FALSE(parse_date("2026-04-31"));
    REQUIRE_FALSE(parse_date("2026-13-01"));
    REQUIRE_FALSE(parse_date("2026-00-10"));
    REQUIRE_FALSE(parse_date("2026-1-01"));
    REQUIRE_FALSE(parse_date("2026/10/21"));
    REQUIRE_FALSE(parse_date("abcd-ef-gh"));
    REQUIRE_FALSE(parse_date(""));
}

TEST_CASE("days_since_epoch matches known dates", "[daily][date]") {
    REQUIRE(days_since_epoch(date("1970-01-01")) == 0);
    REQUIRE(days_since_epoch(date("1969-12-31")) == -1);
    REQUIRE(days_since_epoch(date("2000-03-01")) == 11017);
    REQUIRE(days_since_epoch(date("2024-02-29")) == 19782);
    REQUIRE(days_since_epoch(date("2026-10-21")) == 20747);
    REQUIRE(days_since_epoch(date("1600-01-01")) == -135140);
    // Consecutive calendar days are consecutive numbers, across month,
    // year and leap-day boundaries.
    std::int64_t prev = days_since_epoch(Date{1899, 12, 31});
    for (int y = 1900; y <= 2100; ++y) {
        for (int m = 1; m <= 12; ++m) {
            for (int d = 1; d <= 31; ++d) {
                auto parsed = parse_date(Date{y, m, d}.iso());
                if (!parsed) continue;
                REQUIRE(days_since_epoch(*parsed) == prev + 1);
                prev = days_since_epoch(*parsed);
            }
        }
    }
}

TEST_CASE("daily_prompts matches an independent Python implementation", "[daily]") {
    // Expected values computed by a separate Python version of FNV-1a,
    // SplitMix64, the per-cycle shuffle, the hold-back of recent prompts and
    // the endless deal (see
    // DESIGN_DECISIONS.md #5). If this fails, everyone's daily set changed.
    REQUIRE(cycle_rank(0, "p00") == 0x12f626e207f9ef76ULL);
    auto courses = synthetic_courses();
    REQUIRE(ids(daily_prompts(courses, date("2026-10-21"))) ==
            std::vector<std::string>{"p14", "p02", "p01", "p00", "p09", "p07", "p06"});
    REQUIRE(ids(daily_prompts(courses, date("2026-10-22"))) ==
            std::vector<std::string>{"p05", "p03", "p04", "p08", "p12", "p18", "p13"});
    REQUIRE(ids(daily_prompts(courses, date("2024-02-29"))) ==
            std::vector<std::string>{"p09", "p07", "p03", "p08", "p04", "p01", "p15"});
    REQUIRE(ids(daily_prompts(courses, date("1969-12-31"))) ==
            std::vector<std::string>{"p03", "p07", "p08", "p02", "p05", "p06", "p00"});
}

TEST_CASE("daily_prompts doesn't depend on the order banks were loaded in", "[daily]") {
    auto courses = synthetic_courses();
    auto reversed = courses;
    std::reverse(reversed.begin(), reversed.end());
    for (auto& c : reversed) std::reverse(c.prompts.begin(), c.prompts.end());
    REQUIRE(ids(daily_prompts(courses, date("2026-10-21"))) == ids(daily_prompts(reversed, date("2026-10-21"))));
}

namespace {

// 72 prompts, about the size of the real pool.
std::vector<Course> big_pool() {
    std::vector<Course> courses(4);
    for (int i = 0; i < 72; ++i) {
        Prompt p;
        p.id = "q" + std::to_string(100 + i);
        courses[static_cast<std::size_t>(i % 4)].prompts.push_back(p);
    }
    return courses;
}

}  // namespace

TEST_CASE("every day's set is new: 7 distinct prompts, never the same set twice in 30 years", "[daily]") {
    auto courses = big_pool();
    auto sets = daily_schedule(courses, kScheduleStart, Date{2055, 12, 31});
    REQUIRE(sets.size() == 10957);
    std::set<std::vector<std::string>> seen;
    for (auto& day : sets) {
        auto picks = ids(day);
        REQUIRE(picks.size() == kDailyPromptCount);
        REQUIRE(std::set<std::string>(picks.begin(), picks.end()).size() == picks.size());
        std::sort(picks.begin(), picks.end());
        REQUIRE(seen.insert(picks).second);
    }
}

TEST_CASE("the small test pool also never repeats a set, which needs the swap rule often", "[daily]") {
    // 20 prompts in halves of 10: only 120 ways to pick 7 from a half, so plain
    // shuffling repeats sets within months and the rule has real work to do
    // (69 swaps in 2026). A pool this small runs out of new sets within about
    // a year; the real one, at 72 prompts, needs 4 swaps in 30 years.
    auto courses = synthetic_courses();
    auto sets = daily_schedule(courses, kScheduleStart, Date{2026, 12, 31});
    std::set<std::vector<std::string>> seen;
    for (auto& day : sets) {
        auto picks = ids(day);
        std::sort(picks.begin(), picks.end());
        REQUIRE(seen.insert(picks).second);
    }
}

TEST_CASE("daily_prompts agrees with daily_schedule, before and after the schedule start", "[daily]") {
    auto courses = big_pool();
    auto sets = daily_schedule(courses, Date{2025, 12, 25}, Date{2026, 3, 1});
    REQUIRE(ids(sets.front()) == ids(daily_prompts(courses, date("2025-12-25"))));
    REQUIRE(ids(sets[7]) == ids(daily_prompts(courses, date("2026-01-01"))));
    REQUIRE(ids(sets.back()) == ids(daily_prompts(courses, date("2026-03-01"))));
}

TEST_CASE("the whole pool is dealt out before any prompt comes back", "[daily]") {
    // 72 prompts at 7 a day: about every 10 days each prompt has appeared
    // once, and a prompt waits at least 5 days to come back. The only
    // exceptions are the rare days the never-repeat rule swapped a prompt in.
    auto courses = big_pool();
    auto sets = daily_schedule(courses, kScheduleStart, Date{2035, 12, 31});
    std::map<std::string, std::vector<std::int64_t>> positions;
    for (std::size_t d = 0; d < sets.size(); ++d) {
        for (auto& id : ids(sets[d])) positions[id].push_back(static_cast<std::int64_t>(d));
    }
    REQUIRE(positions.size() == 72);
    int short_gaps = 0, gaps = 0;
    double gap_sum = 0;
    for (auto& [id, days] : positions) {
        for (std::size_t i = 1; i < days.size(); ++i) {
            std::int64_t gap = days[i] - days[i - 1];
            REQUIRE(gap >= 1);  // never twice on the same day
            if (gap < 5) ++short_gaps;
            gap_sum += static_cast<double>(gap);
            ++gaps;
        }
    }
    CAPTURE(short_gaps, gaps);
    REQUIRE(short_gaps <= 4);
    REQUIRE(gap_sum / gaps > 9.5);
    REQUIRE(gap_sum / gaps < 11.0);
    std::size_t lo = 1u << 30, hi = 0;
    for (auto& [id, days] : positions) { lo = std::min(lo, days.size()); hi = std::max(hi, days.size()); }
    REQUIRE(hi - lo <= 2);
}

TEST_CASE("asking for more prompts than exist returns them all", "[daily]") {
    auto courses = synthetic_courses();
    REQUIRE(daily_prompts(courses, date("2026-10-21"), 50).size() == 20);
    REQUIRE(practice_prompts(courses[0], 7, 50).size() == 10);
    REQUIRE(practice_prompts(courses[0], 7, 3).size() == 3);
    REQUIRE(ids(practice_prompts(courses[0], 7, 10)) == ids(practice_prompts(courses[0], 7, 10)));
}
