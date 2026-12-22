// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the cab convolver (effects/cabconvolver.h): its output
// against convolution done directly, for IRs of several lengths, with no
// added delay; an IR made from the cab simulator's filters, against them; and
// the cab that switches between the two (effects/cab.h).
//
// Build and run on a PC from the repository root, for example with MSVC.
// CMSIS-DSP's C files are compiled for a host with __GNUC_PYTHON__ defined,
// its own switch for that:
//   cl /std:c++20 /EHsc /O2 /D__GNUC_PYTHON__ /I. /Itests\host\stubs /Idependencies\CMSIS-DSP\Include tests\host\cabconvolvertests.cpp effects\cabconvolver.cpp effects\cab.cpp effects\cabsimeffect.cpp <effect, parameter and link sources as in filtertests.cpp> <the CMSIS_SOURCES of the Makefile> /Fe:cabconvolvertests.exe && cabconvolvertests.exe

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "effects/cab.h"
#include "effects/cabconvolver.h"
#include "effects/cabsimeffect.h"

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

constexpr size_t kBlock = CabConvolver::kBlock;
using Memory = CabConvolver::Memory<CabConvolver::kMaxSamples>;

struct Noise {
    uint32_t state = 1;
    float Next() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(static_cast<int32_t>(state)) / 2147483648.0f;
    }
};

std::vector<float> MakeNoise(size_t n, uint32_t seed) {
    Noise noise{seed};
    std::vector<float> x(n);
    for (float& v : x) v = noise.Next();
    return x;
}

std::vector<float> Run(CabConvolver& c, const std::vector<float>& in) {
    std::vector<float> out(in.size());
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) c.Process(in.data() + pos, out.data() + pos);
    return out;
}

double LargestDifference(const std::vector<float>& a, const std::vector<double>& b) {
    double d = 0.0;
    for (size_t i = 0; i < a.size(); i++) d = std::fmax(d, std::fabs(a[i] - b[i]));
    return d;
}

std::vector<double> Direct(const std::vector<float>& h, const std::vector<float>& x) {
    std::vector<double> y(x.size(), 0.0);
    for (size_t i = 0; i < x.size(); i++) {
        for (size_t j = 0; j < h.size() && j <= i; j++) y[i] += static_cast<double>(h[j]) * x[i - j];
    }
    return y;
}

void TestAgainstDirect() {
    auto memory = std::make_unique<Memory>();
    CabConvolver c;
    CHECK(c.Init(*memory));
    for (size_t length : {1u, 47u, 48u, 49u, 96u, 1000u, 1024u, 2048u}) {
        std::vector<float> h = MakeNoise(length, 7);
        for (size_t i = 0; i < length; i++) h[i] *= std::exp(-6.0f * static_cast<float>(i) / static_cast<float>(length));
        CHECK(c.SetImpulse(h.data(), h.size()));
        CHECK(c.Partitions() == (length + 47) / 48);
        // Long enough for the history to wrap round twice
        std::vector<float> x = MakeNoise(kBlock * 100, 3);
        std::vector<double> y = Direct(h, x);
        double peak = 0.0;
        for (double v : y) peak = std::fmax(peak, std::fabs(v));
        const double d = LargestDifference(Run(c, x), y);
        std::printf("%zu samples: largest difference %.1f dB below the peak\n", length, -20.0 * std::log10(d / peak + 1e-30));
        CHECK(d < peak * 1e-5);  // 100 dB down
    }
}

void TestNoDelayAndClear() {
    auto memory = std::make_unique<Memory>();
    CabConvolver c;
    std::vector<float> x = MakeNoise(kBlock * 60, 5);
    CHECK(c.Init(*memory));
    for (float v : Run(c, x)) CHECK(v == 0.0f);  // No IR yet: silence
    const float one = 1.0f;
    CHECK(c.SetImpulse(&one, 1));
    std::vector<double> same(x.begin(), x.end());
    CHECK(LargestDifference(Run(c, x), same) < 1e-6);  // In step, not a sample late

    std::vector<float> h = MakeNoise(2048, 9);
    CHECK(c.SetImpulse(h.data(), h.size()));
    Run(c, x);
    c.Clear();
    for (float v : Run(c, std::vector<float>(kBlock * 60, 0.0f))) CHECK(v == 0.0f);

    // Refused, and the one before kept
    CHECK(!c.SetImpulse(h.data(), 0));
    std::vector<float> tooLong(CabConvolver::kMaxSamples + kBlock, 0.0f);
    CHECK(!c.SetImpulse(tooLong.data(), tooLong.size()));
    CHECK(c.Partitions() == 43);

    // In place
    std::vector<float> a = x, b = Run(c, x);
    c.Clear();
    for (size_t pos = 0; pos < a.size(); pos += kBlock) c.Process(a.data() + pos, a.data() + pos);
    CHECK(a == b);
}

// What the test build plays: the filters' own impulse response
void TestAgainstFilters() {
    CabSimEffect filters, made;
    filters.Init(48000.0f);
    made.Init(48000.0f);
    std::vector<float> h(2064, 0.0f);
    h[0] = 1.0f;
    for (size_t pos = 0; pos < h.size(); pos += kBlock) made.Process(h.data() + pos, h.data() + pos, kBlock);
    auto memory = std::make_unique<Memory>();
    CabConvolver c;
    CHECK(c.Init(*memory) && c.SetImpulse(h.data(), 2048));
    std::vector<float> x = MakeNoise(kBlock * 200, 11), y(x.size());
    filters.Process(x.data(), y.data(), x.size());
    const double d = LargestDifference(Run(c, x), std::vector<double>(y.begin(), y.end()));
    std::printf("against the filters: largest difference %.6f\n", d);
    CHECK(d < 0.001);
}

// Runs the cab on a steady input of 1, noting the largest step between
// samples, from *last
float LargestStep(Cab& cab, float* last, int blocks) {
    float in[kBlock], out[kBlock], step = 0.0f;
    for (float& v : in) v = 1.0f;
    for (int b = 0; b < blocks; b++) {
        cab.Process(in, out, kBlock);
        for (float v : out) {
            step = std::fmax(step, std::fabs(v - *last));
            *last = v;
        }
    }
    return step;
}

void TestSwitching() {
    auto memory = std::make_unique<Cab::Memory>();
    CabSimEffect filters;
    filters.Init(48000.0f);
    filters.GetParameter(4)->SetValue(0.0f);  // Level, dB
    filters.Update();
    Cab cab;
    cab.Init(filters, *memory);

    // Silent, and ready, until told what to play
    float last = 0.0f;
    CHECK(LargestStep(cab, &last, 3) == 0.0f && last == 0.0f);
    CHECK(cab.ReadyToSwitch());

    // Fades in, then plays the IR exactly
    constexpr float kLimit = 1.01f / static_cast<float>(Cab::kFadeSamples);
    const float one[] = {1.0f}, half[] = {0.5f};
    CHECK(cab.UseIr(one, 1));
    CHECK(LargestStep(cab, &last, 10) <= kLimit);
    CHECK(std::fabs(last - 1.0f) < 1e-5f);

    // To another IR: not before the fade out is done, and no step in it
    CHECK(!cab.ReadyToSwitch());
    float step = 0.0f;
    int waits = 0;
    while (!cab.ReadyToSwitch() && waits < 100) {
        step = std::fmax(step, LargestStep(cab, &last, 1));
        waits++;
    }
    CHECK(waits == static_cast<int>(Cab::kFadeSamples / kBlock));
    CHECK(step <= kLimit && last == 0.0f);
    CHECK(LargestStep(cab, &last, 2) == 0.0f);  // Silent for as long as it takes
    CHECK(cab.UseIr(half, 1));
    CHECK(LargestStep(cab, &last, 10) <= kLimit);
    CHECK(std::fabs(last - 0.5f) < 1e-5f);

    // Asked to switch part way through a fade in: out from there
    while (!cab.ReadyToSwitch()) LargestStep(cab, &last, 1);
    CHECK(cab.UseIr(one, 1));
    CHECK(LargestStep(cab, &last, 2) <= kLimit);
    CHECK(!cab.ReadyToSwitch());
    CHECK(LargestStep(cab, &last, 5) <= kLimit && last == 0.0f && cab.ReadyToSwitch());

    // The level setting applies to an IR, without a jump
    CHECK(cab.UseIr(one, 1));
    LargestStep(cab, &last, 10);
    filters.GetParameter(4)->SetValue(-6.0f);
    filters.Update();
    CHECK(LargestStep(cab, &last, 3) < 0.02f);
    CHECK(std::fabs(last - std::pow(10.0f, -6.0f / 20.0f)) < 1e-4f);

    // An IR that cannot be used leaves it silent, for the filters
    while (!cab.ReadyToSwitch()) LargestStep(cab, &last, 1);
    CHECK(!cab.UseIr(nullptr, 0) && !cab.UseIr(one, 0) && !cab.UseIr(one, CabConvolver::kMaxSamples + 1));
    CHECK(cab.ReadyToSwitch());

    // The filters, once in: the same as the filters alone, with nothing left
    // over from before
    CabSimEffect alone;
    alone.Init(48000.0f);
    alone.GetParameter(4)->SetValue(-6.0f);
    alone.Update();
    cab.UseFilters();
    const std::vector<float> x = MakeNoise(kBlock * 40, 9);
    std::vector<float> a(x.size()), b(x.size());
    for (size_t pos = 0; pos < x.size(); pos += kBlock) {
        cab.Process(x.data() + pos, a.data() + pos, kBlock);
        alone.Process(x.data() + pos, b.data() + pos, kBlock);
    }
    double d = 0.0;
    for (size_t i = Cab::kFadeSamples; i < x.size(); i++) d = std::fmax(d, std::fabs(a[i] - b[i]));
    CHECK(d == 0.0);
}

} // namespace

int main() {
    TestAgainstDirect();
    TestNoDelayAndClear();
    TestAgainstFilters();
    TestSwitching();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
