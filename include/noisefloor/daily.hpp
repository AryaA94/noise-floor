#pragma once
// daily.hpp
//
// Choosing prompts. The daily set has to be identical for every player on
// every platform with no server involved, so it's derived from the date
// alone with hash and RNG algorithms specified bit for bit here, not with
// <random>'s distributions, whose output differs between standard libraries
// (DESIGN_DECISIONS.md #5).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "noisefloor/bank.hpp"

namespace noisefloor {

constexpr std::size_t kDailyPromptCount = 7;

// 64-bit FNV-1a hash.
std::uint64_t fnv1a64(std::string_view data);

// SplitMix64 (Steele, Lea, Flood 2014): a tiny, fully specified 64-bit RNG.
class SplitMix64 {
public:
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}
    std::uint64_t next();
    // Uniform in [0, n), without modulo bias. n must be > 0.
    std::uint64_t below(std::uint64_t n);

private:
    std::uint64_t state_;
};

struct Date {
    int year = 0, month = 0, day = 0;
    std::string iso() const;  // "2026-10-21"
};

// Strict "YYYY-MM-DD" with a real calendar day (leap years included).
std::optional<Date> parse_date(std::string_view text);
Date today_local();

// Days since 1970-01-01 in the proleptic Gregorian calendar (negative
// before it). Exact for any date parse_date() accepts.
std::int64_t days_since_epoch(const Date& date);

// A prompt's place in the shuffled order for one cycle through the pool:
// SplitMix64's first output, seeded with the FNV-1a hash of
// "noisefloor-cycle-v2:<cycle>:<prompt id>".
std::uint64_t cycle_rank(std::int64_t cycle, const std::string& prompt_id);

// The first day of the daily schedule. From here on, no day's set repeats
// an earlier day's.
constexpr Date kScheduleStart{2026, 1, 1};

// The daily set. Every prompt is dealt out once, in a shuffled order,
// before any prompt comes back; then the pool is reshuffled for the next
// cycle. Day d takes the next count prompts in that endless deal. Each
// cycle deals one fixed half of the pool, then the other, so a prompt waits
// at least half the pool between appearances: with 72 prompts at 7 a day,
// at least 5 days. And from kScheduleStart on, a set that was dealt before
// is never dealt again (DESIGN_DECISIONS.md #5). Depends only on the date
// and the set of prompt ids, not on the order banks were loaded in.
std::vector<const Prompt*> daily_prompts(const std::vector<Course>& courses, const Date& date,
                                         std::size_t count = kDailyPromptCount);

// The daily sets for every day from..to inclusive, in one pass. The
// never-repeat rule needs every day since kScheduleStart, so this is much
// faster than calling daily_prompts() once per day.
std::vector<std::vector<const Prompt*>> daily_schedule(const std::vector<Course>& courses, const Date& from,
                                                      const Date& to, std::size_t count = kDailyPromptCount);

// A shuffled run through one course's prompts, for practice.
std::vector<const Prompt*> practice_prompts(const Course& course, std::uint64_t seed, std::size_t count);

}  // namespace noisefloor
