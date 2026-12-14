#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <complex>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <string>

#include "noisefloor/bank.hpp"
#include "noisefloor/problems.hpp"

using namespace noisefloor;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double kPi = 3.14159265358979323846;
using Given = std::map<std::string, double>;
using cd = std::complex<double>;

// Step response of the standard second-order system, written out from the
// closed form, for finding overshoot and peak time by search.
double step_response(double zeta, double wn, double t) {
    double wd = wn * std::sqrt(1 - zeta * zeta);
    return 1 - std::exp(-zeta * wn * t) * (std::cos(wd * t) + zeta / std::sqrt(1 - zeta * zeta) * std::sin(wd * t));
}

// Time of the step response's maximum over its first oscillation, by a
// fine scan and then golden-section refinement.
double argmax_step(double zeta, double wn) {
    double wd = wn * std::sqrt(1 - zeta * zeta);
    double end = 1.5 * kPi / wd, best_t = 0, best = -1;
    for (int i = 1; i <= 20000; ++i) {
        double t = end * i / 20000;
        double y = step_response(zeta, wn, t);
        if (y > best) best = y, best_t = t;
    }
    double a = best_t - end / 20000, b = best_t + end / 20000;
    const double g = (std::sqrt(5.0) - 1) / 2;
    for (int i = 0; i < 100; ++i) {
        double c = b - g * (b - a), d = a + g * (b - a);
        if (step_response(zeta, wn, c) > step_response(zeta, wn, d)) b = d; else a = c;
    }
    return (a + b) / 2;
}

// The answers recomputed independently of src/problems.cpp: different
// formulas or methods where there is one (complex impedances, a bisection
// for the -3 dB point, a search over the step response, parsing the bit
// pattern back out of the question text). Tolerance per kind.
struct Check {
    std::function<double(const Problem&)> recompute;
    double rel_tol;
};

std::map<std::string, Check> independent_checks() {
    auto g = [](const Problem& p, const char* k) { return p.given.at(k); };
    std::map<std::string, Check> c;
    c["divider"] = {[=](const Problem& p) { return g(p, "vs") / (1 + g(p, "r1") / g(p, "r2")); }, 1e-12};
    c["parallel"] = {[=](const Problem& p) { return 1 / (1 / g(p, "r1") + 1 / g(p, "r2")); }, 1e-12};
    c["series-parallel"] = {[=](const Problem& p) { return g(p, "r1") + 1 / (1 / g(p, "r2") + 1 / g(p, "r3")); }, 1e-12};
    c["power"] = {[=](const Problem& p) { double i = g(p, "v") / g(p, "r"); return i * i * g(p, "r"); }, 1e-12};
    c["rc-tau"] = {[=](const Problem& p) { return g(p, "r") * g(p, "c"); }, 1e-12};
    c["rc-charge"] = {[=](const Problem& p) {
        // Integrate dv/dt = (Vs - v) / RC with small Euler-free steps: RK4.
        double vs = g(p, "vs"), tau = g(p, "r") * g(p, "c"), t_end = g(p, "t"), v = 0;
        const int n = 20000;
        double h = t_end / n;
        auto f = [&](double vv) { return (vs - vv) / tau; };
        for (int i = 0; i < n; ++i) {
            double k1 = f(v), k2 = f(v + h * k1 / 2), k3 = f(v + h * k2 / 2), k4 = f(v + h * k3);
            v += h * (k1 + 2 * k2 + 2 * k3 + k4) / 6;
        }
        return v;
    }, 1e-9};
    c["rl-tau"] = {[=](const Problem& p) { return g(p, "l") / g(p, "r"); }, 1e-12};
    c["cap-energy"] = {[=](const Problem& p) {
        // Energy is the integral of v dq while charging: q from 0 to CV, v = q/C.
        double cap = g(p, "c"), qmax = cap * g(p, "v"), e = 0;
        const int n = 1000;
        for (int i = 0; i < n; ++i) e += ((i + 0.5) * qmax / n) / cap * (qmax / n);  // midpoint rule is exact here
        return e;
    }, 1e-9};
    c["xc"] = {[=](const Problem& p) { return std::abs(1.0 / cd(0, 2 * kPi * g(p, "f") * g(p, "c"))); }, 1e-12};
    c["xl"] = {[=](const Problem& p) { return std::abs(cd(0, 2 * kPi * g(p, "f") * g(p, "l"))); }, 1e-12};
    c["resonance"] = {[=](const Problem& p) {
        // Where the inductor's and capacitor's reactances cancel, by bisection.
        double lo = 1, hi = 1e9;
        for (int i = 0; i < 200; ++i) {
            double mid = std::sqrt(lo * hi);
            double net = 2 * kPi * mid * g(p, "l") - 1 / (2 * kPi * mid * g(p, "c"));
            (net > 0 ? hi : lo) = mid;
        }
        return std::sqrt(lo * hi);
    }, 1e-9};
    c["rc-cutoff"] = {[=](const Problem& p) {
        // Where |1 / (1 + jwRC)| = 1/sqrt(2), by bisection on the complex gain.
        double lo = 1e-3, hi = 1e9;
        for (int i = 0; i < 200; ++i) {
            double mid = std::sqrt(lo * hi);
            double mag = std::abs(1.0 / cd(1, 2 * kPi * mid * g(p, "r") * g(p, "c")));
            (mag > 1 / std::sqrt(2.0) ? lo : hi) = mid;
        }
        return std::sqrt(lo * hi);
    }, 1e-9};
    c["rl-impedance"] = {[=](const Problem& p) { return std::abs(cd(g(p, "r"), 2 * kPi * g(p, "f") * g(p, "l"))); }, 1e-12};
    c["rc-phase"] = {[=](const Problem& p) {
        return std::arg(cd(g(p, "r"), 0) + 1.0 / cd(0, 2 * kPi * g(p, "f") * g(p, "c"))) * 180 / kPi;
    }, 1e-12};
    c["series-q"] = {[=](const Problem& p) {
        double w0 = 1 / std::sqrt(g(p, "l") * g(p, "c"));
        return w0 * g(p, "l") / g(p, "r");  // Q = w0 L / R
    }, 1e-12};
    c["rms"] = {[=](const Problem& p) {
        double sum = 0;
        const int n = 100000;
        for (int i = 0; i < n; ++i) {
            double v = g(p, "vp") * std::sin(2 * kPi * i / n);
            sum += v * v;
        }
        return std::sqrt(sum / n);
    }, 1e-9};
    c["nyquist-rate"] = {[=](const Problem& p) { return g(p, "fmax") + g(p, "fmax"); }, 1e-12};
    c["alias"] = {[=](const Problem& p) {
        double f = std::fmod(g(p, "f"), g(p, "fs"));
        return f > g(p, "fs") / 2 ? g(p, "fs") - f : f;
    }, 1e-9};
    c["bin-spacing"] = {[=](const Problem& p) { return g(p, "fs") / g(p, "n"); }, 1e-12};
    c["bin-frequency"] = {[=](const Problem& p) { return g(p, "k") * (g(p, "fs") / g(p, "n")); }, 1e-12};
    c["db-power"] = {[=](const Problem& p) { return 10 * std::log(g(p, "ratio")) / std::log(10.0); }, 1e-12};
    c["db-voltage"] = {[=](const Problem& p) { return 20 * std::log(g(p, "ratio")) / std::log(10.0); }, 1e-12};
    c["quant-step"] = {[=](const Problem& p) { return std::ldexp(g(p, "vfs"), -static_cast<int>(g(p, "n"))); }, 1e-12};
    c["sqnr"] = {[=](const Problem& p) {
        // From first principles: full-scale sine power A^2/2 over noise
        // power step^2/12, with step = 2A / 2^n. The textbook 6.02n + 1.76
        // rounds the constants, so allow 0.1%.
        double n = g(p, "n");
        return 10 * std::log10(1.5 * std::pow(2.0, 2 * n));
    }, 1e-3};
    c["digital-frequency"] = {[=](const Problem& p) { return 2 * kPi * (g(p, "f") / g(p, "fs")); }, 1e-12};
    c["bin-to-dec"] = {[](const Problem& p) {
        // Read the bits back out of the question.
        double v = 0;
        for (char ch : p.text) {
            if (ch == '0' || ch == '1') v = 2 * v + (ch - '0');
        }
        return v;
    }, 0};
    c["hex-to-dec"] = {[](const Problem& p) {
        auto at = p.text.find("0x");
        return static_cast<double>(std::stoul(p.text.substr(at + 2), nullptr, 16));
    }, 0};
    c["twos-complement"] = {[](const Problem& p) {
        unsigned v = 0;
        for (char ch : p.text) {
            if (ch == '0' || ch == '1') v = 2 * v + static_cast<unsigned>(ch - '0');
        }
        return static_cast<double>(static_cast<signed char>(static_cast<unsigned char>(v)));
    }, 0};
    c["max-clock"] = {[=](const Problem& p) { return 1 / (g(p, "tcq") + g(p, "tlogic") + g(p, "tsu")); }, 1e-12};
    c["ff-count"] = {[=](const Problem& p) {
        int n = 0;
        while (std::ldexp(1.0, n) < g(p, "states")) ++n;
        return static_cast<double>(n);
    }, 0};
    c["unsigned-max"] = {[=](const Problem& p) {
        double sum = 0;
        for (int i = 0; i < static_cast<int>(g(p, "bits")); ++i) sum += std::ldexp(1.0, i);
        return sum;
    }, 0};
    c["overshoot"] = {[=](const Problem& p) {
        double z = g(p, "zeta");
        return (step_response(z, 1, argmax_step(z, 1)) - 1) * 100;
    }, 1e-7};
    c["settling"] = {[=](const Problem& p) { return 4 / g(p, "zeta") / g(p, "wn"); }, 1e-12};
    c["peak-time"] = {[=](const Problem& p) { return argmax_step(g(p, "zeta"), g(p, "wn")); }, 1e-6};
    c["ess-step"] = {[=](const Problem& p) { return 100 * (1 - g(p, "kp") / (1 + g(p, "kp"))); }, 1e-12};
    c["damping-from-poly"] = {[=](const Problem& p) {
        double a = g(p, "a"), b = g(p, "b");
        cd root = (-a + std::sqrt(cd(a * a - 4 * b, 0))) / 2.0;
        if (std::abs(root.imag()) > 0) return -root.real() / std::abs(root);  // cos of the pole angle
        return a / 2 / std::sqrt(b);  // real poles: zeta >= 1 from the coefficient match
    }, 1e-12};
    c["gain-db"] = {[=](const Problem& p) { return 20 * std::log(g(p, "gain")) / std::log(10.0); }, 1e-12};
    c["closed-loop-dc"] = {[=](const Problem& p) { return 1 - 1 / (1 + g(p, "k")); }, 1e-12};
    // ---- ECE 2231 ----
    c["diode-current"] = {[=](const Problem& p) {
        return std::exp(std::log(g(p, "is")) + g(p, "v") / 0.02585) - g(p, "is");
    }, 1e-9};
    c["led-resistor"] = {[=](const Problem& p) {
        // KVL around the loop: Vs = I R + Vf, solved for R by bisection.
        double lo = 0, hi = 1e6;
        for (int i = 0; i < 200; ++i) {
            double mid = (lo + hi) / 2;
            (g(p, "vs") - g(p, "i") * mid - g(p, "vf") > 0 ? lo : hi) = mid;
        }
        return (lo + hi) / 2;
    }, 1e-9};
    c["zener-current"] = {[=](const Problem& p) {
        // KCL at the output node, which the zener holds at Vz.
        double into_node = (g(p, "vs") - g(p, "vz")) / g(p, "rs");
        double out_to_load = g(p, "vz") / g(p, "rl");
        return into_node - out_to_load;
    }, 1e-12};
    c["ripple"] = {[=](const Problem& p) {
        // The capacitor alone feeds the load for half a 60 Hz cycle: dV = I dt / C.
        double dt = 1.0 / 120.0;
        return g(p, "i") * dt / g(p, "c");
    }, 1e-12};
    c["bjt-bias"] = {[=](const Problem& p) { return g(p, "beta") * (g(p, "vcc") - 0.7) / g(p, "rb"); }, 1e-12};
    c["bjt-vce"] = {[=](const Problem& p) {
        double ic = g(p, "beta") * (g(p, "vcc") - 0.7) / g(p, "rb");
        return g(p, "vcc") - ic * g(p, "rc");
    }, 1e-12};
    c["gm"] = {[=](const Problem& p) {
        // dIc/dVbe of Ic = Is e^(Vbe/VT), by a central difference at the bias point.
        double vt = 0.025, is = 1e-14, vbe = vt * std::log(g(p, "ic") / is), h = 1e-6;
        return (is * std::exp((vbe + h) / vt) - is * std::exp((vbe - h) / vt)) / (2 * h);
    }, 1e-6};
    c["ce-gain"] = {[=](const Problem& p) {
        // vout = -Ic(Vbe) Rc, differentiated numerically.
        double vt = 0.025, is = 1e-14, vbe = vt * std::log(g(p, "ic") / is), h = 1e-6;
        auto vout = [&](double v) { return -is * std::exp(v / vt) * g(p, "rc"); };
        return (vout(vbe + h) - vout(vbe - h)) / (2 * h);
    }, 1e-6};
    c["mosfet-id"] = {[=](const Problem& p) {
        double vov = g(p, "vgs") - g(p, "vt");
        return g(p, "kp") * g(p, "wl") * vov * vov / 2;
    }, 1e-9};
    // ---- ECE 3375 ----
    c["address-lines"] = {[=](const Problem& p) {
        int lines = 0;
        while (std::ldexp(1.0, lines) < g(p, "bytes")) ++lines;
        return static_cast<double>(lines);
    }, 0};
    c["uart-time"] = {[=](const Problem& p) {
        double bits_per_frame = 1 + 8 + 1;  // start, data, stop
        return g(p, "bytes") * bits_per_frame * (1 / g(p, "baud"));
    }, 1e-12};
    c["timer-overflow"] = {[=](const Problem& p) {
        double tick = g(p, "prescaler") / g(p, "f");
        return tick * std::ldexp(1.0, static_cast<int>(g(p, "bits")));
    }, 1e-12};
    c["pwm-frequency"] = {[=](const Problem& p) {
        double period = g(p, "prescaler") * (g(p, "top") + 1) / g(p, "f");
        return 1 / period;
    }, 1e-12};
    c["adc-code"] = {[=](const Problem& p) {
        // The largest code whose voltage doesn't exceed the input.
        double levels = std::ldexp(1.0, static_cast<int>(g(p, "bits")));
        double code = 0;
        while ((code + 1) * g(p, "vref") <= g(p, "vin") * levels) code += 1;
        return code;
    }, 0};
    c["adc-voltage"] = {[=](const Problem& p) {
        return std::ldexp(g(p, "code") * g(p, "vref"), -static_cast<int>(g(p, "bits")));
    }, 1e-12};
    c["address-range"] = {[](const Problem& p) {
        // Read both addresses back out of the question.
        auto first = p.text.find("0x"), second = p.text.find("0x", first + 2);
        unsigned long a = std::stoul(p.text.substr(first + 2), nullptr, 16);
        unsigned long b = std::stoul(p.text.substr(second + 2), nullptr, 16);
        return static_cast<double>(b - a + 1);
    }, 0};
    c["exec-time"] = {[=](const Problem& p) {
        return g(p, "instructions") * g(p, "cpi") * (1 / g(p, "f"));
    }, 1e-12};
    return c;
}

}  // namespace

TEST_CASE("every problem kind has an independent check, and every answer matches it", "[problems]") {
    auto checks = independent_checks();
    std::set<std::string> all_kinds;
    for (const auto& course : problem_courses()) {
        for (const auto& kind : problem_kinds(course)) {
            all_kinds.insert(kind);
            CAPTURE(kind);
            REQUIRE(checks.count(kind));
            const Check& check = checks.at(kind);
            for (std::uint64_t seed = 1; seed <= 150; ++seed) {
                SplitMix64 rng(seed * 7919);
                Problem p = make_problem(kind, rng);
                CAPTURE(seed, p.text, p.answer);
                REQUIRE(p.kind == kind);
                REQUIRE(p.course_code == course);
                REQUIRE(std::isfinite(p.answer));
                REQUIRE(p.answer != 0);
                REQUIRE_FALSE(p.text.empty());
                double expected = check.recompute(p);
                if (check.rel_tol == 0) {
                    REQUIRE(p.answer == expected);
                } else {
                    REQUIRE_THAT(p.answer, WithinRel(expected, check.rel_tol));
                }
            }
        }
    }
    REQUIRE(all_kinds.size() == checks.size());  // no stale checks either
}

TEST_CASE("typing the answer as displayed always scores full marks", "[problems]") {
    for (const auto& course : problem_courses()) {
        for (const auto& kind : problem_kinds(course)) {
            for (std::uint64_t seed = 1; seed <= 150; ++seed) {
                SplitMix64 rng(seed);
                Problem p = make_problem(kind, rng);
                std::string shown = format_quantity(p.answer, p.unit, p.si_prefix);
                CAPTURE(kind, p.text, shown);
                // The worked solution ends with the answer as displayed.
                REQUIRE_THAT(p.working, Catch::Matchers::EndsWith(shown));
                auto typed = parse_quantity(shown);
                REQUIRE(typed);
                REQUIRE(precision_points(*typed, p.answer) == 100);
            }
        }
    }
}

TEST_CASE("questions use \"an\" before numbers said with a vowel sound", "[problems]") {
    // "a 8.2 kΩ", "a 11-bit", "a 18 V" are wrong; "a 1.8 V", "a 12-bit" are right.
    const std::regex wrong(R"((^|\s)[Aa] (8|11(?![0-9])|18(?![0-9])))");
    const std::regex right_an(R"((^|\s)[Aa]n (?!8|11(?![0-9])|18(?![0-9]))[0-9])");
    for (const auto& course : problem_courses()) {
        for (const auto& kind : problem_kinds(course)) {
            for (std::uint64_t seed = 1; seed <= 150; ++seed) {
                SplitMix64 rng(seed);
                Problem p = make_problem(kind, rng);
                CAPTURE(p.text);
                REQUIRE_FALSE(std::regex_search(p.text, wrong));
                REQUIRE_FALSE(std::regex_search(p.text, right_an));
            }
        }
    }
}

TEST_CASE("problem courses all have prompt banks", "[problems][content]") {
    auto courses = load_bank_dir(NOISEFLOOR_BANKS_DIR);
    for (const auto& code : problem_courses()) {
        CAPTURE(code);
        bool found = false;
        for (const auto& c : courses) found = found || c.code == code;
        REQUIRE(found);
        REQUIRE(problem_kinds(code).size() >= 6);
    }
}

TEST_CASE("problem_set uses every kind once before repeating any", "[problems]") {
    auto kinds = problem_kinds("ECE3331");
    auto set = problem_set("ECE3331", 42, kinds.size() * 2);
    REQUIRE(set.size() == kinds.size() * 2);
    std::multiset<std::string> first, second;
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        first.insert(set[i].kind);
        second.insert(set[i + kinds.size()].kind);
    }
    REQUIRE(first == std::multiset<std::string>(kinds.begin(), kinds.end()));
    REQUIRE(second == first);

    auto again = problem_set("ECE3331", 42, kinds.size() * 2);
    for (std::size_t i = 0; i < set.size(); ++i) REQUIRE(again[i].text == set[i].text);
    REQUIRE(problem_set("NOPE", 1, 5).empty());
    SplitMix64 rng(1);
    REQUIRE_THROWS_AS(make_problem("nope", rng), std::invalid_argument);
}

TEST_CASE("parse_quantity reads numbers with SI prefixes and units", "[problems][parse]") {
    auto is = [](const char* text, double v) {
        auto got = parse_quantity(text);
        CAPTURE(text);
        REQUIRE(got);
        REQUIRE_THAT(*got, WithinRel(v, 1e-12));
    };
    is("338.6", 338.6);
    is("  4.7k", 4700);
    is("4.7 kΩ", 4700);
    is("4.7K", 4700);
    is("100n", 100e-9);
    is("100 nF", 100e-9);
    is("2.2MEG", 2.2e6);
    is("2.2 MHz", 2.2e6);
    is("1 mA", 1e-3);    // m is milli
    is("5 µs", 5e-6);    // micro sign
    is("5 μs", 5e-6);    // Greek mu
    is("5us", 5e-6);
    is("3 microseconds", 3e-6);  // the whole word, not "m" for milli
    is("3 milliseconds", 3e-3);
    is("2 kilohms", 2000);
    is("1e3", 1000);
    is("-6.02 dB", -6.02);
    is("37.2%", 37.2);
    is("1,000", 1000);
    is("12 V", 12);
    is("0.5 Hz", 0.5);   // H isn't a prefix
    is("10 F", 10);      // nor is F
    REQUIRE_FALSE(parse_quantity(""));
    REQUIRE_FALSE(parse_quantity("   "));
    REQUIRE_FALSE(parse_quantity("abc"));
    REQUIRE_FALSE(parse_quantity("k"));
    REQUIRE_FALSE(parse_quantity("inf"));
    REQUIRE_FALSE(parse_quantity("nan"));
}

TEST_CASE("format_quantity uses 4 significant figures and SI prefixes", "[problems][format]") {
    REQUIRE(format_quantity(338.627, "Hz") == "338.6 Hz");
    REQUIRE(format_quantity(4700, "Ω") == "4.7 kΩ");
    REQUIRE(format_quantity(1e-4, "s") == "100 µs");
    REQUIRE(format_quantity(999.96, "Hz") == "1 kHz");  // rounding carries into the next prefix
    REQUIRE(format_quantity(0.5, "V") == "500 mV");
    REQUIRE(format_quantity(2.2e-9, "F") == "2.2 nF");
    REQUIRE(format_quantity(-0.25, "V") == "-250 mV");
    REQUIRE(format_quantity(0, "V") == "0 V");
    REQUIRE(format_quantity(12345, "") == "12.35 k");
    REQUIRE(format_quantity(-6.0206, "dB", false) == "-6.021 dB");
    REQUIRE(format_quantity(37.23, "%", false) == "37.23%");
    REQUIRE(format_quantity(-45.0, "°", false) == "-45°");
    REQUIRE(format_quantity(255, "", false) == "255");
    REQUIRE(format_quantity(16777215, "", false) == "16777215");
    REQUIRE(format_quantity(7, "flip-flops", false) == "7 flip-flops");
    REQUIRE(format_quantity(1.2e-14, "A") == "12 fA");  // femto is shown, never parsed (it would eat "f" units)
}

TEST_CASE("format_error shows small errors to 2 figures and large ones whole", "[problems][format]") {
    REQUIRE(format_error(100.31, 100) == "0.31%");
    REQUIRE(format_error(101, 100) == "1%");
    REQUIRE(format_error(112.4, 100) == "12%");
    REQUIRE(format_error(1000, 31.86) == "3039%");
    REQUIRE(format_error(5, 5) == "0%");
}

TEST_CASE("precision_points: 100 within 0.1%, 33 fewer per tenfold error, 0 past 25%", "[problems][scoring]") {
    REQUIRE(precision_points(100, 100) == 100);
    REQUIRE(precision_points(100.1, 100) == 100);   // 0.1%
    REQUIRE(precision_points(101, 100) == 67);      // 1%: one decade worse
    REQUIRE(precision_points(90, 100) == 33);       // 10%: two decades
    REQUIRE(precision_points(125, 100) == 20);      // 25%: 100 - 33.3 * log10(250) = 20.1
    REQUIRE(precision_points(126, 100) == 0);
    REQUIRE(precision_points(-100, 100) == 0);      // a sign error is wrong, however close the size
    REQUIRE(precision_points(-6.021, -6.0206) == 100);  // sign doesn't matter when both agree
    REQUIRE(precision_points(-6.03, -6.02) == 93);      // 0.166% off
    REQUIRE(precision_points(std::nan(""), 1) == 0);
    REQUIRE(precision_points(1, 0) == 0);
    // Accuracy never scores less for being closer.
    int last = 101;
    for (double e = 0.0001; e < 0.3; e *= 1.1) {
        int pts = precision_points(1 + e, 1);
        REQUIRE(pts <= last);
        last = pts;
    }
}
