// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for effects whose buffers live in external RAM: each instance
// has its own (effects/instancepool.h), claimed at Init() and kept, so two
// instances never hear each other and selecting one sets nothing up. Once an
// effect is left, what it kept is cleared a piece at a time, so selecting it
// again plays nothing old (effects/retainedaudio.h).
//
// Build and run on a PC from the repository root with MSVC, after building
// DaisySP into daisysp.lib as described at the top of factorychaintests.cpp,
// with the same includes:
//   cl /std:c++20 /EHsc /D_USE_MATH_DEFINES /I. /Itests\host\stubs <includes> tests\host\effecttests.cpp effects\reverbeffect.cpp effects\twelvestringeffect.cpp effects\slapbackdelayeffect.cpp effects\moddelayeffect.cpp effects\delayeffect.cpp effects\choruseffect.cpp effects\flangereffect.cpp effects\tempoeffect.cpp effects\effect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp daisysp.lib /Fe:effecttests.exe && effecttests.exe

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "effects/choruseffect.h"
#include "effects/delayeffect.h"
#include "effects/flangereffect.h"
#include "effects/instancepool.h"
#include "effects/moddelayeffect.h"
#include "effects/retainedaudio.h"
#include "effects/reverbeffect.h"
#include "effects/slapbackdelayeffect.h"
#include "effects/twelvestringeffect.h"

using namespace perspective;

// The firmware defines this with Perspective; the metronome is off here
int perspective::CurrentMetronomeMode() { return 0; }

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

constexpr float kSampleRate = 48000.0f;
constexpr size_t kBlock = 48;

// An impulse, then silence
std::vector<float> Impulse(size_t samples) {
    std::vector<float> x(samples, 0.0f);
    x[0] = 1.0f;
    return x;
}

std::vector<float> Silence(size_t samples) {
    return std::vector<float>(samples, 0.0f);
}

// Runs the effect in stereo, the same signal on both inputs; returns the left
std::vector<float> Run(Effect& e, const std::vector<float>& in) {
    std::vector<float> outL(in.size(), 0.0f), outR(in.size(), 0.0f);
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) {
        e.ProcessStereo(in.data() + pos, in.data() + pos, outL.data() + pos, outR.data() + pos, kBlock);
    }
    return outL;
}

float Peak(const std::vector<float>& a) {
    float p = 0.0f;
    for (float x : a) p = std::fmax(p, std::fabs(x));
    return p;
}

template <typename T>
std::unique_ptr<T> Make() {
    auto e = std::make_unique<T>();
    e->Init(kSampleRate);
    e->OnSelected();
    return e;
}

void TestPool() {
    struct Big {
        float values[64];
    };
    static Big storage[2];
    InstancePool<Big, 2> pool(storage);
    storage[0].values[5] = 3.0f;  // As external RAM holds garbage at startup
    size_t claimedBefore = ExternalBytesClaimed();
    Big* a = pool.Claim();
    Big* b = pool.Claim();
    CHECK(a && b && a != b);
    CHECK(a && a->values[5] == 0.0f);  // Zeroed on claim
    CHECK(pool.Claim() == nullptr);
    CHECK(pool.Claimed() == 2);
    CHECK(ExternalBytesClaimed() - claimedBefore == 2 * sizeof(Big));
    pool.Release(a);
    pool.Release(a);  // Twice: counted once
    CHECK(pool.Claimed() == 1);
    CHECK(ExternalBytesClaimed() - claimedBefore == sizeof(Big));
    CHECK(pool.Claim() == a);
}

// Two instances of one effect: what one is fed never reaches the other.
// With one shared buffer, the second would play the first's input.
template <typename T>
void CheckIndependent(const char* name) {
    auto a = Make<T>();
    auto b = Make<T>();
    Run(*a, Impulse(24000));
    float leaked = Peak(Run(*b, Silence(24000)));
    if (leaked != 0.0f) std::printf("  %s: second instance plays %g of the first's input\n", name, leaked);
    CHECK(leaked == 0.0f);
}

// Selecting an effect again keeps what is in its buffer: nothing is cleared
// or set up on selection (which passed audio through dry for up to 1.3 ms)
// feed and listen are in samples: a short line (the flanger's 42 ms) has to
// be heard soon after its input
template <typename T>
void CheckKeptOnSelection(const char* name, size_t feed = 2400, size_t listen = 24000) {
    auto a = Make<T>();
    Run(*a, Impulse(feed));
    // While it is selected nothing is stale: the pedal's clearing passes it
    // by, so the tails a sound change on the same chain keeps are kept
    CHECK(a->StaleAudioBytes() == 0);
    CHECK(a->ClearStaleAudio(SIZE_MAX) == 0);
    a->OnDeselected();
    a->OnSelected();
    float tail = Peak(Run(*a, Silence(listen)));
    if (tail <= 1e-4f) std::printf("  %s: nothing left after selecting it again (%g)\n", name, tail);
    CHECK(tail > 1e-4f);
}

// The pedal's foreground clearing, as Perspective does it (perspective.cpp)
constexpr size_t kPassBytes = 16 * 1024;  // Perspective::kStaleAudioBytesPerPass

void Leave(Effect& e) {
    e.OnDeselected();
    e.MarkAudioStale();
}

// Selecting it again: the rest is cleared, then OnSelected(). Returns the
// bytes that were left to clear.
size_t Select(Effect& e) {
    size_t cleared = e.ClearStaleAudio(SIZE_MAX);
    e.OnSelected();
    return cleared;
}

// Left with a tail ringing, cleared in passes while other sounds play, then
// selected again: it plays silence, not what it held. Then the same, selected
// again after one pass: the rest is cleared in the switch.
template <typename T>
void CheckClearedAfterLeaving(const char* name, size_t feed = 2400, size_t listen = 24000) {
    auto a = Make<T>();
    Run(*a, Impulse(feed));
    Leave(*a);
    const size_t total = a->StaleAudioBytes();
    CHECK(total > 0);
    size_t passes = 0;
    while (a->StaleAudioBytes() > 0 && passes < 1000) {
        size_t cleared = a->ClearStaleAudio(kPassBytes);
        CHECK(cleared > 0 && cleared <= kPassBytes);
        ++passes;
    }
    CHECK(passes == (total + kPassBytes - 1) / kPassBytes);
    CHECK(a->ClearStaleAudio(kPassBytes) == 0);
    CHECK(Select(*a) == 0);
    float stale = Peak(Run(*a, Silence(listen)));
    if (stale != 0.0f) std::printf("  %s: plays %g after it was cleared\n", name, stale);
    CHECK(stale == 0.0f);
    // And it still works
    CHECK(Peak(Run(*a, Impulse(feed))) > 0.0f);

    auto b = Make<T>();
    Run(*b, Impulse(feed));
    Leave(*b);
    b->ClearStaleAudio(kPassBytes);
    CHECK(b->StaleAudioBytes() > 0 || total <= kPassBytes);
    CHECK(Select(*b) == (total > kPassBytes ? total - kPassBytes : 0));
    CHECK(b->StaleAudioBytes() == 0);
    stale = Peak(Run(*b, Silence(listen)));
    if (stale != 0.0f) std::printf("  %s: plays %g when selected again mid-clear\n", name, stale);
    CHECK(stale == 0.0f);
}

void TestRetainedAudio() {
    uint8_t a[100], b[50], c[10], d[10];
    std::memset(a, 1, sizeof(a));
    std::memset(b, 1, sizeof(b));
    std::memset(c, 1, sizeof(c));
    RetainedAudio r;
    CHECK(r.StaleBytes() == 0 && r.Clear(1000) == 0);  // Nothing listed
    r.MarkStale();
    CHECK(r.StaleBytes() == 0);
    CHECK(r.Add(a, sizeof(a)) && r.Add(b, sizeof(b)) && r.Add(c, sizeof(c)));
    CHECK(!r.Add(d, sizeof(d)));  // kMaxRegions
    CHECK(r.RegionCount() == 3 && r.TotalBytes() == 160);
    CHECK(r.StaleBytes() == 0 && r.Clear(1000) == 0);  // Not stale: nothing cleared
    CHECK(a[0] == 1);
    r.MarkStale();
    CHECK(r.StaleBytes() == 160);
    CHECK(r.Clear(60) == 60);  // Part of the first region
    CHECK(a[59] == 0 && a[60] == 1 && r.StaleBytes() == 100);
    CHECK(r.Clear(60) == 60);  // Across the first and second
    CHECK(a[99] == 0 && b[19] == 0 && b[20] == 1 && r.StaleBytes() == 40);
    r.MarkStale();             // Left again: from the start
    CHECK(r.StaleBytes() == 160);
    std::memset(a, 1, sizeof(a));
    CHECK(r.Clear(SIZE_MAX) == 160 && r.StaleBytes() == 0);
    CHECK(a[0] == 0 && b[49] == 0 && c[9] == 0);
    CHECK(r.Clear(SIZE_MAX) == 0);
}

void TestReverb() {
    CheckClearedAfterLeaving<ReverbEffect>("reverb");
    CheckIndependent<ReverbEffect>("reverb");
    CheckKeptOnSelection<ReverbEffect>("reverb");

    // Four reverbs fit; a fifth passes audio through unchanged
    std::vector<std::unique_ptr<ReverbEffect>> reverbs;
    for (int i = 0; i < 4; ++i) reverbs.push_back(Make<ReverbEffect>());
    auto fifth = Make<ReverbEffect>();
    std::vector<float> in = Impulse(4800);
    in[100] = 0.5f;
    CHECK(Run(*fifth, in) == in);
    CHECK(Peak(Run(*reverbs[3], Impulse(4800))) > 0.0f);
    // Freeing one lets the next reverb have it
    reverbs.pop_back();
    auto again = Make<ReverbEffect>();
    CHECK(Run(*again, in) != in);
}

void TestTwelveString() {
    CheckClearedAfterLeaving<TwelveStringEffect>("12-string");
    CheckIndependent<TwelveStringEffect>("12-string");
    CheckKeptOnSelection<TwelveStringEffect>("12-string");
}

void TestSlapback() {
    CheckClearedAfterLeaving<SlapbackDelayEffect>("slapback");
    CheckIndependent<SlapbackDelayEffect>("slapback");
    CheckKeptOnSelection<SlapbackDelayEffect>("slapback");

    // Each keeps its own time: the echo comes at 50 ms and 150 ms, whichever
    // was updated last
    auto a = Make<SlapbackDelayEffect>();
    auto b = Make<SlapbackDelayEffect>();
    a->FindParameterById(2)->SetValue(50.0f);
    b->FindParameterById(2)->SetValue(150.0f);
    a->Update();
    b->Update();
    a->FindParameterById(0)->SetValue(1.0f);
    std::vector<float> outA = Run(*a, Impulse(9600));
    CHECK(std::fabs(outA[2400]) > 0.5f);   // 50 ms
    CHECK(std::fabs(outA[7200]) < 0.5f);
}

void TestChorusAndFlanger() {
    CheckIndependent<ChorusEffect>("chorus");
    CheckKeptOnSelection<ChorusEffect>("chorus");
    CheckIndependent<FlangerEffect>("flanger");
    CheckKeptOnSelection<FlangerEffect>("flanger", kBlock, 2400);
    CheckClearedAfterLeaving<ChorusEffect>("chorus");
    CheckClearedAfterLeaving<FlangerEffect>("flanger", kBlock, 2400);
    // Their lines are in external RAM, not in the object on the heap
    size_t before = ExternalBytesClaimed();
    auto chorus = Make<ChorusEffect>();
    CHECK(ExternalBytesClaimed() - before == 2 * ChorusEffect::kMaxDelaySamples * sizeof(float));
    CHECK(sizeof(ChorusEffect) < 1024);
    CHECK(sizeof(FlangerEffect) < 1024);
    CHECK(sizeof(TwelveStringEffect) < 1024);
}

void TestDelayPool() {
    // Every delay has its own pair: 32 fit, the 33rd passes audio through
    std::vector<std::unique_ptr<DelayEffect>> delays;
    for (size_t i = 0; i < MAX_DELAY_INSTANCES; ++i) delays.push_back(Make<DelayEffect>());
    auto extra = Make<DelayEffect>();
    std::vector<float> in = Impulse(48000);  // Long enough for the 500 ms echo
    CHECK(Run(*extra, in) == in);
    CHECK(Run(*delays.back(), in) != in);
    extra.reset();
    size_t claimed = ExternalBytesClaimed();
    delays.clear();
    CHECK(claimed - ExternalBytesClaimed() == MAX_DELAY_INSTANCES * 2 * sizeof(DelayLine<float, MAX_DELAY>));
    CheckIndependent<DelayEffect>("delay");
    CheckKeptOnSelection<DelayEffect>("delay");
    CheckClearedAfterLeaving<DelayEffect>("delay");
}

void TestModDelay() {
    CheckClearedAfterLeaving<ModDelayEffect>("mod delay");
    CheckIndependent<ModDelayEffect>("mod delay");
    CheckKeptOnSelection<ModDelayEffect>("mod delay");
}

} // namespace

int main() {
    TestPool();
    TestRetainedAudio();
    TestReverb();
    TestTwelveString();
    TestSlapback();
    TestModDelay();
    TestDelayPool();
    TestChorusAndFlanger();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
