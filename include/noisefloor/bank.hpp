#pragma once
// bank.hpp
//
// Prompt banks: one plain-text file per course, in game/banks/. Format
// ('#' starts a comment line):
//
//   course <CODE> | <title>
//   prompt <id> | <question text>
//   note <one-line study fact, shown after the answers are revealed>
//   answer <weight> | <display name> | <alias> | <alias> ...
//
// Every `prompt` needs at least kMinAnswers `answer` lines after it. The
// weight is a hand-estimated popularity prior (DESIGN_DECISIONS.md #3).
// Aliases are compared after normalize(), so "K-map" and "k map" are the
// same alias, and listing both is an error rather than a silent duplicate.

#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace noisefloor {

// Fewer accepted answers than this and "rarity" stops meaning anything.
constexpr std::size_t kMinAnswers = 6;

struct Answer {
    std::string display;               // as written in the bank, e.g. "D flip-flop"
    std::vector<std::string> aliases;  // normalized; aliases[0] is the normalized display name
    int weight = 0;

    // Stable key for answer counts. The normalized display name.
    const std::string& id() const { return aliases.front(); }
};

struct Prompt {
    std::string id;  // unique across all banks, e.g. "dl-gate"
    std::string course_code;
    std::string course_title;
    std::string text;
    std::string note;
    std::vector<Answer> answers;

    int total_weight() const;
};

struct Course {
    std::string code;
    std::string title;
    std::vector<Prompt> prompts;
};

// A malformed bank. what() includes "<source>:<line>: ".
class BankError : public std::runtime_error {
public:
    BankError(const std::string& source, int line, const std::string& message)
        : std::runtime_error(source + ":" + std::to_string(line) + ": " + message), line_(line) {}
    int line() const noexcept { return line_; }

private:
    int line_;
};

// source_name is only used in error messages.
Course parse_bank(std::string_view text, const std::string& source_name = "<bank>");
Course load_bank_file(const std::filesystem::path& path);

// Every *.bank file in dir, sorted by course code. Throws if two banks share
// a course code or a prompt id, since ids key the answer counts.
std::vector<Course> load_bank_dir(const std::filesystem::path& dir);

// Matching what the player typed against a prompt's answers.
struct Match {
    enum class Kind {
        Exact,      // equal to an alias after normalization
        Typo,       // within max_typos() of exactly one answer
        Ambiguous,  // equally close to two or more answers; rejected, not guessed
        None,
    };
    Kind kind = Kind::None;
    std::size_t answer = 0;               // valid for Exact and Typo
    std::vector<std::size_t> candidates;  // filled for Ambiguous
};

Match match_answer(const Prompt& prompt, std::string_view input);

}  // namespace noisefloor
