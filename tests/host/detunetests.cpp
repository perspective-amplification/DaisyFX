// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the detune effect: the pitch it gives, the jumps of its tap,
// its two sides, its plain delay at 0 cents and changing it while it plays.
// Its buffers' pool and clearing are tested in effecttests.cpp.
//
// Build and run on a PC from the repository root, for example with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\detunetests.cpp effects\detuneeffect.cpp effects\effect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:detunetests.exe && detunetests.exe

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

#include "effects/detuneeffect.h"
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
enum { MIX, CENTS, DELAY, SIDES };
enum { OPPOSITE, SAME };
using Signal = std::vector<float>;

void Set(DetuneEffect& e, float mix, float cents, float delay, int sides = OPPOSITE) {
    e.FindParameterById(MIX)->SetValue(mix);
    e.FindParameterById(CENTS)->SetValue(cents);
    e.FindParameterById(DELAY)->SetValue(delay);
    e.FindParameterById(SIDES)->SetValue(static_cast<float>(sides));
    e.Update();
}

std::unique_ptr<DetuneEffect> Make() {
    auto e = std::make_unique<DetuneEffect>();
    e->Init(kSampleRate);
    return e;
}

Signal Sine(double freq, double seconds) {
    Signal x(static_cast<size_t>(seconds * 1000.0) * kBlock);
    for (size_t i = 0; i < x.size(); i++) x[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * freq * i / kSampleRate));
    return x;
}

Signal Noise(size_t blocks, uint32_t seed) {
    Signal x(blocks * kBlock);
    for (float& v : x) {
        seed = seed * 1664525u + 1013904223u;
        v = static_cast<float>(seed >> 8) / 16777216.0f - 0.5f;
    }
    return x;
}

void Run(DetuneEffect& e, const Signal& inL, const Signal& inR, Signal& outL, Signal& outR) {
    outL.resize(inL.size());
    outR.resize(inL.size());
    for (size_t p = 0; p < inL.size(); p += kBlock) e.ProcessStereo(&inL[p], &inR[p], &outL[p], &outR[p], kBlock);
}

// The pitch over a stretch, in cents from freq: how far the phase turns
// between two windows 20 ms apart, which tells shifts of up to 25 Hz
double Cents(const Signal& x, double freq, double from) {
    constexpr size_t kWindow = 4800, kApart = 960;
    auto phase = [&](size_t start) {
        std::complex<double> sum = 0.0;
        for (size_t i = 0; i < kWindow; i++) {
            const double window = 0.5 - 0.5 * std::cos(2.0 * kPi * i / kWindow);
            sum += window * x[start + i] * std::polar(1.0, -2.0 * kPi * freq * (start + i) / kSampleRate);
        }
        return std::arg(sum);
    };
    const size_t start = static_cast<size_t>(from * kSampleRate);
    const double turn = std::remainder(phase(start + kApart) - phase(start), 2.0 * kPi);
    return 1200.0 * std::log2(1.0 + turn / (2.0 * kPi) * (kSampleRate / kApart) / freq);
}

// Before the first jump (0.15 s at 50 cents), each side is off by the cents set
void TestPitch() {
    double worst = 0.0;
    for (double freq : {110.0, 440.0}) {
        const Signal in = Sine(freq, 0.4);
        for (float cents : {-50.0f, -9.0f, -1.0f, 0.0f, 1.0f, 9.0f, 25.0f, 50.0f}) {
            for (int sides : {OPPOSITE, SAME}) {
                auto e = Make();
                Set(*e, 1.0f, cents, 15.0f, sides);
                Signal l, r;
                Run(*e, in, in, l, r);
                const double wantR = sides == OPPOSITE ? -cents : cents;
                const double gotL = Cents(l, freq, 0.02), gotR = Cents(r, freq, 0.02);
                worst = std::max({worst, std::fabs(gotL - cents), std::fabs(gotR - wantR)});
                if (std::fabs(gotL - cents) > 0.1 || std::fabs(gotR - wantR) > 0.1)
                    std::printf("  %g cents at %g Hz, %s: %.3f and %.3f\n", cents, freq, sides ? "same" : "opposite", gotL, gotR);
                CHECK(std::fabs(gotL - cents) <= 0.1);
                CHECK(std::fabs(gotR - wantR) <= 0.1);
            }
        }
    }
    std::printf("pitch: at most %.4f cents out\n", worst);
}

// Over many jumps a note never steps faster than it would by itself, plus the
// fade, and never gets louder. It can dip in a fade, where the two places are
// out of step with each other
void TestJumps() {
    for (double freq : {110.0, 440.0, 1000.0}) {
        const Signal in = Sine(freq, 10.0);
        auto e = Make();
        Set(*e, 1.0f, 50.0f, 10.0f);
        Signal l, r;
        Run(*e, in, in, l, r);
        const double own = 0.5 * 2.0 * kPi * freq * std::exp2(50.0 / 1200.0) / kSampleRate;
        const double fade = 2.0 * 0.5 * 1.5 / 720.0;
        for (const Signal* x : {&l, &r}) {
            float step = 0.0f, peak = 0.0f;
            for (size_t i = 4800; i < x->size(); i++) {
                step = std::max(step, std::fabs((*x)[i] - (*x)[i - 1]));
                peak = std::max(peak, std::fabs((*x)[i]));
            }
            CHECK(step <= 1.01 * (own + fade));
            CHECK(peak <= 0.505f);
        }
    }

    // At the default, how far each note of a guitar (E2 to E6) dips as it jumps.
    // Reported, not checked: a note whose cycles do not fit the jump cancels
    double worst = 0.0, sum = 0.0;
    int worstNote = 0, notes = 0;
    auto quietest = [](const Signal& x) {
        double usual = 0.0, least = 1e9;
        size_t windows = 0;
        for (size_t p = 4800; p + 960 <= x.size(); p += 240, windows++) {
            double level = 0.0;
            for (size_t i = p; i < p + 960; i++) level += x[i] * x[i];
            usual += level;
            least = std::min(least, level);
        }
        return 10.0 * std::log10(least / (usual / windows) + 1e-9);
    };
    for (int note = 40; note <= 88; note++, notes++) {
        const Signal in = Sine(440.0 * std::exp2((note - 69) / 12.0), 5.0);
        auto e = Make();
        Set(*e, 1.0f, 9.0f, 10.0f);
        Signal l, r;
        Run(*e, in, in, l, r);
        const double dip = quietest(l);
        sum += dip;
        if (dip < worst) worst = dip, worstNote = note;
    }
    std::printf("a jump at 9 cents, wet only, by 20 ms windows: notes dip by %.1f dB on average, %.1f at worst (MIDI note %d)\n", -sum / notes, -worst, worstNote);
}

// 0 cents is a plain delay, sample for sample, whatever it was before
void TestPlainDelay() {
    const Signal inL = Noise(400, 1), inR = Noise(400, 2);
    for (float delay : {0.0f, 1.0f, 10.0f, 50.0f}) {
        auto e = Make();
        Signal l, r;
        Set(*e, 1.0f, 30.0f, 20.0f);
        Run(*e, inL, inR, l, r);
        Set(*e, 1.0f, 0.0f, delay);
        Run(*e, inL, inR, l, r);
        const size_t d = std::max(2, static_cast<int>(delay * 48.0f));
        bool same = true;
        for (size_t i = 6000; i < l.size(); i++) same = same && l[i] == inL[i - d] && r[i] == inR[i - d];
        CHECK(same);
    }
}

void TestSides() {
    const Signal in = Noise(2000, 3);
    // Mono is the left, whatever Sides is
    for (int sides : {OPPOSITE, SAME}) {
        auto stereo = Make(), mono = Make();
        Set(*stereo, 0.7f, 20.0f, 5.0f, sides);
        Set(*mono, 0.7f, 20.0f, 5.0f, sides);
        Signal l, r, m(in.size());
        Run(*stereo, in, in, l, r);
        for (size_t p = 0; p < in.size(); p += kBlock) mono->Process(&in[p], &m[p], kBlock);
        CHECK(m == l);
        CHECK(sides == SAME || l != r);
        // Same: once the right has joined the left they stay together, through jumps
        if (sides == SAME) CHECK(std::equal(l.begin() + 9600, l.end(), r.begin() + 9600));
    }
    // One side's input never reaches the other
    auto e = Make();
    Set(*e, 1.0f, 20.0f, 5.0f);
    Signal l, r;
    Run(*e, in, Signal(in.size(), 0.0f), l, r);
    CHECK(std::all_of(r.begin(), r.end(), [](float v) { return v == 0.0f; }));
}

void TestMix() {
    const Signal in = Noise(100, 4);
    auto e = Make();
    Signal l, r;
    Set(*e, 0.0f, 9.0f, 10.0f);
    Run(*e, in, in, l, r);
    CHECK(l == in && r == in);  // Dry
    e->SetWetOnly(true);
    Run(*e, in, in, l, r);
    CHECK(std::all_of(l.begin(), l.end(), [](float v) { return v == 0.0f; }));
}

// Every setting changed at random as it plays: finite, never much louder
// than what goes in, and silent after silence
void TestChanging() {
    const Signal in = Sine(220.0, 20.0);
    auto e = Make();
    uint32_t seed = 5;
    auto random = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    float peak = 0.0f;
    Signal l(kBlock), r(kBlock);
    for (size_t p = 0; p < in.size(); p += kBlock) {
        if (random() < 0.2f) Set(*e, random(), random() < 0.1f ? 0.0f : random() * 100.0f - 50.0f, random() * 50.0f, random() < 0.5f);
        e->ProcessStereo(&in[p], &in[p], l.data(), r.data(), kBlock);
        for (size_t i = 0; i < kBlock; i++) {
            const float v = std::max(std::fabs(l[i]), std::fabs(r[i]));
            peak = std::isfinite(v) ? std::max(peak, v) : 1e9f;
        }
    }
    CHECK(peak <= 0.51f);
    const Signal silence(200 * kBlock, 0.0f);
    Signal sl, sr;
    Run(*e, silence, silence, sl, sr);
    CHECK(sl.back() == 0.0f && sr.back() == 0.0f);
}

} // namespace

int main() {
    TestPitch();
    TestJumps();
    TestPlainDelay();
    TestSides();
    TestMix();
    TestChanging();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
