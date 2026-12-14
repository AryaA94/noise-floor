#pragma once
// scoring.hpp
//
// Rarity scoring. Two steps, each in DESIGN_DECISIONS.md:
//
//   1. Estimate the share p of players who give an answer, blending the
//      bank's hand-made prior with real answer counts (#3):
//          p = (count + kPriorStrength * weight / total_weight)
//              / (total_count + kPriorStrength)
//   2. Turn p into points by its information content (#4):
//          points = clamp(round(10 * log2(1 / p)), 10, 100)
//      so each halving of an answer's popularity is worth 10 more points.

#include <cstdint>
#include <iosfwd>
#include <map>
#include <string>

#include "noisefloor/bank.hpp"

namespace noisefloor {

// How many real answers the prior is "worth". With fewer counted answers
// than this the prior dominates; with many more, the counts do.
constexpr double kPriorStrength = 25.0;
constexpr int kMinPoints = 10;
constexpr int kMaxPoints = 100;

// p must be in (0, 1].
int points_for_share(double p);

// How many times each answer to each prompt has been given.
class AnswerStats {
public:
    void add(const std::string& prompt_id, const std::string& answer_id, std::uint64_t n = 1);
    std::uint64_t count(const std::string& prompt_id, const std::string& answer_id) const;
    std::uint64_t total(const std::string& prompt_id) const;

    // One "<prompt id>\t<answer id>\t<count>" line per entry. load() adds to
    // whatever is already held; a malformed line throws std::runtime_error.
    void save(std::ostream& out) const;
    void load(std::istream& in);

private:
    std::map<std::string, std::map<std::string, std::uint64_t>> counts_;
};

double estimated_share(const Prompt& prompt, std::size_t answer, const AnswerStats& stats,
                       double prior_strength = kPriorStrength);

inline int answer_points(const Prompt& prompt, std::size_t answer, const AnswerStats& stats) {
    return points_for_share(estimated_share(prompt, answer, stats));
}

// The dive (DESIGN_DECISIONS.md #10). Points become metres below the
// surface, scaled so a perfect daily set (7 x 100 points) reaches the
// bottom of the Challenger Deep exactly.
constexpr double kChallengerDeepMetres = 10935.0;
constexpr double kMetresPerPoint = kChallengerDeepMetres / 700.0;

// Rounded to the nearest metre.
long depth_metres(long total_points);

// The ocean zone a depth falls in: "Sunlight" (0-200 m), "Twilight"
// (200-1,000), "Midnight" (1,000-4,000), "Abyssal" (4,000-6,000),
// "Hadal" (6,000 and below). Each boundary belongs to the deeper zone.
const char* ocean_zone(double metres);

}  // namespace noisefloor
