// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the harmoniser: the pitch and purity of its voices over the
// guitar's range, its joins, its mix and spread, and changing it while it
// plays. Its buffers' pool and clearing are tested in effecttests.cpp.
//
// Build and run on a PC from the repository root, for example with MSVC:
//   cl /std:c++20 /EHsc /O2 /I. /Itests\host\stubs tests\host\harmonisertests.cpp effects\harmonisereffect.cpp effects\effect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:harmonisertests.exe && harmonisertests.exe

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "effects/harmonisereffect.h"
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
constexpr double kSampleRate = 48000.0;
constexpr size_t kBlock = 48;
enum { MIX, VOICE1, LEVEL1, VOICE2, LEVEL2, SPREAD };
using Signal = std::vector<float>;

void Set(HarmoniserEffect& e, float mix, int voice1, float level1, int voice2, float level2, float spread = 0.0f) {
    const float values[] = {mix, static_cast<float>(voice1 + 12), level1, static_cast<float>(voice2 + 12), level2, spread};
    for (int id = MIX; id <= SPREAD; id++) e.FindParameterById(id)->SetValue(values[id]);
    e.Update();
}

std::unique_ptr<HarmoniserEffect> Make() {
    auto e = std::make_unique<HarmoniserEffect>();
    e->Init(static_cast<float>(kSampleRate));
    return e;
}

// A string-like note: eight harmonics, sliding by some semitones from 0.5 s to 1.3 s
constexpr int kHarmonics = 8;
Signal Note(double freq, double seconds, double slide = 0.0) {
    Signal x(static_cast<size_t>(seconds * 1000.0) * kBlock);
    double phase = 0.0;
    for (size_t i = 0; i < x.size(); i++) {
        const double t = i / kSampleRate;
        phase += 2.0 * kPi * freq * std::exp2(slide * std::clamp((t - 0.5) / 0.8, 0.0, 1.0) / 12.0) / kSampleRate;
        double sum = 0.0, level = 0.15;
        for (int k = 1; k <= kHarmonics; k++, level *= 0.7) sum += level * std::sin(k * phase + k * k);
        x[i] = static_cast<float>(sum);
    }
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

Signal Mono(HarmoniserEffect& e, const Signal& in) {
    Signal out(in.size());
    for (size_t p = 0; p < in.size(); p += kBlock) e.Process(&in[p], &out[p], kBlock);
    return out;
}

void Stereo(HarmoniserEffect& e, const Signal& inL, const Signal& inR, Signal& outL, Signal& outR) {
    outL.resize(inL.size());
    outR.resize(inL.size());
    for (size_t p = 0; p < inL.size(); p += kBlock) e.ProcessStereo(&inL[p], &inR[p], &outL[p], &outR[p], kBlock);
}

void Fft(std::vector<std::complex<double>>& x) {
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> turn = std::polar(1.0, -2.0 * kPi / len);
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w = 1.0;
            for (size_t k = 0; k < len / 2; k++, w *= turn) {
                const auto u = x[i + k], v = x[i + k + len / 2] * w;
                x[i + k] = u + v;
                x[i + k + len / 2] = u - v;
            }
        }
    }
}

struct Heard {
    double unwanted;  // dB: everything but the harmonics wanted, against them
    double cents;     // How far the strongest harmonic is from its place
};

Heard Listen(const Signal& x, const std::vector<double>& wanted) {
    constexpr size_t kSize = 65536, kFrom = 14400;
    std::vector<std::complex<double>> bins(kSize);
    for (size_t i = 0; i < kSize; i++) {
        const double t = 2.0 * kPi * i / kSize;
        bins[i] = x[kFrom + i] * (0.42 - 0.5 * std::cos(t) + 0.08 * std::cos(2.0 * t));
    }
    Fft(bins);
    std::vector<bool> keep(kSize / 2);
    for (double f : wanted) {
        for (int k = 1; k <= kHarmonics; k++) {
            const int at = static_cast<int>(std::lround(f * k * kSize / kSampleRate));
            for (int b = at - 6; b <= at + 6; b++) keep[b] = true;
        }
    }
    double in = 0.0, out = 0.0;
    size_t top = 1;
    for (size_t b = 1; b < kSize / 2; b++) {
        (keep[b] ? in : out) += std::norm(bins[b]);
        if (std::norm(bins[b]) > std::norm(bins[top])) top = b;
    }
    // Between bins, from the strongest and its neighbours
    const double a = std::log(std::abs(bins[top - 1])), b = std::log(std::abs(bins[top])), c = std::log(std::abs(bins[top + 1]));
    const double freq = (top + 0.5 * (a - c) / (a - 2.0 * b + c)) * kSampleRate / kSize;
    double cents = 1e9;
    for (double f : wanted) {
        for (int k = 1; k <= kHarmonics; k++) {
            const double off = 1200.0 * std::log2(freq / (f * k));
            if (std::fabs(off) < std::fabs(cents)) cents = off;
        }
    }
    return {10.0 * std::log10(out / in + 1e-12), cents};
}

// The loudest stretch against the quietest, dB. A stretch is 40 ms unless given:
// too short for the lowest notes, whose cycles then show as changes of level
double Swing(const Signal& x, double from, double to, size_t length = 1920) {
    double most = 0.0, least = 1e9;
    for (size_t p = static_cast<size_t>(from * kSampleRate); p + length <= to * kSampleRate; p += 480) {
        double level = 0.0;
        for (size_t i = p; i < p + length; i++) level += x[i] * x[i];
        most = std::max(most, level);
        least = std::min(least, level);
    }
    return 10.0 * std::log10(most / least);
}

double Midi(int note) { return 440.0 * std::exp2((note - 69) / 12.0); }

// Each interval's name is where its semitones are, and the ends do not wrap
void TestIntervals() {
    auto e = Make();
    char text[16];
    for (auto [semitones, want] : {std::pair{-12, "-Oct"}, {-7, "-5th"}, {-3, "-Min3"}, {0, "Unison"}, {4, "+Maj3"}, {5, "+4th"}, {7, "+5th"}, {12, "+Oct"}}) {
        Set(*e, 1.0f, semitones, 1.0f, semitones, 0.0f);
        for (int id : {VOICE1, VOICE2}) {
            e->FindParameterById(id)->GetValueAsString(text, sizeof(text));
            CHECK(std::strcmp(text, want) == 0);
        }
    }
    e->FindParameterById(VOICE1)->Increment();
    CHECK(e->FindParameterById(VOICE1)->GetValue() == 24.0f);
    auto fresh = Make();
    fresh->FindParameterById(VOICE1)->GetValueAsString(text, sizeof(text));
    CHECK(std::strcmp(text, "+Maj3") == 0);
    fresh->FindParameterById(VOICE2)->GetValueAsString(text, sizeof(text));
    CHECK(std::strcmp(text, "-Min3") == 0);
}

// Every interval on notes from a low E to a high E: in tune, steady and clean
void TestNotes() {
    double worstClean = -99.0, worstCents = 0.0, worstSwing = 0.0, sum = 0.0;
    int count = 0;
    for (int note = 40; note <= 76; note += 3) {
        const Signal in = Note(Midi(note), 1.75);
        for (int semitones = -12; semitones <= 12; semitones++) {
            auto e = Make();
            Set(*e, 1.0f, semitones, 1.0f, 0, 0.0f);
            const Signal out = Mono(*e, in);
            const Heard h = Listen(out, {Midi(note) * std::exp2(semitones / 12.0)});
            const double swing = Swing(out, 0.3, 1.7, 4800);
            if (h.unwanted > -25.0 || std::fabs(h.cents) > 2.0 || swing > 0.5)
                std::printf("  note %d %+d: unwanted %.1f dB, %.2f cents, swing %.2f dB\n", note, semitones, h.unwanted, h.cents, swing);
            CHECK(h.unwanted < -25.0);
            CHECK(std::fabs(h.cents) <= 2.0);
            CHECK(swing <= 0.5);
            worstClean = std::max(worstClean, h.unwanted);
            worstCents = std::max(worstCents, std::fabs(h.cents));
            worstSwing = std::max(worstSwing, swing);
            sum += h.unwanted;
            count++;
        }
    }
    std::printf("single notes: unwanted sound %.1f dB on average, %.1f at worst; %.2f cents and %.2f dB of level at worst\n",
                sum / count, worstClean, worstCents, worstSwing);
}

// A slide of five semitones keeps its level. Chords are reported, not
// checked: no place on the line matches both notes in general
void TestSlidesAndChords() {
    for (int semitones : {4, -3, -4, 7, 12, -12}) {
        auto e = Make();
        Set(*e, 1.0f, semitones, 1.0f, 0, 0.0f);
        const double swing = Swing(Mono(*e, Note(220.0, 1.75, 5.0)), 0.45, 1.4);
        std::printf("slide %+d: level moves %.2f dB\n", semitones, swing);
        CHECK(swing < 1.5);
    }
    const int chords[][2] = {{55, 59}, {52, 59}, {57, 60}, {45, 52}, {64, 67}};
    for (const auto& c : chords) {
        const Signal a = Note(Midi(c[0]), 1.75), b = Note(Midi(c[1]), 1.75);
        Signal in(a.size());
        for (size_t i = 0; i < in.size(); i++) in[i] = 0.5f * (a[i] + b[i]);
        for (int semitones : {4, -3}) {
            auto e = Make();
            Set(*e, 1.0f, semitones, 1.0f, 0, 0.0f);
            const double r = std::exp2(semitones / 12.0);
            const Signal out = Mono(*e, in);
            std::printf("two notes %d and %d, %+d: unwanted sound %.1f dB, level moves %.1f dB\n", c[0], c[1], semitones,
                        Listen(out, {Midi(c[0]) * r, Midi(c[1]) * r}).unwanted, Swing(out, 0.3, 1.7) - Swing(in, 0.3, 1.7));
        }
    }
}

// No join steps faster than the note itself does, plus the fade
void TestJoins() {
    for (double freq : {82.41, 220.0, 659.26}) {
        Signal in(4000 * kBlock);
        for (size_t i = 0; i < in.size(); i++) in[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * freq * i / kSampleRate));
        for (int semitones : {-12, -3, 4, 12}) {
            auto e = Make();
            Set(*e, 1.0f, semitones, 1.0f, 0, 0.0f);
            const Signal out = Mono(*e, in);
            const double own = 0.5 * 2.0 * kPi * freq * std::exp2(semitones / 12.0) / kSampleRate;
            float step = 0.0f, peak = 0.0f;
            for (size_t i = 4800; i < out.size(); i++) {
                step = std::max(step, std::fabs(out[i] - out[i - 1]));
                peak = std::max(peak, std::fabs(out[i]));
            }
            CHECK(step <= 1.01 * (own + 1.5 / 360.0));
            CHECK(peak <= 0.51f);
        }
    }
}

void TestMixAndSpread() {
    const Signal inL = Noise(400, 1), inR = Noise(400, 2);
    Signal l, r;
    auto dry = Make();
    Set(*dry, 0.0f, 4, 1.0f, -3, 1.0f);
    Stereo(*dry, inL, inR, l, r);
    CHECK(l == inL && r == inR);
    dry->SetWetOnly(true);
    Stereo(*dry, inL, inR, l, r);
    CHECK(std::all_of(l.begin(), l.end(), [](float v) { return v == 0.0f; }));

    // Mono is the left of the same in stereo, and with no spread both sides are alike
    auto mono = Make(), both = Make();
    Set(*mono, 0.6f, 4, 1.0f, -3, 0.5f);
    Set(*both, 0.6f, 4, 1.0f, -3, 0.5f);
    Stereo(*both, inL, inL, l, r);
    CHECK(Mono(*mono, inL) == l);
    CHECK(l == r);

    // Fully spread, each voice is on its own side, just as it is alone
    auto spread = Make(), first = Make(), second = Make();
    Set(*spread, 1.0f, 4, 1.0f, -3, 1.0f, 1.0f);
    Set(*first, 1.0f, 4, 1.0f, -3, 0.0f);
    Set(*second, 1.0f, 4, 0.0f, -3, 1.0f);
    Stereo(*spread, inL, inL, l, r);
    CHECK(Mono(*first, inL) == l);
    CHECK(Mono(*second, inL) == r);

    // 0 semitones settles to a plain delay of 15 ms, whatever it was before
    for (int before : {12, -12, 4}) {
        auto e = Make();
        Set(*e, 1.0f, before, 1.0f, 0, 0.0f);
        Mono(*e, inL);
        Set(*e, 1.0f, 0, 1.0f, 0, 0.0f);
        const Signal out = Mono(*e, inL);
        bool same = true;
        for (size_t i = 9600; i < out.size(); i++) same = same && out[i] == inL[i - 720];
        CHECK(same);
    }
}

// Every setting changed at random as it plays: finite, no louder than its
// voices can be together, no clicks, and silent after silence
void TestChanging() {
    Signal in(20000 * kBlock);
    for (size_t i = 0; i < in.size(); i++) in[i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 220.0 * i / kSampleRate));
    auto e = Make();
    Set(*e, 1.0f, 4, 1.0f, -3, 1.0f);
    uint32_t seed = 5;
    auto random = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    // Only the intervals first, where a click would be the effect's own fault
    float peak = 0.0f, step = 0.0f, last = 0.0f;
    Signal l(kBlock), r(kBlock);
    for (size_t p = 0; p < in.size(); p += kBlock) {
        const bool levels = p >= in.size() / 2;
        if (random() < 0.05f) {
            const int v1 = static_cast<int>(random() * 25.0f) - 12, v2 = static_cast<int>(random() * 25.0f) - 12;
            if (levels) Set(*e, random(), v1, random(), v2, random(), random());
            else Set(*e, 1.0f, v1, 1.0f, v2, 1.0f);
        }
        e->ProcessStereo(&in[p], &in[p], l.data(), r.data(), kBlock);
        for (size_t i = 0; i < kBlock; i++) {
            const float v = std::max(std::fabs(l[i]), std::fabs(r[i]));
            peak = std::isfinite(v) ? std::max(peak, v) : 1e9f;
            if (!levels) step = std::max(step, std::fabs(l[i] - last));
            last = l[i];
        }
    }
    CHECK(peak <= 1.02f);
    // Two voices, each up to an octave up, and their fades
    std::printf("intervals changed as it plays: biggest step %.4f\n", step);
    CHECK(step <= 2.0 * 1.05 * (0.5 * 2.0 * kPi * 440.0 / kSampleRate + 1.5 / 360.0));
    const Signal silence(200 * kBlock, 0.0f);
    Signal sl, sr;
    Stereo(*e, silence, silence, sl, sr);
    CHECK(sl.back() == 0.0f && sr.back() == 0.0f);
}

} // namespace

int main() {
    TestIntervals();
    TestNotes();
    TestSlidesAndChords();
    TestJoins();
    TestMixAndSpread();
    TestChanging();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
