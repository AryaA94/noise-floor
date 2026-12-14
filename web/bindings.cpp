// bindings.cpp
//
// The browser's view of the game: the same noisefloor_core the CLI uses,
// compiled to WebAssembly and exposed to JavaScript through embind. The
// page's script handles only screens, the timer display and storage;
// matching, scoring, the daily set and the share line all happen here.
//
// The prompt banks are packed into the build at /banks (see build_web.sh),
// so the browser loads the very same .bank files the tests check.

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <sstream>
#include <string>
#include <vector>

#include "noisefloor/bank.hpp"
#include "noisefloor/daily.hpp"
#include "noisefloor/problems.hpp"
#include "noisefloor/scoring.hpp"
#include "noisefloor/session.hpp"

using emscripten::val;
using namespace noisefloor;

namespace {

std::vector<Course> g_courses;
AnswerStats g_stats;
std::vector<Problem> g_problems;  // the exam-prep set being played

const Prompt* find_prompt(const std::string& id) {
    for (const auto& c : g_courses) {
        for (const auto& p : c.prompts) {
            if (p.id == id) return &p;
        }
    }
    return nullptr;
}

const Prompt& prompt_or_throw(const std::string& id) {
    const Prompt* p = find_prompt(id);
    if (!p) throw std::runtime_error("unknown prompt " + id);
    return *p;
}

val prompt_object(const Prompt& p) {
    val o = val::object();
    o.set("id", p.id);
    o.set("courseCode", p.course_code);
    o.set("courseTitle", p.course_title);
    o.set("text", p.text);
    o.set("note", p.note);
    o.set("answerCount", static_cast<int>(p.answers.size()));
    return o;
}

val prompt_list(const std::vector<const Prompt*>& prompts) {
    val list = val::array();
    for (auto* p : prompts) list.call<void>("push", prompt_object(*p));
    return list;
}

// Returns "" on success, or the error message.
std::string init(const std::string& dir) {
    try {
        g_courses = load_bank_dir(dir);
        return "";
    } catch (const std::exception& e) {
        return e.what();
    }
}

val courses() {
    val list = val::array();
    for (const auto& c : g_courses) {
        val o = val::object();
        o.set("code", c.code);
        o.set("title", c.title);
        o.set("promptCount", static_cast<int>(c.prompts.size()));
        list.call<void>("push", o);
    }
    return list;
}

std::string today() { return today_local().iso(); }

// null for a malformed date.
val daily(const std::string& iso) {
    auto date = parse_date(iso);
    if (!date) return val::null();
    return prompt_list(daily_prompts(g_courses, *date));
}

val practice(const std::string& code, double seed, int count) {
    for (const auto& c : g_courses) {
        if (c.code == code) {
            return prompt_list(practice_prompts(c, static_cast<std::uint64_t>(seed), static_cast<std::size_t>(count)));
        }
    }
    return val::null();
}

val match(const std::string& prompt_id, const std::string& input) {
    const Prompt& p = prompt_or_throw(prompt_id);
    Match m = match_answer(p, input);
    val o = val::object();
    switch (m.kind) {
        case Match::Kind::Exact: o.set("kind", std::string("exact")); break;
        case Match::Kind::Typo: o.set("kind", std::string("typo")); break;
        case Match::Kind::Ambiguous: o.set("kind", std::string("ambiguous")); break;
        case Match::Kind::None: o.set("kind", std::string("none")); break;
    }
    if (m.kind == Match::Kind::Exact || m.kind == Match::Kind::Typo) {
        o.set("answer", static_cast<int>(m.answer));
        o.set("display", p.answers[m.answer].display);
    }
    val candidates = val::array();
    for (auto i : m.candidates) candidates.call<void>("push", p.answers[i].display);
    o.set("candidates", candidates);
    return o;
}

void record(const std::string& prompt_id, int answer) {
    const Prompt& p = prompt_or_throw(prompt_id);
    g_stats.add(p.id, p.answers.at(static_cast<std::size_t>(answer)).id());
}

int points(const std::string& prompt_id, int answer) {
    return answer_points(prompt_or_throw(prompt_id), static_cast<std::size_t>(answer), g_stats);
}

// Every answer with its estimated share and points, most common first.
val reveal(const std::string& prompt_id) {
    const Prompt& p = prompt_or_throw(prompt_id);
    std::vector<std::size_t> order(p.answers.size());
    std::iota(order.begin(), order.end(), 0);
    std::vector<double> share(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) share[i] = estimated_share(p, i, g_stats);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return share[a] > share[b]; });

    val list = val::array();
    for (auto i : order) {
        val o = val::object();
        o.set("index", static_cast<int>(i));
        o.set("display", p.answers[i].display);
        o.set("share", share[i]);
        o.set("points", points_for_share(share[i]));
        list.call<void>("push", o);
    }
    return list;
}

// Returns "" on success, or the error message (the stats are left empty).
std::string load_stats(const std::string& text) {
    g_stats = AnswerStats{};
    try {
        std::istringstream in(text);
        g_stats.load(in);
        return "";
    } catch (const std::exception& e) {
        g_stats = AnswerStats{};
        return e.what();
    }
}

std::string save_stats() {
    std::ostringstream out;
    g_stats.save(out);
    return out.str();
}

std::string share(const std::string& name, val pts) {
    PlayerResult r{name, {}};
    const int n = pts["length"].as<int>();
    for (int i = 0; i < n; ++i) r.points.push_back(pts[i].as<int>());
    return share_line(r);
}

const Course* find_course(const std::string& code) {
    for (const auto& c : g_courses) {
        if (c.code == code) return &c;
    }
    return nullptr;
}

val problem_course_codes() {
    val list = val::array();
    for (const auto& code : problem_courses()) {
        if (find_course(code)) list.call<void>("push", code);
    }
    return list;
}

// Starts a new exam-prep set; the page gets the questions, not the answers.
val new_problems(const std::string& code, double seed, int count) {
    g_problems = problem_set(code, static_cast<std::uint64_t>(seed), static_cast<std::size_t>(count));
    const Course* course = find_course(code);
    val list = val::array();
    for (std::size_t i = 0; i < g_problems.size(); ++i) {
        const Problem& p = g_problems[i];
        val o = val::object();
        o.set("index", static_cast<int>(i));
        o.set("kind", p.kind);
        o.set("courseCode", p.course_code);
        o.set("courseTitle", course ? course->title : std::string());
        o.set("text", p.text);
        o.set("unitHint", unit_hint(p));
        o.set("siPrefix", p.si_prefix);
        list.call<void>("push", o);
    }
    return list;
}

val check_problem(int index, const std::string& typed) {
    const Problem& p = g_problems.at(static_cast<std::size_t>(index));
    val o = val::object();
    auto value = parse_quantity(typed);
    o.set("parsed", value.has_value());
    if (value) {
        o.set("value", *value);
        o.set("typedText", format_quantity(*value, p.unit, p.si_prefix));
        o.set("errorPct", std::abs(*value - p.answer) / std::abs(p.answer) * 100);
        o.set("errorText", format_error(*value, p.answer));
        o.set("points", precision_points(*value, p.answer));
    }
    return o;
}

val problem_answer(int index) {
    const Problem& p = g_problems.at(static_cast<std::size_t>(index));
    val o = val::object();
    o.set("answerText", format_quantity(p.answer, p.unit, p.si_prefix));
    o.set("working", p.working);
    return o;
}

double depth(int total_points) { return static_cast<double>(depth_metres(total_points)); }
std::string zone(double metres) { return ocean_zone(metres); }
std::string metres_text(double metres) { return format_metres(std::lround(metres)); }

val options() {
    SessionOptions defaults;
    val o = val::object();
    o.set("timeLimit", defaults.time_limit_s);
    o.set("wrongPenalty", defaults.wrong_penalty_s);
    o.set("revealTop", static_cast<int>(defaults.reveal_top));
    o.set("dailyCount", static_cast<int>(kDailyPromptCount));
    o.set("minPoints", kMinPoints);
    o.set("maxPoints", kMaxPoints);
    o.set("examTimeLimit", kExamTimeLimit);
    o.set("bottomMetres", kChallengerDeepMetres);
    o.set("metresPerPoint", kMetresPerPoint);
    return o;
}

}  // namespace

EMSCRIPTEN_BINDINGS(noisefloor) {
    emscripten::function("init", &init);
    emscripten::function("courses", &courses);
    emscripten::function("today", &today);
    emscripten::function("daily", &daily);
    emscripten::function("practice", &practice);
    emscripten::function("match", &match);
    emscripten::function("record", &record);
    emscripten::function("points", &points);
    emscripten::function("reveal", &reveal);
    emscripten::function("loadStats", &load_stats);
    emscripten::function("saveStats", &save_stats);
    emscripten::function("shareLine", &share);
    emscripten::function("options", &options);
    emscripten::function("problemCourses", &problem_course_codes);
    emscripten::function("newProblems", &new_problems);
    emscripten::function("checkProblem", &check_problem);
    emscripten::function("problemAnswer", &problem_answer);
    emscripten::function("depth", &depth);
    emscripten::function("zone", &zone);
    emscripten::function("metresText", &metres_text);
}
