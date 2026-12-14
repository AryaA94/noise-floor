#include "noisefloor/bank.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <unordered_map>

#include "noisefloor/text.hpp"

namespace noisefloor {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::vector<std::string> split_fields(std::string_view s) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true) {
        std::size_t bar = s.find('|', start);
        fields.emplace_back(trim(s.substr(start, bar == std::string_view::npos ? std::string_view::npos : bar - start)));
        if (bar == std::string_view::npos) break;
        start = bar + 1;
    }
    return fields;
}

// A prompt is only checked once it's complete, i.e. when the next prompt
// starts or the file ends.
void finish_prompt(const Course& course, const std::string& source, int prompt_line) {
    if (course.prompts.empty()) return;
    const Prompt& p = course.prompts.back();
    if (p.answers.size() < kMinAnswers) {
        throw BankError(source, prompt_line,
                        "prompt '" + p.id + "' has " + std::to_string(p.answers.size()) + " answers, needs at least " +
                            std::to_string(kMinAnswers));
    }
}

}  // namespace

int Prompt::total_weight() const {
    int total = 0;
    for (const auto& a : answers) total += a.weight;
    return total;
}

Course parse_bank(std::string_view text, const std::string& source) {
    Course course;
    int line_number = 0;
    int prompt_line = 0;
    std::unordered_map<std::string, std::string> alias_owner;  // within the current prompt

    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t eol = text.find('\n', pos);
        std::string_view line = trim(text.substr(pos, eol == std::string_view::npos ? std::string_view::npos : eol - pos));
        pos = (eol == std::string_view::npos) ? text.size() + 1 : eol + 1;
        ++line_number;
        if (line.empty() || line.front() == '#') continue;

        std::size_t space = line.find_first_of(" \t");
        std::string_view keyword = line.substr(0, space);
        std::string_view rest = space == std::string_view::npos ? std::string_view{} : trim(line.substr(space));

        if (keyword == "course") {
            if (!course.code.empty()) throw BankError(source, line_number, "a bank holds one course; 'course' appears twice");
            auto f = split_fields(rest);
            if (f.size() != 2 || f[0].empty() || f[1].empty()) {
                throw BankError(source, line_number, "expected 'course <CODE> | <title>'");
            }
            course.code = f[0];
            course.title = f[1];
        } else if (keyword == "prompt") {
            if (course.code.empty()) throw BankError(source, line_number, "'prompt' before 'course'");
            finish_prompt(course, source, prompt_line);
            auto f = split_fields(rest);
            if (f.size() != 2 || f[0].empty() || f[1].empty()) {
                throw BankError(source, line_number, "expected 'prompt <id> | <question>'");
            }
            if (f[0].find_first_of(" \t") != std::string::npos) {
                throw BankError(source, line_number, "prompt id '" + f[0] + "' contains whitespace");
            }
            Prompt p;
            p.id = f[0];
            p.course_code = course.code;
            p.course_title = course.title;
            p.text = f[1];
            course.prompts.push_back(std::move(p));
            prompt_line = line_number;
            alias_owner.clear();
        } else if (keyword == "note") {
            if (course.prompts.empty()) throw BankError(source, line_number, "'note' before any 'prompt'");
            if (!course.prompts.back().note.empty()) throw BankError(source, line_number, "prompt already has a note");
            course.prompts.back().note = std::string(rest);
        } else if (keyword == "answer") {
            if (course.prompts.empty()) throw BankError(source, line_number, "'answer' before any 'prompt'");
            auto f = split_fields(rest);
            if (f.size() < 2) throw BankError(source, line_number, "expected 'answer <weight> | <name> | <alias>...'");

            Answer a;
            a.display = f[1];
            try {
                std::size_t used = 0;
                a.weight = std::stoi(f[0], &used);
                if (used != f[0].size()) throw std::invalid_argument("trailing characters");
            } catch (const std::exception&) {
                throw BankError(source, line_number, "weight '" + f[0] + "' is not a whole number");
            }
            if (a.weight <= 0) throw BankError(source, line_number, "weight must be positive");

            for (std::size_t i = 1; i < f.size(); ++i) {
                std::string alias = normalize(f[i]);
                if (alias.empty()) throw BankError(source, line_number, "empty alias in field " + std::to_string(i + 1));
                auto [it, inserted] = alias_owner.emplace(alias, a.display);
                if (!inserted) {
                    throw BankError(source, line_number,
                                    "alias '" + f[i] + "' normalizes to '" + alias + "', already used by '" + it->second + "'");
                }
                a.aliases.push_back(std::move(alias));
            }
            course.prompts.back().answers.push_back(std::move(a));
        } else {
            throw BankError(source, line_number, "unknown keyword '" + std::string(keyword) + "'");
        }
    }

    if (course.code.empty()) throw BankError(source, line_number, "no 'course' line");
    finish_prompt(course, source, prompt_line);
    if (course.prompts.empty()) throw BankError(source, line_number, "course has no prompts");
    return course;
}

Course load_bank_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open bank file " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return parse_bank(ss.str(), path.filename().string());
}

std::vector<Course> load_bank_dir(const std::filesystem::path& dir) {
    if (!std::filesystem::is_directory(dir)) throw std::runtime_error("bank directory not found: " + dir.string());
    std::vector<Course> courses;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".bank") {
            courses.push_back(load_bank_file(entry.path()));
        }
    }
    if (courses.empty()) throw std::runtime_error("no .bank files in " + dir.string());
    std::sort(courses.begin(), courses.end(), [](const Course& a, const Course& b) { return a.code < b.code; });

    std::set<std::string> codes, prompt_ids;
    for (const auto& c : courses) {
        if (!codes.insert(c.code).second) throw std::runtime_error("two banks use course code " + c.code);
        for (const auto& p : c.prompts) {
            if (!prompt_ids.insert(p.id).second) throw std::runtime_error("prompt id '" + p.id + "' is used twice");
        }
    }
    return courses;
}

Match match_answer(const Prompt& prompt, std::string_view input) {
    Match m;
    std::string typed = normalize(input);
    if (typed.empty()) return m;

    for (std::size_t i = 0; i < prompt.answers.size(); ++i) {
        for (const auto& alias : prompt.answers[i].aliases) {
            if (alias == typed) {
                m.kind = Match::Kind::Exact;
                m.answer = i;
                return m;
            }
        }
    }

    // No exact hit: find each answer's closest alias that's within that
    // alias's typo budget, then keep the answer(s) at the smallest distance.
    std::size_t best = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> closest;
    for (std::size_t i = 0; i < prompt.answers.size(); ++i) {
        std::size_t answer_best = std::numeric_limits<std::size_t>::max();
        for (const auto& alias : prompt.answers[i].aliases) {
            std::size_t d = edit_distance(typed, alias);
            if (d <= max_typos(alias.size())) answer_best = std::min(answer_best, d);
        }
        if (answer_best < best) {
            best = answer_best;
            closest = {i};
        } else if (answer_best == best && answer_best != std::numeric_limits<std::size_t>::max()) {
            closest.push_back(i);
        }
    }

    if (closest.size() == 1) {
        m.kind = Match::Kind::Typo;
        m.answer = closest.front();
    } else if (closest.size() > 1) {
        m.kind = Match::Kind::Ambiguous;
        m.candidates = std::move(closest);
    }
    return m;
}

}  // namespace noisefloor
