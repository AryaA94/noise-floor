#pragma once
// problems.hpp
//
// Exam prep: calculation problems with random component values, scored on
// how accurate the answer is instead of how rare (DESIGN_DECISIONS.md #9).
// Each generator ("kind") builds one problem: the question, the exact
// answer, the worked solution, and the random inputs it used.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "noisefloor/daily.hpp"

namespace noisefloor {

struct Problem {
    std::string kind;  // generator id, e.g. "rc-cutoff"
    std::string course_code;
    std::string text;
    double answer = 0;       // in the base unit of `unit` (Hz, not kHz)
    std::string unit;        // "Hz", "Ω", "%", "dB", "" for a plain number
    bool si_prefix = true;   // show the answer as "4.7 kΩ" (false for %, dB, °, counts)
    std::string working;     // worked solution, shown after answering
    std::map<std::string, double> given;  // the random inputs, so tests can recompute the answer
};

// Answers off by more than this fraction score nothing.
constexpr double kPrecisionTolerance = 0.25;
// Per-problem timer for exam prep: long enough to use a calculator.
constexpr double kExamTimeLimit = 90.0;

// Course codes that have generators, sorted.
std::vector<std::string> problem_courses();
// The generator ids for one course (empty for an unknown course).
std::vector<std::string> problem_kinds(const std::string& course_code);

// One problem of the given kind. Throws std::invalid_argument for an unknown kind.
Problem make_problem(const std::string& kind, SplitMix64& rng);

// count problems for a course, cycling through its kinds in shuffled order
// so a set repeats a kind only after using all of them.
std::vector<Problem> problem_set(const std::string& course_code, std::uint64_t seed, std::size_t count);

// What a player typed, as a number in base units: "338.6", "4.7k", "4.7 kΩ",
// "100 nF", "2.2MEG", "5 µs", "-6 dB", "1,000". The SI prefix is
// case-sensitive (m is milli, M is mega), and anything after it is ignored
// as a unit name. Nothing for text without a leading number.
std::optional<double> parse_quantity(std::string_view text);

// 4 significant figures, with an SI prefix (f to G) when si_prefix is set:
// (4700, "Ω") -> "4.7 kΩ", (-6.0206, "dB", false) -> "-6.021 dB".
std::string format_quantity(double value, const std::string& unit, bool si_prefix = true, int significant = 4);

// How far off an answer was, as shown to the player: "0.31%", "12%", "3039%".
std::string format_error(double typed, double truth);

// 100 within 0.1% of the truth, 33 fewer per tenfold more error,
// down to 20 at the 25% tolerance, and 0 beyond it.
int precision_points(double typed, double truth);

}  // namespace noisefloor
