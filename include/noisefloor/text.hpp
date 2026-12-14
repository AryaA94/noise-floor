#pragma once
// text.hpp
//
// Turning what a player typed into something comparable with the answer
// list: normalization (case, punctuation, spacing) and a typo-tolerant
// edit distance. See game/DESIGN_DECISIONS.md #2 for why the typo budget
// depends on word length.

#include <cstddef>
#include <string>
#include <string_view>

namespace noisefloor {

// Lowercases ASCII letters, drops apostrophes ("De Morgan's" -> "de morgans"),
// turns every other punctuation character into a space, then collapses runs
// of spaces and trims the ends. Bytes >= 0x80 (UTF-8, e.g. "ζ") are kept as
// they are, so non-ASCII aliases still match exactly.
std::string normalize(std::string_view text);

// Optimal string alignment distance: the minimum number of single-character
// insertions, deletions, substitutions, or swaps of two adjacent characters
// needed to turn a into b. "teh" -> "the" is 1 (one swap), not 2.
std::size_t edit_distance(std::string_view a, std::string_view b);

// How many typos to forgive when matching against an alias of this
// (normalized) length: 0 below 5 characters, 1 up to 8, 2 from 9 up.
std::size_t max_typos(std::size_t length);

}  // namespace noisefloor
