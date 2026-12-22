// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the cab convolver (effects/cabconvolver.h): its output
// against convolution done directly, for IRs of several lengths, with no
// added delay; and an IR made from the cab simulator's filters, against them.
//
// Build and run on a PC from the repository root, for example with MSVC.
// CMSIS-DSP's C files are compiled for a host with __GNUC_PYTHON__ defined,
// its own switch for that:
//   cl /std:c++20 /EHsc /O2 /D__GNUC_PYTHON__ /I. /Itests\host\stubs /Idependencies\CMSIS-DSP\Include tests\host\cabconvolvertests.cpp effects\cabconvolver.cpp effects\cabsimeffect.cpp <effect, parameter and link sources as in filtertests.cpp> <the CMSIS_SOURCES of the Makefile> /Fe:cabconvolvertests.exe && cabconvolvertests.exe

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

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

} // namespace

int main() {
    TestAgainstDirect();
    TestNoDelayAndClear();
    TestAgainstFilters();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
