// Noise Floor CLI
//
// Usage:
//   noisefloor daily  [--date YYYY-MM-DD] [common flags]
//   noisefloor course <CODE> [--count N] [--seed N] [common flags]
//   noisefloor exam   <CODE> [--count N] [--seed N] [--players a,b] [--time s]
//   noisefloor courses
//
// daily and course score rarity. exam is the exam-prep mode: calculation
// problems with random values, scored on accuracy (default timer 90 s).
//
// Common flags:
//   --players a,b,c   pass-and-play with friends (default: one player, "you")
//   --time <seconds>  per-answer timer, 0 for none (default 30)
//   --stats <path>    file of past answer counts; read before, updated after
//   --banks <dir>     prompt banks (default: game/banks in the source tree)

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "noisefloor/bank.hpp"
#include "noisefloor/daily.hpp"
#include "noisefloor/problems.hpp"
#include "noisefloor/scoring.hpp"
#include "noisefloor/session.hpp"

using namespace noisefloor;

namespace {

void print_usage() {
    std::cerr << "usage:\n"
              << "  noisefloor daily  [--date YYYY-MM-DD] [--players a,b] [--time s] [--stats path] [--banks dir]\n"
              << "  noisefloor course <CODE> [--count N] [--seed N] [--players a,b] [--time s] [--stats path] [--banks dir]\n"
              << "  noisefloor exam <CODE> [--count N] [--seed N] [--players a,b] [--time s]\n"
              << "  noisefloor courses [--banks dir]\n";
}

std::string get_flag(const std::vector<std::string>& args, const std::string& flag, const std::string& fallback = "") {
    for (std::size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == flag) return args[i + 1];
    }
    return fallback;
}

std::vector<std::string> split_names(const std::string& list) {
    std::vector<std::string> names;
    std::size_t start = 0;
    while (start <= list.size()) {
        std::size_t comma = list.find(',', start);
        std::string name = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!name.empty()) names.push_back(name);
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return names;
}

double steady_seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty()) {
        print_usage();
        return 2;
    }
    const std::string& command = args[0];

    std::vector<Course> courses;
    try {
        courses = load_bank_dir(get_flag(args, "--banks", NOISEFLOOR_BANKS_DIR));
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }

    if (command == "courses") {
        auto exam_courses = problem_courses();
        for (const auto& c : courses) {
            bool exam = std::find(exam_courses.begin(), exam_courses.end(), c.code) != exam_courses.end();
            std::cout << c.code << "  " << c.title << "  (" << c.prompts.size() << " prompts"
                      << (exam ? ", " + std::to_string(problem_kinds(c.code).size()) + " problem types" : std::string())
                      << ")\n";
        }
        return 0;
    }

    if (command == "exam") {
        if (args.size() < 2 || problem_kinds(args[1]).empty()) {
            std::cerr << "exam needs a course with problems:";
            for (const auto& code : problem_courses()) std::cerr << " " << code;
            std::cerr << "\n";
            return 2;
        }
        SessionOptions options;
        std::vector<Problem> problems;
        try {
            options.time_limit_s = std::stod(get_flag(args, "--time", std::to_string(kExamTimeLimit)));
            std::size_t count = std::stoul(get_flag(args, "--count", "8"));
            std::string seed_text = get_flag(args, "--seed");
            std::uint64_t seed = seed_text.empty() ? static_cast<std::uint64_t>(
                                                         std::chrono::system_clock::now().time_since_epoch().count())
                                                   : std::stoull(seed_text);
            problems = problem_set(args[1], seed, count);
        } catch (const std::exception& e) {
            std::cerr << "bad number in flags: " << e.what() << "\n";
            return 2;
        }
        std::vector<std::string> players = split_names(get_flag(args, "--players", "you"));
        if (players.empty()) players = {"you"};
        std::cout << "Noise Floor exam prep, " << args[1]
                  << "\nWork each one out. The closer your answer, the deeper you dive.\n";
        try {
            play_precision_session(problems, players, options, std::cin, std::cout, steady_seconds);
        } catch (const InputClosed&) {
            std::cout << "\nStopped early.\n";
            return 1;
        }
        return 0;
    }

    std::vector<const Prompt*> prompts;
    SessionOptions options;
    std::string heading;
    try {
        options.time_limit_s = std::stod(get_flag(args, "--time", "30"));
        if (command == "daily") {
            std::string date_text = get_flag(args, "--date");
            auto date = date_text.empty() ? std::optional<Date>(today_local()) : parse_date(date_text);
            if (!date) {
                std::cerr << "bad --date '" << date_text << "', expected YYYY-MM-DD\n";
                return 2;
            }
            prompts = daily_prompts(courses, *date);
            heading = "Noise Floor daily, " + date->iso();
        } else if (command == "course" && args.size() >= 2) {
            const Course* course = nullptr;
            for (const auto& c : courses) {
                if (c.code == args[1]) course = &c;
            }
            if (!course) {
                std::cerr << "no course '" << args[1] << "'. Run 'noisefloor courses' to list them.\n";
                return 2;
            }
            std::size_t count = std::stoul(get_flag(args, "--count", std::to_string(course->prompts.size())));
            std::string seed_text = get_flag(args, "--seed");
            std::uint64_t seed = seed_text.empty() ? static_cast<std::uint64_t>(
                                                         std::chrono::system_clock::now().time_since_epoch().count())
                                                   : std::stoull(seed_text);
            prompts = practice_prompts(*course, seed, count);
            options.reveal_all = true;
            heading = "Noise Floor practice, " + course->code + " " + course->title;
        } else {
            print_usage();
            return 2;
        }
    } catch (const std::exception& e) {
        std::cerr << "bad number in flags: " << e.what() << "\n";
        return 2;
    }

    std::vector<std::string> players = split_names(get_flag(args, "--players", "you"));
    if (players.empty()) players = {"you"};

    AnswerStats stats;
    std::string stats_path = get_flag(args, "--stats");
    if (!stats_path.empty()) {
        std::ifstream in(stats_path);
        if (in) {
            try {
                stats.load(in);
            } catch (const std::exception& e) {
                std::cerr << stats_path << ": " << e.what() << "\n";
                return 1;
            }
        }
    }

    std::cout << heading << "\nName something on the list that nobody else will. Rarer answers score more.\n";
    int status = 0;
    try {
        play_session(prompts, players, stats, options, std::cin, std::cout, steady_seconds);
    } catch (const InputClosed&) {
        std::cout << "\nStopped early.\n";
        status = 1;
    }

    if (!stats_path.empty()) {
        std::ofstream out(stats_path);
        stats.save(out);
        if (!out) {
            std::cerr << "could not write " << stats_path << "\n";
            return 1;
        }
    }
    return status;
}
