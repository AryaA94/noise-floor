#include "noisefloor/daily.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <limits>
#include <map>
#include <set>

namespace noisefloor {

namespace {

// Partial Fisher-Yates: the first `count` slots end up as a uniform random
// selection, in random order.
std::vector<const Prompt*> pick(std::vector<const Prompt*> pool, SplitMix64& rng, std::size_t count) {
    count = std::min(count, pool.size());
    for (std::size_t i = 0; i < count; ++i) {
        std::size_t j = i + static_cast<std::size_t>(rng.below(pool.size() - i));
        std::swap(pool[i], pool[j]);
    }
    pool.resize(count);
    return pool;
}

bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int days_in_month(int y, int m) {
    static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (m == 2 && is_leap(y)) ? 29 : days[m - 1];
}

}  // namespace

std::uint64_t fnv1a64(std::string_view data) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (char c : data) {
        h ^= static_cast<unsigned char>(c);
        h *= 0x100000001b3ULL;
    }
    return h;
}

std::uint64_t SplitMix64::next() {
    std::uint64_t z = (state_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

std::uint64_t SplitMix64::below(std::uint64_t n) {
    // Reject draws from the incomplete block at the top of the range, so
    // every residue mod n is equally likely.
    const std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t limit = max - (max % n);
    std::uint64_t r;
    do {
        r = next();
    } while (r >= limit);
    return r % n;
}

std::string Date::iso() const {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", year, month, day);
    return buf;
}

std::optional<Date> parse_date(std::string_view text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') return std::nullopt;
    auto digits = [&](std::size_t from, std::size_t n) -> int {
        int v = 0;
        for (std::size_t i = from; i < from + n; ++i) {
            if (text[i] < '0' || text[i] > '9') return -1;
            v = v * 10 + (text[i] - '0');
        }
        return v;
    };
    Date d{digits(0, 4), digits(5, 2), digits(8, 2)};
    if (d.year < 1 || d.month < 1 || d.month > 12 || d.day < 1) return std::nullopt;
    if (d.day > days_in_month(d.year, d.month)) return std::nullopt;
    return d;
}

Date today_local() {
    std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return Date{local.tm_year + 1900, local.tm_mon + 1, local.tm_mday};
}

std::int64_t days_since_epoch(const Date& date) {
    // Howard Hinnant's days_from_civil: count whole 400-year eras, then days
    // within the era, with the year starting in March so leap days fall last.
    std::int64_t y = date.year - (date.month <= 2 ? 1 : 0);
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const std::int64_t yoe = y - era * 400;
    const std::int64_t mp = (date.month + 9) % 12;  // March = 0
    const std::int64_t doy = (153 * mp + 2) / 5 + date.day - 1;
    const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

std::uint64_t cycle_rank(std::int64_t cycle, const std::string& prompt_id) {
    // The "v2" salt is the schedule version: change it only on purpose, since
    // it changes every day's prompts for everyone.
    return SplitMix64(fnv1a64("noisefloor-cycle-v2:" + std::to_string(cycle) + ":" + prompt_id)).next();
}

namespace {

// The endless deal of prompts. The pool splits once into two fixed halves,
// by a hash of each id. Every cycle deals a fresh shuffle of the first half,
// then of the second. A prompt dealt late in one cycle (second half) can't
// come back until the whole first half has been dealt in the next, and one
// dealt early can't come back until the second half has, so any prompt
// waits at least half the pool between appearances.
class Deal {
public:
    Deal(const std::vector<Course>& courses, std::size_t count) : count_(count) {
        std::vector<std::pair<std::uint64_t, const Prompt*>> keyed;
        for (const auto& c : courses) {
            for (const auto& p : c.prompts) keyed.emplace_back(fnv1a64("noisefloor-half:" + p.id), &p);
        }
        std::sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second->id < b.second->id;
        });
        for (std::size_t i = 0; i < keyed.size(); ++i) (i < keyed.size() / 2 ? first_ : second_).push_back(keyed[i].second);
        n_ = static_cast<std::int64_t>(keyed.size());
        count_ = std::min(count_, keyed.size());
    }

    std::size_t count() const { return count_; }
    std::size_t pool_size() const { return static_cast<std::size_t>(n_); }

    // The day's prompts: the first count distinct prompts from the day's
    // place in the deal, or from shift places further on. shift > 0 is only
    // used to dodge a set that has been dealt before; sliding along the deal
    // (into fresh shuffles if need be) always reaches a new set eventually.
    std::vector<const Prompt*> day(std::int64_t day_number, std::int64_t shift = 0) {
        std::vector<const Prompt*> picks;
        if (n_ == 0 || count_ == 0) return picks;
        // Floor division, so dates before 1970 work the same way.
        const std::int64_t pos = day_number * static_cast<std::int64_t>(count_) + shift;
        std::int64_t cycle = pos >= 0 ? pos / n_ : -((-pos + n_ - 1) / n_);
        std::int64_t offset = pos - cycle * n_;
        while (picks.size() < count_) {
            if (offset == n_) {  // the deal runs into the next cycle's shuffle
                ++cycle;
                offset = 0;
            }
            const Prompt* p = order(cycle)[static_cast<std::size_t>(offset++)];
            // With a small pool a prompt can come back on the same day at a
            // cycle boundary; skip it and take the next one.
            if (std::find(picks.begin(), picks.end(), p) == picks.end()) picks.push_back(p);
        }
        return picks;
    }

private:
    const std::vector<const Prompt*>& order(std::int64_t cycle) {
        auto it = cache_.find(cycle);
        if (it != cache_.end()) return it->second;
        std::vector<const Prompt*> out = shuffled(first_, cycle), rest = shuffled(second_, cycle);
        out.insert(out.end(), rest.begin(), rest.end());
        return cache_.emplace(cycle, std::move(out)).first->second;
    }

    // Ties (a 1 in 2^64 event) fall back to the id.
    static std::vector<const Prompt*> shuffled(const std::vector<const Prompt*>& part, std::int64_t cycle) {
        std::vector<std::pair<std::uint64_t, const Prompt*>> ranked;
        for (auto* p : part) ranked.emplace_back(cycle_rank(cycle, p->id), p);
        std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second->id < b.second->id;
        });
        std::vector<const Prompt*> out;
        for (auto& r : ranked) out.push_back(r.second);
        return out;
    }

    std::size_t count_;
    std::int64_t n_ = 0;
    std::vector<const Prompt*> first_, second_;
    std::map<std::int64_t, std::vector<const Prompt*>> cache_;
};

std::vector<std::string> sorted_ids(const std::vector<const Prompt*>& picks) {
    std::vector<std::string> ids;
    for (auto* p : picks) ids.push_back(p->id);
    std::sort(ids.begin(), ids.end());
    return ids;
}

}  // namespace

std::vector<std::vector<const Prompt*>> daily_schedule(const std::vector<Course>& courses, const Date& from,
                                                      const Date& to, std::size_t count) {
    Deal deal(courses, count);
    std::vector<std::vector<const Prompt*>> out;
    const std::int64_t first = days_since_epoch(from), last = days_since_epoch(to), start = days_since_epoch(kScheduleStart);
    std::set<std::vector<std::string>> seen;
    // History counts from the schedule's start, so every date is computed the same way.
    for (std::int64_t d = std::min(first, start); d <= last; ++d) {
        std::vector<const Prompt*> picks = deal.day(d);
        if (d >= start) {
            // Never deal a set that has been dealt before: slide the day's window
            // along the deal until the set is new. The cap only matters for a
            // pool too small to have enough sets (a handful of prompts); with
            // the real banks a new set turns up within a few steps.
            const std::int64_t cap = 64 * static_cast<std::int64_t>(courses.empty() ? 1 : deal.pool_size());
            std::vector<const Prompt*> first_try = picks;
            bool fresh = seen.insert(sorted_ids(picks)).second;
            for (std::int64_t shift = 1; !fresh && shift <= cap; ++shift) {
                picks = deal.day(d, shift);
                fresh = seen.insert(sorted_ids(picks)).second;
            }
            if (!fresh) picks = first_try;
        }
        if (d >= first) out.push_back(std::move(picks));
    }
    return out;
}

std::vector<const Prompt*> daily_prompts(const std::vector<Course>& courses, const Date& date, std::size_t count) {
    if (days_since_epoch(date) < days_since_epoch(kScheduleStart)) return Deal(courses, count).day(days_since_epoch(date));
    return daily_schedule(courses, kScheduleStart, date, count).back();
}

std::vector<const Prompt*> practice_prompts(const Course& course, std::uint64_t seed, std::size_t count) {
    std::vector<const Prompt*> pool;
    for (const auto& p : course.prompts) pool.push_back(&p);
    SplitMix64 rng(seed);
    return pick(std::move(pool), rng, count);
}

}  // namespace noisefloor
