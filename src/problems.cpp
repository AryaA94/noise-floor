#include "noisefloor/problems.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <stdexcept>

namespace noisefloor {

namespace {

constexpr double kPi = 3.14159265358979323846;

// ---- random inputs -----------------------------------------------------

double uniform01(SplitMix64& r) { return static_cast<double>(r.next() >> 11) * 0x1.0p-53; }

int int_between(SplitMix64& r, int lo, int hi) {
    return lo + static_cast<int>(r.below(static_cast<std::uint64_t>(hi - lo + 1)));
}

template <typename T>
T pick(SplitMix64& r, std::initializer_list<T> options) {
    return *(options.begin() + r.below(options.size()));
}

// A standard E12 component value, mantissa x 10^exp with exp in [lo, hi].
// Real parts come in these values, so the numbers look like a real circuit.
double e12(SplitMix64& r, int lo_exp, int hi_exp) {
    static constexpr double kE12[] = {1.0, 1.2, 1.5, 1.8, 2.2, 2.7, 3.3, 3.9, 4.7, 5.6, 6.8, 8.2};
    double mantissa = kE12[r.below(12)];
    return mantissa * std::pow(10.0, int_between(r, lo_exp, hi_exp));
}

std::string q(double v, const std::string& unit) { return format_quantity(v, unit, true); }
std::string plain(double v, const std::string& unit = "") { return format_quantity(v, unit, false); }

std::string bits(unsigned value, int width) {
    std::string s;
    for (int i = width - 1; i >= 0; --i) {
        s += ((value >> i) & 1u) ? '1' : '0';
        if (i % 4 == 0 && i != 0) s += ' ';
    }
    return s;
}

// "an 8-bit", "a 10-bit": the article English uses before a spoken number.
std::string article(double n) { return (n == 8 || n == 11 || n == 18) ? "an" : "a"; }

std::string capitalized(std::string s) {
    s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

Problem base(const char* course, const char* kind, const char* unit, bool si = true) {
    Problem p;
    p.course_code = course;
    p.kind = kind;
    p.unit = unit;
    p.si_prefix = si;
    return p;
}

// ---- ECE 2205 Electric Circuits I --------------------------------------

Problem divider(SplitMix64& r) {
    Problem p = base("ECE2205", "divider", "V");
    double vs = pick(r, {5.0, 9.0, 12.0, 15.0, 24.0}), r1 = e12(r, 3, 4), r2 = e12(r, 3, 4);
    p.answer = vs * r2 / (r1 + r2);
    p.text = "A " + q(vs, "V") + " source drives R1 = " + q(r1, "Ω") + " in series with R2 = " + q(r2, "Ω") +
             ". What is the voltage across R2?";
    p.working = "V2 = Vs × R2 / (R1 + R2) = " + q(vs, "V") + " × " + q(r2, "Ω") + " / (" + q(r1, "Ω") + " + " +
                q(r2, "Ω") + ") = " + q(p.answer, "V");
    p.given = {{"vs", vs}, {"r1", r1}, {"r2", r2}};
    return p;
}

Problem parallel(SplitMix64& r) {
    Problem p = base("ECE2205", "parallel", "Ω");
    double r1 = e12(r, 2, 4), r2 = e12(r, 2, 4);
    p.answer = r1 * r2 / (r1 + r2);
    p.text = "What is the equivalent resistance of " + q(r1, "Ω") + " in parallel with " + q(r2, "Ω") + "?";
    p.working = "R = R1 × R2 / (R1 + R2) = " + q(r1, "Ω") + " × " + q(r2, "Ω") + " / (" + q(r1, "Ω") + " + " +
                q(r2, "Ω") + ") = " + q(p.answer, "Ω");
    p.given = {{"r1", r1}, {"r2", r2}};
    return p;
}

Problem series_parallel(SplitMix64& r) {
    Problem p = base("ECE2205", "series-parallel", "Ω");
    double r1 = e12(r, 2, 3), r2 = e12(r, 2, 3), r3 = e12(r, 2, 3);
    double par = r2 * r3 / (r2 + r3);
    p.answer = r1 + par;
    p.text = "R1 = " + q(r1, "Ω") + " is in series with the parallel pair R2 = " + q(r2, "Ω") + " and R3 = " +
             q(r3, "Ω") + ". What is the total resistance?";
    p.working = "R2 || R3 = " + q(r2, "Ω") + " × " + q(r3, "Ω") + " / (" + q(r2, "Ω") + " + " + q(r3, "Ω") + ") = " +
                q(par, "Ω") + ", so R = R1 + R2 || R3 = " + q(p.answer, "Ω");
    p.given = {{"r1", r1}, {"r2", r2}, {"r3", r3}};
    return p;
}

Problem power(SplitMix64& r) {
    Problem p = base("ECE2205", "power", "W");
    double v = pick(r, {3.3, 5.0, 9.0, 12.0, 24.0}), res = e12(r, 1, 3);
    p.answer = v * v / res;
    p.text = "A " + q(res, "Ω") + " resistor has " + q(v, "V") + " across it. How much power does it dissipate?";
    p.working = "P = V² / R = (" + q(v, "V") + ")² / " + q(res, "Ω") + " = " + q(p.answer, "W");
    p.given = {{"v", v}, {"r", res}};
    return p;
}

Problem rc_tau(SplitMix64& r) {
    Problem p = base("ECE2205", "rc-tau", "s");
    double res = e12(r, 3, 5), c = e12(r, -9, -6);
    p.answer = res * c;
    p.text = "What is the time constant of a " + q(res, "Ω") + " resistor with a " + q(c, "F") + " capacitor?";
    p.working = "τ = R × C = " + q(res, "Ω") + " × " + q(c, "F") + " = " + q(p.answer, "s");
    p.given = {{"r", res}, {"c", c}};
    return p;
}

Problem rc_charge(SplitMix64& r) {
    Problem p = base("ECE2205", "rc-charge", "V");
    double vs = pick(r, {5.0, 10.0, 12.0}), res = e12(r, 3, 4), c = e12(r, -7, -6);
    double tau = res * c;
    double t = tau * pick(r, {0.5, 1.0, 1.5, 2.0, 3.0});
    p.answer = vs * (1 - std::exp(-t / tau));
    p.text = "An uncharged " + q(c, "F") + " capacitor charges from " + q(vs, "V") + " through " + q(res, "Ω") +
             ". What is its voltage after " + q(t, "s") + "?";
    p.working = "τ = RC = " + q(tau, "s") + ", so v(t) = Vs (1 − e^(−t/τ)) = " + q(vs, "V") + " × (1 − e^(−" +
                plain(t / tau) + ")) = " + q(p.answer, "V");
    p.given = {{"vs", vs}, {"r", res}, {"c", c}, {"t", t}};
    return p;
}

Problem rl_tau(SplitMix64& r) {
    Problem p = base("ECE2205", "rl-tau", "s");
    double l = e12(r, -3, -1), res = e12(r, 1, 3);
    p.answer = l / res;
    p.text = "What is the time constant of a " + q(l, "H") + " inductor in series with " + q(res, "Ω") + "?";
    p.working = "τ = L / R = " + q(l, "H") + " / " + q(res, "Ω") + " = " + q(p.answer, "s");
    p.given = {{"l", l}, {"r", res}};
    return p;
}

Problem cap_energy(SplitMix64& r) {
    Problem p = base("ECE2205", "cap-energy", "J");
    double c = e12(r, -6, -4), v = pick(r, {5.0, 12.0, 25.0, 50.0});
    p.answer = 0.5 * c * v * v;
    p.text = "How much energy does a " + q(c, "F") + " capacitor store at " + q(v, "V") + "?";
    p.working = "E = ½ C V² = 0.5 × " + q(c, "F") + " × (" + q(v, "V") + ")² = " + q(p.answer, "J");
    p.given = {{"c", c}, {"v", v}};
    return p;
}

// ---- ECE 2233 Circuits and Systems -------------------------------------

double ac_frequency(SplitMix64& r) { return pick(r, {50.0, 60.0, 100.0, 500.0, 1e3, 1e4}); }

Problem xc(SplitMix64& r) {
    Problem p = base("ECE2233", "xc", "Ω");
    double f = ac_frequency(r), c = e12(r, -9, -6);
    p.answer = 1 / (2 * kPi * f * c);
    p.text = "What is the reactance of a " + q(c, "F") + " capacitor at " + q(f, "Hz") + "?";
    p.working = "X_C = 1 / (2π f C) = 1 / (2π × " + q(f, "Hz") + " × " + q(c, "F") + ") = " + q(p.answer, "Ω");
    p.given = {{"f", f}, {"c", c}};
    return p;
}

Problem xl(SplitMix64& r) {
    Problem p = base("ECE2233", "xl", "Ω");
    double f = ac_frequency(r), l = e12(r, -4, -1);
    p.answer = 2 * kPi * f * l;
    p.text = "What is the reactance of a " + q(l, "H") + " inductor at " + q(f, "Hz") + "?";
    p.working = "X_L = 2π f L = 2π × " + q(f, "Hz") + " × " + q(l, "H") + " = " + q(p.answer, "Ω");
    p.given = {{"f", f}, {"l", l}};
    return p;
}

Problem resonance(SplitMix64& r) {
    Problem p = base("ECE2233", "resonance", "Hz");
    double l = e12(r, -4, -2), c = e12(r, -9, -7);
    p.answer = 1 / (2 * kPi * std::sqrt(l * c));
    p.text = "What is the resonant frequency of an LC circuit with L = " + q(l, "H") + " and C = " + q(c, "F") + "?";
    p.working = "f0 = 1 / (2π √(LC)) = 1 / (2π √(" + q(l, "H") + " × " + q(c, "F") + ")) = " + q(p.answer, "Hz");
    p.given = {{"l", l}, {"c", c}};
    return p;
}

Problem rc_cutoff(SplitMix64& r) {
    Problem p = base("ECE2233", "rc-cutoff", "Hz");
    double res = e12(r, 2, 4), c = e12(r, -9, -6);
    p.answer = 1 / (2 * kPi * res * c);
    p.text = "What is the −3 dB cutoff frequency of an RC low-pass filter with R = " + q(res, "Ω") + " and C = " +
             q(c, "F") + "?";
    p.working = "f_c = 1 / (2π R C) = 1 / (2π × " + q(res, "Ω") + " × " + q(c, "F") + ") = " + q(p.answer, "Hz");
    p.given = {{"r", res}, {"c", c}};
    return p;
}

Problem rl_impedance(SplitMix64& r) {
    Problem p = base("ECE2233", "rl-impedance", "Ω");
    double f = ac_frequency(r), res = e12(r, 1, 3), l = e12(r, -3, -1);
    double x = 2 * kPi * f * l;
    p.answer = std::sqrt(res * res + x * x);
    p.text = "A " + q(res, "Ω") + " resistor is in series with a " + q(l, "H") + " inductor. What is the magnitude of the impedance at " +
             q(f, "Hz") + "?";
    p.working = "X_L = 2π f L = " + q(x, "Ω") + ", so |Z| = √(R² + X_L²) = √((" + q(res, "Ω") + ")² + (" + q(x, "Ω") +
                ")²) = " + q(p.answer, "Ω");
    p.given = {{"f", f}, {"r", res}, {"l", l}};
    return p;
}

Problem rc_phase(SplitMix64& r) {
    Problem p = base("ECE2233", "rc-phase", "°", false);
    double f = ac_frequency(r), c = e12(r, -8, -6);
    double x = 1 / (2 * kPi * f * c);
    // R within a decade or so of X_C, so the angle lands well inside 0..-90°.
    int decade = static_cast<int>(std::floor(std::log10(x)));
    double res = e12(r, decade - 1, decade);
    p.answer = -std::atan(x / res) * 180 / kPi;
    p.text = "What is the phase angle, in degrees, of the impedance of " + q(res, "Ω") + " in series with " + q(c, "F") +
             " at " + q(f, "Hz") + "?";
    p.working = "X_C = 1 / (2π f C) = " + q(x, "Ω") + ", and Z = R − jX_C, so θ = −atan(X_C / R) = " + plain(p.answer, "°");
    p.given = {{"f", f}, {"r", res}, {"c", c}};
    return p;
}

Problem series_q(SplitMix64& r) {
    Problem p = base("ECE2233", "series-q", "", false);
    double res = e12(r, 0, 2), l = e12(r, -3, -2), c = e12(r, -8, -7);
    p.answer = std::sqrt(l / c) / res;
    p.text = "What is the quality factor Q of a series RLC circuit with R = " + q(res, "Ω") + ", L = " + q(l, "H") +
             " and C = " + q(c, "F") + "?";
    p.working = "Q = (1/R) √(L/C) = (1 / " + q(res, "Ω") + ") × √(" + q(l, "H") + " / " + q(c, "F") + ") = " + plain(p.answer);
    p.given = {{"r", res}, {"l", l}, {"c", c}};
    return p;
}

Problem rms(SplitMix64& r) {
    Problem p = base("ECE2233", "rms", "V");
    double vp = e12(r, 0, 2);
    p.answer = vp / std::sqrt(2.0);
    p.text = "A sine wave has a peak of " + q(vp, "V") + ". What is its RMS value?";
    p.working = "V_rms = V_peak / √2 = " + q(vp, "V") + " / 1.414 = " + q(p.answer, "V");
    p.given = {{"vp", vp}};
    return p;
}

// ---- ECE 3331 Introduction to Signal Processing ------------------------

double sample_rate(SplitMix64& r) { return pick(r, {8e3, 1e4, 16e3, 44.1e3, 48e3}); }

Problem nyquist_rate(SplitMix64& r) {
    Problem p = base("ECE3331", "nyquist-rate", "Hz");
    double fmax = e12(r, 2, 4);
    p.answer = 2 * fmax;
    p.text = "A signal's highest frequency component is " + q(fmax, "Hz") +
             ". What is the minimum sampling rate that avoids aliasing?";
    p.working = "Nyquist rate = 2 f_max = 2 × " + q(fmax, "Hz") + " = " + q(p.answer, "Hz");
    p.given = {{"fmax", fmax}};
    return p;
}

Problem alias(SplitMix64& r) {
    Problem p = base("ECE3331", "alias", "Hz");
    double fs = sample_rate(r);
    // Keep clear of 0.5 fs, fs and 1.5 fs, where the alias is ambiguous or 0.
    double u = uniform01(r) < 0.5 ? 0.55 + 0.35 * uniform01(r) : 1.1 + 0.35 * uniform01(r);
    double f = std::round(fs * u / 10) * 10;
    p.answer = std::abs(f - fs * std::round(f / fs));
    p.text = "A " + q(f, "Hz") + " tone is sampled at " + q(fs, "Hz") + ". At what frequency does it appear after sampling?";
    p.working = "It folds to |f − k fs| for the nearest whole k = " + plain(std::round(f / fs)) + ": |" + q(f, "Hz") + " − " +
                plain(std::round(f / fs)) + " × " + q(fs, "Hz") + "| = " + q(p.answer, "Hz");
    p.given = {{"f", f}, {"fs", fs}};
    return p;
}

Problem bin_spacing(SplitMix64& r) {
    Problem p = base("ECE3331", "bin-spacing", "Hz");
    double fs = sample_rate(r), n = pick(r, {64.0, 128.0, 256.0, 512.0, 1024.0, 2048.0});
    p.answer = fs / n;
    p.text = "A " + plain(n) + "-point DFT is taken of a signal sampled at " + q(fs, "Hz") +
             ". What is the frequency spacing between bins?";
    p.working = "Δf = fs / N = " + q(fs, "Hz") + " / " + plain(n) + " = " + q(p.answer, "Hz");
    p.given = {{"fs", fs}, {"n", n}};
    return p;
}

Problem bin_frequency(SplitMix64& r) {
    Problem p = base("ECE3331", "bin-frequency", "Hz");
    double fs = sample_rate(r), n = pick(r, {64.0, 128.0, 256.0, 512.0, 1024.0});
    double k = int_between(r, 1, static_cast<int>(n) / 2 - 1);
    p.answer = k * fs / n;
    p.text = "In a " + plain(n) + "-point DFT of a signal sampled at " + q(fs, "Hz") + ", what frequency does bin k = " +
             plain(k) + " represent?";
    p.working = "f_k = k fs / N = " + plain(k) + " × " + q(fs, "Hz") + " / " + plain(n) + " = " + q(p.answer, "Hz");
    p.given = {{"fs", fs}, {"n", n}, {"k", k}};
    return p;
}

double ratio_not_one(SplitMix64& r) {
    double x;
    do {
        x = e12(r, -2, 2);
    } while (std::abs(x - 1.0) < 1e-12);
    return x;
}

Problem db_power(SplitMix64& r) {
    Problem p = base("ECE3331", "db-power", "dB", false);
    double ratio = ratio_not_one(r);
    p.answer = 10 * std::log10(ratio);
    p.text = "A system's output power is " + plain(ratio) + " times its input power. What is the gain in dB?";
    p.working = "G = 10 log10(P_out / P_in) = 10 log10(" + plain(ratio) + ") = " + plain(p.answer, "dB");
    p.given = {{"ratio", ratio}};
    return p;
}

Problem db_voltage(SplitMix64& r) {
    Problem p = base("ECE3331", "db-voltage", "dB", false);
    double ratio = ratio_not_one(r);
    p.answer = 20 * std::log10(ratio);
    p.text = "A filter's output amplitude is " + plain(ratio) + " times its input amplitude. What is the gain in dB?";
    p.working = "G = 20 log10(V_out / V_in) = 20 log10(" + plain(ratio) + ") = " + plain(p.answer, "dB");
    p.given = {{"ratio", ratio}};
    return p;
}

Problem quant_step(SplitMix64& r) {
    Problem p = base("ECE3331", "quant-step", "V");
    double vfs = pick(r, {1.0, 2.0, 3.3, 5.0, 10.0}), n = pick(r, {8.0, 10.0, 12.0, 16.0});
    p.answer = vfs / std::pow(2.0, n);
    p.text = capitalized(article(n)) + " " + plain(n) + "-bit ADC has a full-scale range of " + q(vfs, "V") + ". What is its step size (1 LSB)?";
    p.working = "Δ = V_FS / 2^n = " + q(vfs, "V") + " / " + plain(std::pow(2.0, n)) + " = " + q(p.answer, "V");
    p.given = {{"vfs", vfs}, {"n", n}};
    return p;
}

Problem sqnr(SplitMix64& r) {
    Problem p = base("ECE3331", "sqnr", "dB", false);
    double n = int_between(r, 4, 16);
    p.answer = 6.02 * n + 1.76;
    p.text = "What is the ideal signal-to-quantization-noise ratio of a full-scale sine wave through " + article(n) + " " + plain(n) +
             "-bit quantizer?";
    p.working = "SQNR = 6.02 n + 1.76 dB = 6.02 × " + plain(n) + " + 1.76 = " + plain(p.answer, "dB");
    p.given = {{"n", n}};
    return p;
}

Problem digital_frequency(SplitMix64& r) {
    Problem p = base("ECE3331", "digital-frequency", "rad/sample", false);
    double fs = sample_rate(r);
    double f = std::round(fs * (0.05 + 0.4 * uniform01(r)) / 10) * 10;
    p.answer = 2 * kPi * f / fs;
    p.text = "A " + q(f, "Hz") + " sinusoid is sampled at " + q(fs, "Hz") +
             ". What is its digital frequency ω in radians per sample?";
    p.working = "ω = 2π f / fs = 2π × " + q(f, "Hz") + " / " + q(fs, "Hz") + " = " + plain(p.answer, "rad/sample");
    p.given = {{"f", f}, {"fs", fs}};
    return p;
}

// ---- ECE 2231 Introduction to Electronics ------------------------------

// kT/q at 300 K, as the questions state it.
constexpr double kThermalVoltage = 0.02585;

Problem diode_current(SplitMix64& r) {
    Problem p = base("ECE2231", "diode-current", "A");
    double is = e12(r, -14, -13), v = int_between(r, 55, 75) / 100.0;
    p.answer = is * (std::exp(v / kThermalVoltage) - 1);
    p.text = "A diode has saturation current I_S = " + q(is, "A") + ". With V_T = 25.85 mV and n = 1, what current flows at " +
             q(v, "V") + " forward bias?";
    p.working = "I = I_S (e^(V/V_T) − 1) = " + q(is, "A") + " × (e^(" + q(v, "V") + " / 25.85 mV) − 1) = " + q(p.answer, "A");
    p.given = {{"is", is}, {"v", v}};
    return p;
}

Problem led_resistor(SplitMix64& r) {
    Problem p = base("ECE2231", "led-resistor", "Ω");
    double vs = pick(r, {5.0, 9.0, 12.0}), vf = pick(r, {1.8, 2.0, 2.2, 3.0, 3.2}), i = pick(r, {0.01, 0.015, 0.02});
    p.answer = (vs - vf) / i;
    p.text = "An LED with a forward voltage of " + q(vf, "V") + " should run at " + q(i, "A") + " from a " + q(vs, "V") +
             " supply. What series resistor does it need?";
    p.working = "R = (V_S − V_F) / I = (" + q(vs, "V") + " − " + q(vf, "V") + ") / " + q(i, "A") + " = " + q(p.answer, "Ω");
    p.given = {{"vs", vs}, {"vf", vf}, {"i", i}};
    return p;
}

Problem zener_current(SplitMix64& r) {
    Problem p = base("ECE2231", "zener-current", "A");
    double vz, vs, rs, rl, iz;
    do {  // keep the zener in regulation with a sensible current
        vz = pick(r, {3.3, 5.1, 6.2, 9.1});
        vs = vz + pick(r, {3.0, 5.0, 7.0});
        rs = e12(r, 2, 2);
        rl = e12(r, 3, 3);
        iz = (vs - vz) / rs - vz / rl;
    } while (iz < 1e-3 || iz > 50e-3);
    p.answer = iz;
    p.text = "A " + q(vz, "V") + " zener regulator is fed from " + q(vs, "V") + " through R_S = " + q(rs, "Ω") +
             " and drives a " + q(rl, "Ω") + " load. What current flows through the zener?";
    p.working = "I_S = (V_S − V_Z) / R_S = " + q((vs - vz) / rs, "A") + " and I_L = V_Z / R_L = " + q(vz / rl, "A") +
                ", so I_Z = I_S − I_L = " + q(p.answer, "A");
    p.given = {{"vz", vz}, {"vs", vs}, {"rs", rs}, {"rl", rl}};
    return p;
}

Problem ripple(SplitMix64& r) {
    Problem p = base("ECE2231", "ripple", "V");
    double i = pick(r, {0.05, 0.1, 0.2, 0.5}), c = e12(r, -4, -3);
    p.answer = i / (2 * 60 * c);
    p.text = "A 60 Hz full-wave rectifier with a " + q(c, "F") + " filter capacitor supplies " + q(i, "A") +
             ". Estimate the peak-to-peak ripple voltage.";
    p.working = "V_r ≈ I / (2 f C) = " + q(i, "A") + " / (2 × 60 Hz × " + q(c, "F") + ") = " + q(p.answer, "V");
    p.given = {{"i", i}, {"c", c}};
    return p;
}

Problem bjt_bias(SplitMix64& r) {
    Problem p = base("ECE2231", "bjt-bias", "A");
    double vcc = pick(r, {5.0, 9.0, 12.0}), rb = e12(r, 4, 5), beta = pick(r, {50.0, 80.0, 100.0, 150.0, 200.0});
    double ib = (vcc - 0.7) / rb;
    p.answer = beta * ib;
    p.text = "A fixed-bias NPN stage has V_CC = " + q(vcc, "V") + ", R_B = " + q(rb, "Ω") + " and β = " + plain(beta) +
             ". Taking V_BE = 0.7 V and assuming the active region, what is I_C?";
    p.working = "I_B = (V_CC − 0.7 V) / R_B = " + q(ib, "A") + ", so I_C = β I_B = " + q(p.answer, "A");
    p.given = {{"vcc", vcc}, {"rb", rb}, {"beta", beta}};
    return p;
}

Problem bjt_vce(SplitMix64& r) {
    Problem p = base("ECE2231", "bjt-vce", "V");
    double vcc, rb, rc, beta, ic;
    do {  // stay well inside the active region
        vcc = pick(r, {9.0, 12.0, 15.0});
        rb = e12(r, 5, 5);
        rc = e12(r, 2, 3);
        beta = pick(r, {50.0, 100.0, 150.0});
        ic = beta * (vcc - 0.7) / rb;
    } while (vcc - ic * rc < 1.0);
    p.answer = vcc - ic * rc;
    p.text = "A fixed-bias NPN stage has V_CC = " + q(vcc, "V") + ", R_B = " + q(rb, "Ω") + ", R_C = " + q(rc, "Ω") +
             " and β = " + plain(beta) + ". With V_BE = 0.7 V, what is V_CE?";
    p.working = "I_C = β (V_CC − 0.7 V) / R_B = " + q(ic, "A") + ", so V_CE = V_CC − I_C R_C = " + q(p.answer, "V");
    p.given = {{"vcc", vcc}, {"rb", rb}, {"rc", rc}, {"beta", beta}};
    return p;
}

Problem transconductance(SplitMix64& r) {
    Problem p = base("ECE2231", "gm", "S");
    double ic = e12(r, -4, -3);
    p.answer = ic / 0.025;
    p.text = "A BJT is biased at I_C = " + q(ic, "A") + ". Taking V_T = 25 mV, what is its transconductance g_m?";
    p.working = "g_m = I_C / V_T = " + q(ic, "A") + " / 25 mV = " + q(p.answer, "S");
    p.given = {{"ic", ic}};
    return p;
}

Problem ce_gain(SplitMix64& r) {
    Problem p = base("ECE2231", "ce-gain", "", false);
    double ic, rc;
    do {
        ic = e12(r, -4, -3);
        rc = e12(r, 3, 4);
    } while (ic * rc > 6.0 || ic * rc < 0.5);  // a voltage drop the supply could give
    double gm = ic / 0.025;
    p.answer = -gm * rc;
    p.text = "A common-emitter amplifier is biased at I_C = " + q(ic, "A") + " with R_C = " + q(rc, "Ω") +
             ". Ignoring r_o and with V_T = 25 mV, what is its small-signal voltage gain?";
    p.working = "g_m = I_C / V_T = " + q(gm, "S") + ", so A_v = −g_m R_C = −" + q(gm, "S") + " × " + q(rc, "Ω") + " = " +
                plain(p.answer);
    p.given = {{"ic", ic}, {"rc", rc}};
    return p;
}

Problem mosfet_id(SplitMix64& r) {
    Problem p = base("ECE2231", "mosfet-id", "A");
    double kp = pick(r, {100e-6, 200e-6, 400e-6}), wl = pick(r, {2.0, 5.0, 10.0, 20.0, 50.0});
    double vt = pick(r, {0.4, 0.5, 0.7, 1.0}), vov = int_between(r, 2, 15) / 10.0;
    double vgs = vt + vov;
    p.answer = 0.5 * kp * wl * vov * vov;
    p.text = "An NMOS transistor in saturation has k'n = " + q(kp, "A/V²") + ", W/L = " + plain(wl) + ", V_t = " +
             q(vt, "V") + " and V_GS = " + q(vgs, "V") + ". Ignoring channel-length modulation, what is I_D?";
    p.working = "V_ov = V_GS − V_t = " + q(vov, "V") + ", so I_D = ½ k'n (W/L) V_ov² = 0.5 × " + q(kp, "A/V²") + " × " +
                plain(wl) + " × (" + q(vov, "V") + ")² = " + q(p.answer, "A");
    p.given = {{"kp", kp}, {"wl", wl}, {"vt", vt}, {"vgs", vgs}};
    return p;
}

// ---- ECE 3375 Microprocessors and Microcomputers ------------------------

std::string memory_size(double bytes) {
    if (bytes >= 1048576) return plain(bytes / 1048576) + " MiB";
    if (bytes >= 1024) return plain(bytes / 1024) + " KiB";
    return plain(bytes) + " bytes";
}

std::string hex_text(unsigned v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%04X", v);
    return buf;
}

Problem address_lines(SplitMix64& r) {
    Problem p = base("ECE3375", "address-lines", "address lines", false);
    double k = int_between(r, 10, 24);
    double bytes = std::exp2(k);
    p.answer = k;
    p.text = "A byte-addressable memory holds " + memory_size(bytes) + ". How many address lines does it need?";
    p.working = memory_size(bytes) + " = 2^" + plain(k) + " bytes, so it needs " + plain(k, "address lines");
    p.given = {{"bytes", bytes}};
    return p;
}

Problem uart_time(SplitMix64& r) {
    Problem p = base("ECE3375", "uart-time", "s");
    double baud = pick(r, {9600.0, 19200.0, 38400.0, 57600.0, 115200.0}), n = pick(r, {1.0, 10.0, 64.0, 100.0, 256.0, 1000.0});
    p.answer = n * 10 / baud;
    p.text = "How long does a UART take to send " + plain(n) + (n == 1 ? " byte" : " bytes") + " at " + plain(baud) +
             " baud with 8N1 framing (1 start bit, 8 data bits, 1 stop bit)?";
    p.working = "Each byte is 10 bits, so t = " + plain(n) + " × 10 / " + plain(baud) + " = " + q(p.answer, "s");
    p.given = {{"baud", baud}, {"bytes", n}};
    return p;
}

Problem timer_overflow(SplitMix64& r) {
    Problem p = base("ECE3375", "timer-overflow", "s");
    double f = pick(r, {1e6, 8e6, 16e6, 48e6}), pre = pick(r, {1.0, 8.0, 64.0, 256.0, 1024.0});
    double bits = pick(r, {8.0, 16.0});
    double counts = std::exp2(bits);
    p.answer = pre * counts / f;
    p.text = capitalized(article(bits)) + " " + plain(bits) + "-bit timer counts from 0 to its maximum on a " + q(f, "Hz") + " clock with a prescaler of " +
             plain(pre) + ". How long is the time between overflows?";
    p.working = "T = prescaler × 2^n / f_clk = " + plain(pre) + " × " + plain(counts) + " / " + q(f, "Hz") + " = " + q(p.answer, "s");
    p.given = {{"f", f}, {"prescaler", pre}, {"bits", bits}};
    return p;
}

Problem pwm_frequency(SplitMix64& r) {
    Problem p = base("ECE3375", "pwm-frequency", "Hz");
    double f = pick(r, {8e6, 16e6, 48e6}), pre = pick(r, {1.0, 8.0, 64.0}), top = pick(r, {99.0, 199.0, 249.0, 255.0, 999.0, 1023.0});
    p.answer = f / (pre * (top + 1));
    p.text = "A PWM timer runs from a " + q(f, "Hz") + " clock with a prescaler of " + plain(pre) + " and counts 0 to TOP = " +
             plain(top) + ", then restarts. What is the PWM frequency?";
    p.working = "f = f_clk / (prescaler × (TOP + 1)) = " + q(f, "Hz") + " / (" + plain(pre) + " × " + plain(top + 1) + ") = " +
                q(p.answer, "Hz");
    p.given = {{"f", f}, {"prescaler", pre}, {"top", top}};
    return p;
}

Problem adc_code(SplitMix64& r) {
    Problem p = base("ECE3375", "adc-code", "", false);
    double vref = pick(r, {3.3, 5.0}), n = pick(r, {8.0, 10.0, 12.0});
    double vin = std::round((0.1 + 0.85 * uniform01(r)) * vref * 1000) / 1000;
    double levels = std::exp2(n);
    p.answer = std::floor(vin / vref * levels);
    p.text = capitalized(article(n)) + " " + plain(n) + "-bit ADC with V_ref = " + q(vref, "V") + " converts " + q(vin, "V") +
             ". What output code does it give (code = V_in / V_ref × 2^n, rounded down)?";
    p.working = "code = ⌊" + q(vin, "V") + " / " + q(vref, "V") + " × " + plain(levels) + "⌋ = " + plain(p.answer);
    p.given = {{"vref", vref}, {"bits", n}, {"vin", vin}};
    return p;
}

Problem adc_voltage(SplitMix64& r) {
    Problem p = base("ECE3375", "adc-voltage", "V");
    double vref = pick(r, {3.3, 5.0}), n = pick(r, {8.0, 10.0, 12.0});
    double levels = std::exp2(n);
    double code = int_between(r, static_cast<int>(levels / 20), static_cast<int>(levels) - 1);
    p.answer = code * vref / levels;
    p.text = capitalized(article(n)) + " " + plain(n) + "-bit ADC with V_ref = " + q(vref, "V") + " reads code " + plain(code) +
             ". What input voltage does that code stand for (V = code × V_ref / 2^n)?";
    p.working = "V = " + plain(code) + " × " + q(vref, "V") + " / " + plain(levels) + " = " + q(p.answer, "V");
    p.given = {{"vref", vref}, {"bits", n}, {"code", code}};
    return p;
}

Problem address_range(SplitMix64& r) {
    Problem p = base("ECE3375", "address-range", "bytes", false);
    unsigned size = 1u << int_between(r, 8, 13);
    unsigned start = static_cast<unsigned>(int_between(r, 1, 7)) * 0x1000u;  // stays inside a 16-bit address space
    unsigned end = start + size - 1;
    p.answer = size;
    p.text = "How many bytes are in the address range " + hex_text(start) + " to " + hex_text(end) + ", inclusive?";
    p.working = "end − start + 1 = " + hex_text(end) + " − " + hex_text(start) + " + 1 = " + plain(p.answer, "bytes");
    p.given = {{"start", start}, {"end", end}};
    return p;
}

Problem exec_time(SplitMix64& r) {
    Problem p = base("ECE3375", "exec-time", "s");
    double instr = pick(r, {500.0, 1200.0, 2500.0, 10000.0, 64000.0}), cpi = pick(r, {1.0, 1.5, 2.0, 3.0, 4.0});
    double f = pick(r, {8e6, 16e6, 48e6, 72e6, 100e6});
    p.answer = instr * cpi / f;
    p.text = "A program runs " + plain(instr) + " instructions at an average of " + plain(cpi) + " clock cycles each on a " +
             q(f, "Hz") + " processor. How long does it take?";
    p.working = "t = instructions × CPI / f = " + plain(instr) + " × " + plain(cpi) + " / " + q(f, "Hz") + " = " + q(p.answer, "s");
    p.given = {{"instructions", instr}, {"cpi", cpi}, {"f", f}};
    return p;
}

// ---- ECE 2277 Digital Logic Systems ------------------------------------

Problem bin_to_dec(SplitMix64& r) {
    Problem p = base("ECE2277", "bin-to-dec", "", false);
    unsigned v = static_cast<unsigned>(int_between(r, 16, 255));
    p.answer = v;
    p.text = "What is the unsigned binary number " + bits(v, 8) + " in decimal?";
    p.working = "Add the place values of the 1 bits (128, 64, 32, 16, 8, 4, 2, 1): " + plain(v);
    p.given = {{"value", v}};
    return p;
}

Problem hex_to_dec(SplitMix64& r) {
    Problem p = base("ECE2277", "hex-to-dec", "", false);
    unsigned v = static_cast<unsigned>(int_between(r, 0x100, 0xFFFF));
    char hex[16];
    std::snprintf(hex, sizeof hex, "%X", v);
    p.answer = v;
    p.text = std::string("What is the hexadecimal number 0x") + hex + " in decimal?";
    p.working = std::string("Each hex digit is worth 16 times the one to its right: 0x") + hex + " = " + plain(v);
    p.given = {{"value", v}};
    return p;
}

Problem twos_complement(SplitMix64& r) {
    Problem p = base("ECE2277", "twos-complement", "", false);
    unsigned pattern = static_cast<unsigned>(int_between(r, 0x80, 0xFF));
    p.answer = static_cast<double>(static_cast<int>(pattern) - 256);
    p.text = "Read " + bits(pattern, 8) + " as an 8-bit two's complement number. What is its decimal value?";
    p.working = "The sign bit is 1, so the value is " + plain(pattern) + " − 256 = " + plain(p.answer);
    p.given = {{"pattern", pattern}};
    return p;
}

Problem max_clock(SplitMix64& r) {
    Problem p = base("ECE2277", "max-clock", "Hz");
    double tcq = e12(r, -10, -10), tlogic = e12(r, -9, -9), tsu = e12(r, -10, -10);
    double period = tcq + tlogic + tsu;
    p.answer = 1 / period;
    p.text = "A flip-flop has a clock-to-Q delay of " + q(tcq, "s") + " and a setup time of " + q(tsu, "s") +
             ". The logic between flip-flops takes " + q(tlogic, "s") + ". What is the maximum clock frequency?";
    p.working = "T_min = t_cq + t_logic + t_su = " + q(period, "s") + ", so f_max = 1 / T_min = " + q(p.answer, "Hz");
    p.given = {{"tcq", tcq}, {"tlogic", tlogic}, {"tsu", tsu}};
    return p;
}

Problem ff_count(SplitMix64& r) {
    Problem p = base("ECE2277", "ff-count", "flip-flops", false);
    double n;
    do {
        n = int_between(r, 5, 1000);
    } while (std::exp2(std::round(std::log2(n))) == n);  // skip powers of two, too easy
    p.answer = std::ceil(std::log2(n));
    p.text = "How many flip-flops does a binary counter need to count through " + plain(n) + " states (mod-" + plain(n) + ")?";
    p.working = "2^" + plain(p.answer - 1) + " = " + plain(std::exp2(p.answer - 1)) + " < " + plain(n) + " ≤ 2^" +
                plain(p.answer) + " = " + plain(std::exp2(p.answer)) + ", so the counter needs " +
                plain(p.answer, "flip-flops");
    p.given = {{"states", n}};
    return p;
}

Problem unsigned_max(SplitMix64& r) {
    Problem p = base("ECE2277", "unsigned-max", "", false);
    double n = int_between(r, 4, 24);
    p.answer = std::exp2(n) - 1;
    p.text = "What is the largest unsigned value " + article(n) + " " + plain(n) + "-bit register can hold?";
    p.working = "2^n − 1 = 2^" + plain(n) + " − 1 = " + plain(p.answer);
    p.given = {{"bits", n}};
    return p;
}

// ---- ECE 3330 Control Systems ------------------------------------------

double zeta(SplitMix64& r) { return int_between(r, 2, 16) * 0.05; }  // 0.10 .. 0.80

Problem overshoot(SplitMix64& r) {
    Problem p = base("ECE3330", "overshoot", "%", false);
    double z = zeta(r);
    p.answer = 100 * std::exp(-z * kPi / std::sqrt(1 - z * z));
    p.text = "A second-order system has damping ratio ζ = " + plain(z) + ". What is its percent overshoot to a step?";
    p.working = "%OS = 100 e^(−ζπ / √(1 − ζ²)) = 100 e^(−" + plain(z) + "π / √(1 − " + plain(z * z) + ")) = " + plain(p.answer, "%");
    p.given = {{"zeta", z}};
    return p;
}

Problem settling(SplitMix64& r) {
    Problem p = base("ECE3330", "settling", "s");
    double z = zeta(r), wn = e12(r, 0, 1);
    p.answer = 4 / (z * wn);
    p.text = "A second-order system has ζ = " + plain(z) + " and ωn = " + plain(wn, "rad/s") +
             ". Estimate its 2% settling time.";
    p.working = "T_s ≈ 4 / (ζ ωn) = 4 / (" + plain(z) + " × " + plain(wn) + ") = " + q(p.answer, "s");
    p.given = {{"zeta", z}, {"wn", wn}};
    return p;
}

Problem peak_time(SplitMix64& r) {
    Problem p = base("ECE3330", "peak-time", "s");
    double z = zeta(r), wn = e12(r, 0, 1);
    double wd = wn * std::sqrt(1 - z * z);
    p.answer = kPi / wd;
    p.text = "A second-order system has ζ = " + plain(z) + " and ωn = " + plain(wn, "rad/s") + ". What is its peak time?";
    p.working = "ωd = ωn √(1 − ζ²) = " + plain(wd, "rad/s") + ", so T_p = π / ωd = " + q(p.answer, "s");
    p.given = {{"zeta", z}, {"wn", wn}};
    return p;
}

Problem ess_step(SplitMix64& r) {
    Problem p = base("ECE3330", "ess-step", "%", false);
    double kp = e12(r, 0, 1);
    p.answer = 100 / (1 + kp);
    p.text = "A unity-feedback type 0 system has position constant Kp = " + plain(kp) +
             ". What is the steady-state error to a unit step, as a percentage?";
    p.working = "e_ss = 1 / (1 + Kp) = 1 / (1 + " + plain(kp) + ") = " + plain(p.answer, "%");
    p.given = {{"kp", kp}};
    return p;
}

Problem damping_from_poly(SplitMix64& r) {
    Problem p = base("ECE3330", "damping-from-poly", "", false);
    double b = e12(r, 0, 2), a = e12(r, 0, 1);
    p.answer = a / (2 * std::sqrt(b));
    p.text = "The characteristic equation is s² + " + plain(a) + "s + " + plain(b) + " = 0. What is the damping ratio ζ?";
    p.working = "Match s² + 2ζωn s + ωn²: ωn = √" + plain(b) + " = " + plain(std::sqrt(b)) + ", so ζ = " + plain(a) +
                " / (2 ωn) = " + plain(p.answer);
    p.given = {{"a", a}, {"b", b}};
    return p;
}

Problem gain_db(SplitMix64& r) {
    Problem p = base("ECE3330", "gain-db", "dB", false);
    double g = ratio_not_one(r);
    p.answer = 20 * std::log10(g);
    p.text = "A loop has a gain magnitude of " + plain(g) + " at some frequency. What is that in dB?";
    p.working = "20 log10(" + plain(g) + ") = " + plain(p.answer, "dB");
    p.given = {{"gain", g}};
    return p;
}

Problem closed_loop_dc(SplitMix64& r) {
    Problem p = base("ECE3330", "closed-loop-dc", "", false);
    double k = e12(r, 0, 2);
    p.answer = k / (1 + k);
    p.text = "A plant with DC gain " + plain(k) + " is put in a unity negative-feedback loop. What is the closed-loop DC gain?";
    p.working = "T(0) = K / (1 + K) = " + plain(k) + " / (1 + " + plain(k) + ") = " + plain(p.answer);
    p.given = {{"k", k}};
    return p;
}

struct Generator {
    const char* course;
    const char* kind;
    Problem (*make)(SplitMix64&);
};

const std::vector<Generator>& generators() {
    static const std::vector<Generator> table = {
        {"ECE2205", "divider", divider},          {"ECE2205", "parallel", parallel},
        {"ECE2205", "series-parallel", series_parallel}, {"ECE2205", "power", power},
        {"ECE2205", "rc-tau", rc_tau},            {"ECE2205", "rc-charge", rc_charge},
        {"ECE2205", "rl-tau", rl_tau},            {"ECE2205", "cap-energy", cap_energy},
        {"ECE2233", "xc", xc},                    {"ECE2233", "xl", xl},
        {"ECE2233", "resonance", resonance},      {"ECE2233", "rc-cutoff", rc_cutoff},
        {"ECE2233", "rl-impedance", rl_impedance}, {"ECE2233", "rc-phase", rc_phase},
        {"ECE2233", "series-q", series_q},        {"ECE2233", "rms", rms},
        {"ECE2277", "bin-to-dec", bin_to_dec},    {"ECE2277", "hex-to-dec", hex_to_dec},
        {"ECE2277", "twos-complement", twos_complement}, {"ECE2277", "max-clock", max_clock},
        {"ECE2277", "ff-count", ff_count},        {"ECE2277", "unsigned-max", unsigned_max},
        {"ECE2231", "diode-current", diode_current}, {"ECE2231", "led-resistor", led_resistor},
        {"ECE2231", "zener-current", zener_current}, {"ECE2231", "ripple", ripple},
        {"ECE2231", "bjt-bias", bjt_bias},        {"ECE2231", "bjt-vce", bjt_vce},
        {"ECE2231", "gm", transconductance},      {"ECE2231", "ce-gain", ce_gain},
        {"ECE2231", "mosfet-id", mosfet_id},
        {"ECE3375", "address-lines", address_lines}, {"ECE3375", "uart-time", uart_time},
        {"ECE3375", "timer-overflow", timer_overflow}, {"ECE3375", "pwm-frequency", pwm_frequency},
        {"ECE3375", "adc-code", adc_code},        {"ECE3375", "adc-voltage", adc_voltage},
        {"ECE3375", "address-range", address_range}, {"ECE3375", "exec-time", exec_time},
        {"ECE3330", "overshoot", overshoot},      {"ECE3330", "settling", settling},
        {"ECE3330", "peak-time", peak_time},      {"ECE3330", "ess-step", ess_step},
        {"ECE3330", "damping-from-poly", damping_from_poly}, {"ECE3330", "gain-db", gain_db},
        {"ECE3330", "closed-loop-dc", closed_loop_dc},
        {"ECE3331", "nyquist-rate", nyquist_rate}, {"ECE3331", "alias", alias},
        {"ECE3331", "bin-spacing", bin_spacing},  {"ECE3331", "bin-frequency", bin_frequency},
        {"ECE3331", "db-power", db_power},        {"ECE3331", "db-voltage", db_voltage},
        {"ECE3331", "quant-step", quant_step},    {"ECE3331", "sqnr", sqnr},
        {"ECE3331", "digital-frequency", digital_frequency},
    };
    return table;
}

}  // namespace

std::vector<std::string> problem_courses() {
    std::vector<std::string> codes;
    for (const auto& g : generators()) {
        if (std::find(codes.begin(), codes.end(), g.course) == codes.end()) codes.push_back(g.course);
    }
    std::sort(codes.begin(), codes.end());
    return codes;
}

std::vector<std::string> problem_kinds(const std::string& course_code) {
    std::vector<std::string> kinds;
    for (const auto& g : generators()) {
        if (course_code == g.course) kinds.push_back(g.kind);
    }
    return kinds;
}

// "a 8.2 kΩ resistor" -> "an 8.2 kΩ resistor": English uses "an" before a
// number whose spoken form starts with a vowel sound (8, 11, 18, 80-89, 800...).
std::string fix_articles(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        bool word_start = i == 0 || text[i - 1] == ' ';
        if (word_start && (text[i] == 'a' || text[i] == 'A') && i + 2 < text.size() && text[i + 1] == ' ' &&
            std::isdigit(static_cast<unsigned char>(text[i + 2]))) {
            std::size_t j = i + 2;
            while (j < text.size() && std::isdigit(static_cast<unsigned char>(text[j]))) ++j;
            std::string whole = text.substr(i + 2, j - i - 2);
            if (whole[0] == '8' || whole == "11" || whole == "18") {
                out += text[i];
                out += 'n';
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

Problem make_problem(const std::string& kind, SplitMix64& rng) {
    for (const auto& g : generators()) {
        if (kind == g.kind) {
            Problem p = g.make(rng);
            p.text = fix_articles(p.text);
            return p;
        }
    }
    throw std::invalid_argument("unknown problem kind '" + kind + "'");
}

std::vector<Problem> problem_set(const std::string& course_code, std::uint64_t seed, std::size_t count) {
    std::vector<std::string> kinds = problem_kinds(course_code);
    std::vector<Problem> set;
    if (kinds.empty()) return set;
    SplitMix64 rng(seed);
    std::vector<std::string> order;
    while (set.size() < count) {
        if (order.empty()) {
            order = kinds;
            for (std::size_t i = order.size() - 1; i > 0; --i) std::swap(order[i], order[rng.below(i + 1)]);
        }
        set.push_back(make_problem(order.back(), rng));
        order.pop_back();
    }
    return set;
}

std::optional<double> parse_quantity(std::string_view text) {
    std::string s;
    for (char c : text) {
        if (c != ',') s.push_back(c);  // "1,000" -> "1000"
    }
    std::size_t start = s.find_first_not_of(" \t");
    if (start == std::string::npos) return std::nullopt;
    const char* begin = s.c_str() + start;
    char* end = nullptr;
    double value = std::strtod(begin, &end);
    if (end == begin || !std::isfinite(value)) return std::nullopt;

    std::string_view rest(end);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    auto starts_with_word = [&](std::string_view word) {
        if (rest.size() < word.size()) return false;
        for (std::size_t i = 0; i < word.size(); ++i) {
            char c = rest[i];
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            if (c != word[i]) return false;
        }
        return true;
    };

    double scale = 1;
    // Whole prefix words first, so "microseconds" isn't read as milli.
    if (starts_with_word("giga")) scale = 1e9;
    else if (starts_with_word("mega") || starts_with_word("meg")) scale = 1e6;
    else if (starts_with_word("kilo")) scale = 1e3;
    else if (starts_with_word("milli")) scale = 1e-3;
    else if (starts_with_word("micro")) scale = 1e-6;
    else if (starts_with_word("nano")) scale = 1e-9;
    else if (starts_with_word("pico")) scale = 1e-12;
    else if (rest.substr(0, 2) == "\xC2\xB5" || rest.substr(0, 2) == "\xCE\xBC") scale = 1e-6;  // µ (micro sign), μ (Greek mu)
    else if (!rest.empty()) {
        switch (rest.front()) {
            case 'G': scale = 1e9; break;
            case 'M': scale = 1e6; break;
            case 'k': case 'K': scale = 1e3; break;
            case 'm': scale = 1e-3; break;
            case 'u': scale = 1e-6; break;
            case 'n': scale = 1e-9; break;
            case 'p': scale = 1e-12; break;
            default: break;
        }
    }
    return value * scale;
}

std::string format_quantity(double value, const std::string& unit, bool si_prefix, int significant) {
    char buf[64];
    if (!std::isfinite(value)) return "?";
    if (!si_prefix) {
        if (value == std::round(value) && std::abs(value) < 1e15) {
            std::snprintf(buf, sizeof buf, "%.0f", value);
        } else {
            std::snprintf(buf, sizeof buf, "%.*g", significant, value);
        }
        bool attach = unit.empty() || unit == "%" || unit == "°";
        return std::string(buf) + (attach ? "" : " ") + unit;
    }
    if (value == 0) return "0 " + unit;

    // Round to the significant figures first, so 999.96 becomes 1 k, not 1000.
    int e10 = static_cast<int>(std::floor(std::log10(std::abs(value))));
    double step = std::pow(10.0, e10 - significant + 1);
    double rounded = std::round(value / step) * step;
    int exp3 = static_cast<int>(std::floor(std::log10(std::abs(rounded) * (1 + 1e-12)) / 3)) * 3;
    exp3 = std::clamp(exp3, -15, 9);
    static const char* const kPrefix[] = {"f", "p", "n", "µ", "m", "", "k", "M", "G"};
    std::snprintf(buf, sizeof buf, "%.*g", significant, rounded / std::pow(10.0, exp3));
    std::string prefix = kPrefix[(exp3 + 15) / 3];
    if (unit.empty() && prefix.empty()) return buf;
    return std::string(buf) + " " + prefix + unit;
}

std::string format_error(double typed, double truth) {
    double pct = std::abs(typed - truth) / std::abs(truth) * 100;
    if (pct >= 10) return format_quantity(std::round(pct), "%", false);
    return format_quantity(pct, "%", false, 2);
}

int precision_points(double typed, double truth) {
    if (!std::isfinite(typed) || !std::isfinite(truth) || truth == 0) return 0;
    double error = std::abs(typed - truth) / std::abs(truth);
    if (error > kPrecisionTolerance) return 0;
    if (error <= 0.001) return 100;
    return static_cast<int>(std::lround(100 - (100.0 / 3.0) * std::log10(error / 0.001)));
}

}  // namespace noisefloor
