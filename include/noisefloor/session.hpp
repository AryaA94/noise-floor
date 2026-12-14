#pragma once
// session.hpp
//
// The play loop: ask each prompt to each player, check the answers, score
// them by rarity, reveal the common answers and the study note. Input,
// output and the clock are all passed in, so a test can play a whole
// session from a script with a fake clock.

#include <functional>
#include <iosfwd>
#include <stdexcept>
#include <string>
#include <vector>

#include "noisefloor/bank.hpp"
#include "noisefloor/problems.hpp"
#include "noisefloor/scoring.hpp"

namespace noisefloor {

struct SessionOptions {
    double time_limit_s = 30.0;     // per player per prompt; 0 turns the timer off
    double wrong_penalty_s = 5.0;   // taken off the timer for each answer that isn't on the list
    std::size_t reveal_top = 5;     // how many of the most common answers to show afterwards
    bool reveal_all = false;        // show every accepted answer instead (practice mode)
};

struct PlayerResult {
    std::string name;
    std::vector<int> points;  // one entry per prompt played, 0 for a miss or a pass
    int total() const;
};

// Seconds since any fixed starting point.
using Clock = std::function<double()>;

// Thrown when the input stream ends partway through. Answers already scored
// stay recorded in the stats.
class InputClosed : public std::runtime_error {
public:
    InputClosed() : std::runtime_error("input closed") {}
};

// Each prompt's answers are added to stats before that prompt is scored, so
// players in the same game make each other's shared answers less rare, and
// the order they answered in doesn't matter.
std::vector<PlayerResult> play_session(const std::vector<const Prompt*>& prompts, const std::vector<std::string>& players,
                                       AnswerStats& stats, const SessionOptions& options, std::istream& in,
                                       std::ostream& out, const Clock& clock);

// Exam prep: each player types a number for each problem, scored by
// precision_points(). One answer per problem; text that isn't a number is
// asked again without a penalty. Uses options.time_limit_s (0 for none).
std::vector<PlayerResult> play_precision_session(const std::vector<Problem>& problems,
                                                 const std::vector<std::string>& players,
                                                 const SessionOptions& options, std::istream& in, std::ostream& out,
                                                 const Clock& clock);

// What to answer in, for the prompt: "Hz", "degrees", "a plain number".
std::string unit_hint(const Problem& problem);

// "3,499 m"
std::string format_metres(long metres);

// One line to paste in the group chat, e.g. "Arya  ▂▅█_▃▁▇  312 pts  4,874 m".
// A miss is '_'; scores 10..100 map onto the eight block heights.
std::string share_line(const PlayerResult& result);

}  // namespace noisefloor
