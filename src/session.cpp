#include "noisefloor/session.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <istream>
#include <numeric>
#include <optional>
#include <ostream>
#include <sstream>

namespace noisefloor {

namespace {

std::string read_line(std::istream& in) {
    std::string line;
    if (!std::getline(in, line)) throw InputClosed();
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return line;
}

// One player's turn at one prompt. Returns the answer index, or nothing for
// a pass, a timeout, or a blank line.
std::optional<std::size_t> take_turn(const Prompt& prompt, const std::string& player, const SessionOptions& options,
                                     std::istream& in, std::ostream& out, const Clock& clock) {
    const bool timed = options.time_limit_s > 0;
    const double start = clock();
    double penalty = 0;
    while (true) {
        out << player << "> " << std::flush;
        std::string line = read_line(in);
        double used = clock() - start + penalty;
        if (timed && used > options.time_limit_s) {
            out << "Time's up.\n";
            return std::nullopt;
        }
        Match m = match_answer(prompt, line);
        switch (m.kind) {
            case Match::Kind::Exact:
                return m.answer;
            case Match::Kind::Typo:
                out << "Counted as \"" << prompt.answers[m.answer].display << "\".\n";
                return m.answer;
            case Match::Kind::Ambiguous: {
                out << "That's close to more than one answer (";
                for (std::size_t i = 0; i < m.candidates.size(); ++i) {
                    out << (i ? ", " : "") << prompt.answers[m.candidates[i]].display;
                }
                out << "). Type it more exactly.\n";
                break;
            }
            case Match::Kind::None:
                if (line.find_first_not_of(" \t") == std::string::npos) {
                    out << "Passed.\n";
                    return std::nullopt;
                }
                if (timed) {
                    penalty += options.wrong_penalty_s;
                    double left = options.time_limit_s - (clock() - start + penalty);
                    if (left <= 0) {
                        out << "Not on the list, and that's your time.\n";
                        return std::nullopt;
                    }
                    out << "Not on the list (-" << options.wrong_penalty_s << " s, " << std::fixed
                        << std::setprecision(0) << left << " s left).\n"
                        << std::defaultfloat;
                } else {
                    out << "Not on the list.\n";
                }
                break;
        }
    }
}

void reveal(const Prompt& prompt, const AnswerStats& stats, const SessionOptions& options, std::ostream& out) {
    std::vector<std::size_t> order(prompt.answers.size());
    std::iota(order.begin(), order.end(), 0);
    std::vector<double> share(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) share[i] = estimated_share(prompt, i, stats);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return share[a] > share[b]; });

    std::size_t shown = options.reveal_all ? order.size() : std::min(options.reveal_top, order.size());
    out << (options.reveal_all ? "Every accepted answer" : "Most common answers") << ":\n";
    for (std::size_t k = 0; k < shown; ++k) {
        std::size_t i = order[k];
        out << "  " << std::left << std::setw(30) << prompt.answers[i].display << std::right << std::setw(4)
            << static_cast<int>(std::lround(share[i] * 100)) << "%  " << std::setw(3) << points_for_share(share[i])
            << " pts\n";
    }
    if (shown < order.size()) out << "  ...and " << order.size() - shown << " rarer ones.\n";
    if (!prompt.note.empty()) out << "Note: " << prompt.note << "\n";
}

void print_final(const std::vector<PlayerResult>& results, std::ostream& out) {
    out << "\nFinal scores:\n";
    std::vector<std::size_t> rank(results.size());
    std::iota(rank.begin(), rank.end(), 0);
    std::stable_sort(rank.begin(), rank.end(),
                     [&](std::size_t a, std::size_t b) { return results[a].total() > results[b].total(); });
    for (std::size_t i : rank) {
        long m = depth_metres(results[i].total());
        out << "  " << share_line(results[i]) << "  (" << ocean_zone(static_cast<double>(m)) << " zone)\n";
    }
}

}  // namespace

std::string unit_hint(const Problem& problem) {
    if (problem.unit.empty()) return "a plain number";
    if (problem.unit == "°") return "degrees";
    return problem.unit;
}

int PlayerResult::total() const { return std::accumulate(points.begin(), points.end(), 0); }

std::vector<PlayerResult> play_session(const std::vector<const Prompt*>& prompts, const std::vector<std::string>& players,
                                       AnswerStats& stats, const SessionOptions& options, std::istream& in,
                                       std::ostream& out, const Clock& clock) {
    std::vector<PlayerResult> results;
    for (const auto& name : players) results.push_back({name, {}});
    const bool party = players.size() > 1;

    for (std::size_t q = 0; q < prompts.size(); ++q) {
        const Prompt& prompt = *prompts[q];
        std::vector<std::optional<std::size_t>> given(players.size());

        for (std::size_t p = 0; p < players.size(); ++p) {
            out << "\n[" << q + 1 << "/" << prompts.size() << "] " << prompt.course_code << " " << prompt.course_title
                << "\n"
                << prompt.text << "\n";
            if (options.time_limit_s > 0) {
                out << "(" << options.time_limit_s << " s. Wrong answers cost " << options.wrong_penalty_s
                    << " s. Blank line to pass.)\n";
            }
            given[p] = take_turn(prompt, players[p], options, in, out, clock);

            if (party && p + 1 < players.size()) {
                // Push this player's answer off screen before the next one looks.
                out << "Pass to " << players[p + 1] << " and press Enter.";
                read_line(in);
                out << std::string(40, '\n');
            }
        }

        for (const auto& g : given) {
            if (g) stats.add(prompt.id, prompt.answers[*g].id());
        }

        out << "\n";
        for (std::size_t p = 0; p < players.size(); ++p) {
            int pts = given[p] ? answer_points(prompt, *given[p], stats) : 0;
            results[p].points.push_back(pts);
            out << "  " << std::left << std::setw(12) << players[p] << std::setw(30)
                << (given[p] ? prompt.answers[*given[p]].display : std::string("(no answer)")) << std::right
                << std::setw(4) << pts << " pts  " << format_metres(depth_metres(results[p].total())) << "\n";
        }
        reveal(prompt, stats, options, out);
    }

    print_final(results, out);
    return results;
}

std::vector<PlayerResult> play_precision_session(const std::vector<Problem>& problems,
                                                 const std::vector<std::string>& players,
                                                 const SessionOptions& options, std::istream& in, std::ostream& out,
                                                 const Clock& clock) {
    std::vector<PlayerResult> results;
    for (const auto& name : players) results.push_back({name, {}});
    const bool party = players.size() > 1;
    const bool timed = options.time_limit_s > 0;

    for (std::size_t q = 0; q < problems.size(); ++q) {
        const Problem& problem = problems[q];
        std::vector<std::optional<double>> typed(players.size());

        for (std::size_t p = 0; p < players.size(); ++p) {
            out << "\n[" << q + 1 << "/" << problems.size() << "] " << problem.course_code << "\n"
                << problem.text << "\n";
            out << "(Answer in " << unit_hint(problem);
            if (problem.si_prefix) out << ". Prefixes like k, m and u work";
            if (timed) out << ". " << options.time_limit_s << " s";
            out << ".)\n";
            const double start = clock();
            while (true) {
                out << players[p] << "> " << std::flush;
                std::string line = read_line(in);
                if (timed && clock() - start > options.time_limit_s) {
                    out << "Time's up.\n";
                    break;
                }
                if (line.find_first_not_of(" \t") == std::string::npos) {
                    out << "Passed.\n";
                    break;
                }
                auto value = parse_quantity(line);
                if (!value) {
                    out << "Type a number, like 4.7k or 0.0047.\n";
                    continue;
                }
                typed[p] = value;
                break;
            }
            if (party && p + 1 < players.size()) {
                out << "Pass to " << players[p + 1] << " and press Enter.";
                read_line(in);
                out << std::string(40, '\n');
            }
        }

        out << "\nAnswer: " << format_quantity(problem.answer, problem.unit, problem.si_prefix) << "\n";
        for (std::size_t p = 0; p < players.size(); ++p) {
            int pts = typed[p] ? precision_points(*typed[p], problem.answer) : 0;
            results[p].points.push_back(pts);
            out << "  " << std::left << std::setw(12) << players[p] << std::setw(30);
            if (typed[p]) {
                std::ostringstream what;
                what << format_quantity(*typed[p], problem.unit, problem.si_prefix) << " (off by "
                     << format_error(*typed[p], problem.answer) << ")";
                out << what.str();
            } else {
                out << "(no answer)";
            }
            out << std::right << std::setw(4) << pts << " pts  " << format_metres(depth_metres(results[p].total()))
                << "\n";
        }
        out << "Working: " << problem.working << "\n";
    }

    print_final(results, out);
    return results;
}

std::string format_metres(long metres) {
    std::string digits = std::to_string(metres < 0 ? -metres : metres), grouped;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) grouped += ',';
        grouped += digits[i];
    }
    return (metres < 0 ? "-" : "") + grouped + " m";
}

std::string share_line(const PlayerResult& result) {
    static const char* const kBlocks[] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    std::string bars;
    for (int pts : result.points) {
        if (pts <= 0) {
            bars += "_";
        } else {
            int level = (std::clamp(pts, kMinPoints, kMaxPoints) - kMinPoints) * 7 / (kMaxPoints - kMinPoints);
            bars += kBlocks[level];
        }
    }
    return result.name + "  " + bars + "  " + std::to_string(result.total()) + " pts  " +
           format_metres(depth_metres(result.total()));
}

}  // namespace noisefloor
