#include "noisefloor/scoring.hpp"

#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <stdexcept>

namespace noisefloor {

int points_for_share(double p) {
    if (!(p > 0.0 && p <= 1.0)) throw std::invalid_argument("share must be in (0, 1]");
    double points = std::round(10.0 * std::log2(1.0 / p));
    return static_cast<int>(std::clamp(points, static_cast<double>(kMinPoints), static_cast<double>(kMaxPoints)));
}

void AnswerStats::add(const std::string& prompt_id, const std::string& answer_id, std::uint64_t n) {
    counts_[prompt_id][answer_id] += n;
}

std::uint64_t AnswerStats::count(const std::string& prompt_id, const std::string& answer_id) const {
    auto p = counts_.find(prompt_id);
    if (p == counts_.end()) return 0;
    auto a = p->second.find(answer_id);
    return a == p->second.end() ? 0 : a->second;
}

std::uint64_t AnswerStats::total(const std::string& prompt_id) const {
    auto p = counts_.find(prompt_id);
    if (p == counts_.end()) return 0;
    std::uint64_t sum = 0;
    for (const auto& [answer, n] : p->second) sum += n;
    return sum;
}

void AnswerStats::save(std::ostream& out) const {
    for (const auto& [prompt, answers] : counts_) {
        for (const auto& [answer, n] : answers) out << prompt << '\t' << answer << '\t' << n << '\n';
    }
}

void AnswerStats::load(std::istream& in) {
    std::string line;
    int line_number = 0;
    while (std::getline(in, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto tab1 = line.find('\t');
        auto tab2 = tab1 == std::string::npos ? std::string::npos : line.find('\t', tab1 + 1);
        if (tab2 == std::string::npos) {
            throw std::runtime_error("stats line " + std::to_string(line_number) + ": expected 3 tab-separated fields");
        }
        std::string count_text = line.substr(tab2 + 1);
        std::uint64_t n = 0;
        try {
            std::size_t used = 0;
            n = std::stoull(count_text, &used);
            if (used != count_text.size() || count_text.front() == '-') throw std::invalid_argument("bad count");
        } catch (const std::exception&) {
            throw std::runtime_error("stats line " + std::to_string(line_number) + ": bad count '" + count_text + "'");
        }
        add(line.substr(0, tab1), line.substr(tab1 + 1, tab2 - tab1 - 1), n);
    }
}

double estimated_share(const Prompt& prompt, std::size_t answer, const AnswerStats& stats, double prior_strength) {
    const Answer& a = prompt.answers.at(answer);
    double prior = static_cast<double>(a.weight) / prompt.total_weight();
    double n = static_cast<double>(stats.count(prompt.id, a.id()));
    double total = static_cast<double>(stats.total(prompt.id));
    return (n + prior_strength * prior) / (total + prior_strength);
}

long depth_metres(long total_points) { return std::lround(static_cast<double>(total_points) * kMetresPerPoint); }

const char* ocean_zone(double metres) {
    if (metres < 200) return "Sunlight";
    if (metres < 1000) return "Twilight";
    if (metres < 4000) return "Midnight";
    if (metres < 6000) return "Abyssal";
    return "Hadal";
}

}  // namespace noisefloor
