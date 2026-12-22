// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the filter effect: its response, measured with sines,
// against the analogue filter each type is modelled on (warped as the
// bilinear transform does), its two channels, and changing it while it runs.
//
// Build and run on a PC from the repository root, for example with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\filtertests.cpp effects\filtereffect.cpp effects\effect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:filtertests.exe && filtertests.exe

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

#include "effects/filtereffect.h"
#include "parameters/effectparameter.h"

using namespace perspective;

namespace {

int g_failures = 0;
int g_checks   = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(cond)) {                                                       \
            g_failures++;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

constexpr double kPi = 3.14159265358979323846;
constexpr float kSampleRate = 48000.0f;
constexpr size_t kBlock = 48;

struct Settings {
    int type;
    float freq, resonance, gain;
    int slope;
};

void Set(FilterEffect& e, const Settings& s) {
    const float values[] = {static_cast<float>(s.type), s.freq, s.resonance, s.gain, static_cast<float>(s.slope)};
    for (uint8_t id = 0; id < 5; id++) e.FindParameterById(id)->SetValue(values[id]);
    e.Update();
}

std::vector<float> Sine(double freq, size_t samples) {
    std::vector<float> x(samples);
    for (size_t i = 0; i < samples; i++) x[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * freq * i / kSampleRate));
    return x;
}

// The gain in dB at a frequency, from the second half of a second of sine
double Measured(FilterEffect& e, double freq) {
    const std::vector<float> in = Sine(freq, 48000);
    std::vector<float> out(in.size());
    for (size_t p = 0; p < in.size(); p += kBlock) e.Process(in.data() + p, out.data() + p, kBlock);
    std::complex<double> sum = 0.0;  // Whole cycles, as freq is a whole even number of hertz
    for (size_t i = 24000; i < out.size(); i++) sum += static_cast<double>(out[i]) * std::polar(1.0, -2.0 * kPi * freq * i / kSampleRate);
    return 20.0 * std::log10(std::abs(sum) / 24000.0 * 2.0 / 0.5 + 1e-12);
}

// The analogue filter's gain in dB
double Expected(const Settings& s, double freq) {
    using C = std::complex<double>;
    const C z(0.0, std::tan(kPi * freq / kSampleRate) / std::tan(kPi * s.freq / kSampleRate));
    const double q = s.resonance;
    const double A = std::pow(10.0, s.gain / 40.0);
    const double shelfQ = 1.0 / std::sqrt((A + 1.0 / A) * (1.0 / 0.7 - 1.0) + 2.0);
    const double rA = std::sqrt(A);
    auto den = [&](double k) { return z * z + z / k + 1.0; };
    C h = 1.0;
    switch (s.type) {
        case FilterEffect::HIGH_PASS:
        case FilterEffect::LOW_PASS: {
            const C num = s.type == FilterEffect::HIGH_PASS ? z * z : C(1.0);
            // A fourth-order Butterworth's sections, the second with the resonance
            h = s.slope ? num * num / (den(0.5411961) * den(1.3065630 * q * std::sqrt(2.0))) : num / den(q);
            break;
        }
        case FilterEffect::BAND_PASS: h = (z / q) / den(q); break;
        case FilterEffect::NOTCH: h = (z * z + 1.0) / den(q); break;
        case FilterEffect::PEAK: h = (z * z + z * (A / q) + 1.0) / (z * z + z / (A * q) + 1.0); break;
        case FilterEffect::LOW_SHELF: h = A * (z * z + rA / shelfQ * z + A) / (A * z * z + rA / shelfQ * z + 1.0); break;
        case FilterEffect::HIGH_SHELF: h = A * (A * z * z + rA / shelfQ * z + 1.0) / (z * z + rA / shelfQ * z + A); break;
    }
    return 20.0 * std::log10(std::abs(h) + 1e-12);
}

void TestResponse() {
    double worst = 0.0;
    for (int type = 0; type < FilterEffect::TYPE_COUNT; type++) {
        for (float freq : {150.0f, 1000.0f, 6000.0f}) {
            for (float resonance : {0.71f, 4.0f}) {
                for (float gain : {-12.0f, 9.0f}) {
                    for (int slope : {0, 1}) {
                        const Settings s{type, freq, resonance, gain, slope};
                        FilterEffect e;
                        e.Init(kSampleRate);
                        Set(e, s);
                        for (double f : {60.0, 150.0, 400.0, 1000.0, 3000.0, 6000.0, 12000.0}) {
                            const double want = Expected(s, f);
                            const double got = Measured(e, f);
                            // Far down, only that it is far down
                            const double off = want < -70.0 ? (got < -65.0 ? 0.0 : 99.0) : std::fabs(got - want);
                            if (off > 0.1) std::printf("  type %d at %g Hz, Q %g, %g dB, slope %d: %.2f dB at %g Hz, not %.2f\n", type, freq, resonance, gain, slope, got, f, want);
                            CHECK(off <= 0.1);
                            worst = std::max(worst, off);
                        }
                    }
                }
            }
        }
    }
    std::printf("response: at most %.3f dB from the analogue filter\n", worst);
}

// What the slopes mean, in plain figures
void TestSlopes() {
    FilterEffect e;
    e.Init(kSampleRate);
    Set(e, {FilterEffect::HIGH_PASS, 1000.0f, 0.70710678f, 0.0f, 0});
    CHECK(std::fabs(Measured(e, 1000.0) + 3.01) < 0.05);
    CHECK(std::fabs(Measured(e, 250.0) + 24.1) < 0.3);  // Two octaves down
    Set(e, {FilterEffect::HIGH_PASS, 1000.0f, 0.70710678f, 0.0f, 1});
    CHECK(std::fabs(Measured(e, 1000.0) + 3.01) < 0.05);
    CHECK(std::fabs(Measured(e, 250.0) + 48.2) < 0.5);
}

void TestChannels() {
    FilterEffect stereo, left, right;
    for (FilterEffect* e : {&stereo, &left, &right}) {
        e->Init(kSampleRate);
        Set(*e, {FilterEffect::LOW_PASS, 800.0f, 2.0f, 0.0f, 1});
    }
    const std::vector<float> a = Sine(500.0, 4800), b = Sine(1300.0, 4800);
    std::vector<float> l(a.size()), r(a.size()), ml(a.size()), mr(a.size());
    for (size_t p = 0; p < a.size(); p += kBlock) {
        stereo.ProcessStereo(a.data() + p, b.data() + p, l.data() + p, r.data() + p, kBlock);
        left.Process(a.data() + p, ml.data() + p, kBlock);
        right.Process(b.data() + p, mr.data() + p, kBlock);
    }
    CHECK(l == ml);
    CHECK(r == mr);
}

// Every setting's extremes, one after another while it plays, stay finite
// and bounded, and silence follows
void TestChanging() {
    FilterEffect e;
    e.Init(kSampleRate);
    const std::vector<float> in = Sine(440.0, 960);
    std::vector<float> out(in.size());
    float peak = 0.0f;
    for (int round = 0; round < 3; round++) {
        for (int type = 0; type < FilterEffect::TYPE_COUNT; type++) {
            for (float freq : {20.0f, 12000.0f, 440.0f}) {
                for (float resonance : {8.0f, 0.5f}) {
                    Set(e, {type, freq, resonance, round == 1 ? -18.0f : 18.0f, round % 2});
                    for (size_t p = 0; p < in.size(); p += kBlock) e.Process(in.data() + p, out.data() + p, kBlock);
                    for (float v : out) peak = std::isfinite(v) ? std::max(peak, std::fabs(v)) : 1e9f;
                }
            }
        }
    }
    std::printf("changing it while it plays: at most %.1f from a sine of 0.5\n", peak);
    // The most is a high-pass ringing at its own frequency (4.0, a resonance of
    // 8) widened to 0.5 in one step: twice the band it held, for a moment. A
    // biquad gives 30 here
    CHECK(peak < 10.0f);
    const std::vector<float> silence(96000, 0.0f);
    std::vector<float> tail(silence.size());
    for (size_t p = 0; p < silence.size(); p += kBlock) e.Process(silence.data() + p, tail.data() + p, kBlock);
    CHECK(std::fabs(tail.back()) < 1e-6f);
}

// Turning the frequency knob right across, in the steps the pedal applies,
// never bursts: a sine through a low-pass opening and closing stays a sine
void TestSweep() {
    FilterEffect e;
    e.Init(kSampleRate);
    const std::vector<float> in = Sine(200.0, 48000);
    std::vector<float> out(in.size());
    for (size_t p = 0; p < in.size(); p += kBlock) {
        const float turn = std::fabs(static_cast<float>(p) / 12000.0f - 2.0f) / 2.0f;  // 12 kHz to 20 Hz and back
        Set(e, {FilterEffect::LOW_PASS, 20.0f * std::pow(600.0f, turn), 0.71f, 0.0f, 0});
        e.Process(in.data() + p, out.data() + p, kBlock);
    }
    float peak = 0.0f, step = 0.0f;
    for (size_t i = 1; i < out.size(); i++) {
        peak = std::max(peak, std::fabs(out[i]));
        step = std::max(step, std::fabs(out[i] - out[i - 1]));
    }
    std::printf("sweep: peak %.3f, largest step %.4f (the sine's own is %.4f)\n", peak, step, 0.5 * 2.0 * kPi * 200.0 / kSampleRate);
    CHECK(peak < 0.55f);
    CHECK(step < 0.03f);
}

// As it comes: a high-pass at 150 Hz
void TestDefaults() {
    FilterEffect e;
    e.Init(kSampleRate);
    CHECK(e.FindParameterById(0)->GetValue() == 0.0f);
    CHECK(e.FindParameterById(1)->GetValue() == 150.0f);
    CHECK(std::fabs(Measured(e, 1000.0)) < 0.1);
    CHECK(Measured(e, 40.0) < -20.0);
}

} // namespace

int main() {
    TestResponse();
    TestSlopes();
    TestChannels();
    TestChanging();
    TestSweep();
    TestDefaults();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
