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
//   cl /std:c++20 /EHsc /D_USE_MATH_DEFINES /I. /Itests\host\stubs <includes> tests\host\effecttests.cpp effects\reverbeffect.cpp effects\twelvestringeffect.cpp effects\slapbackdelayeffect.cpp effects\tremoloeffect.cpp effects\moddelayeffect.cpp effects\delayeffect.cpp effects\detuneeffect.cpp effects\harmonisereffect.cpp effects\choruseffect.cpp effects\flangereffect.cpp effects\metronome.cpp effects\tempoeffect.cpp effects\effect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp daisysp.lib /Fe:effecttests.exe && effecttests.exe

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "effects/choruseffect.h"
#include "effects/delayeffect.h"
#include "effects/detuneeffect.h"
#include "effects/flangereffect.h"
#include "effects/harmonisereffect.h"
#include "effects/instancepool.h"
#include "effects/moddelayeffect.h"
#include "effects/retainedaudio.h"
#include "effects/reverbeffect.h"
#include "effects/slapbackdelayeffect.h"
#include "effects/tremoloeffect.h"
#include "effects/twelvestringeffect.h"

using namespace perspective;

// The firmware defines this with Perspective; the metronome is off here
int g_metronomeMode = 0;  // The metronome sound, as the setting
int perspective::CurrentMetronomeMode() { return g_metronomeMode; }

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

    // Sixteen reverbs fit; one more passes audio through unchanged
    std::vector<std::unique_ptr<ReverbEffect>> reverbs;
    for (int i = 0; i < 16; ++i) reverbs.push_back(Make<ReverbEffect>());
    auto extra = Make<ReverbEffect>();
    std::vector<float> in = Impulse(4800);
    in[100] = 0.5f;
    CHECK(Run(*extra, in) == in);
    CHECK(Peak(Run(*reverbs.back(), Impulse(4800))) > 0.0f);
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
    a.reset();
    b.reset();

    // Eight fit; one more passes audio through unchanged
    std::vector<std::unique_ptr<SlapbackDelayEffect>> slapbacks;
    for (int i = 0; i < 8; ++i) slapbacks.push_back(Make<SlapbackDelayEffect>());
    auto extra = Make<SlapbackDelayEffect>();
    std::vector<float> in = Impulse(9600);
    CHECK(Run(*extra, in) == in);
    CHECK(Run(*slapbacks.back(), in) != in);
}

void TestDetune() {
    CheckIndependent<DetuneEffect>("detune");
    CheckKeptOnSelection<DetuneEffect>("detune", kBlock, 2400);
    CheckClearedAfterLeaving<DetuneEffect>("detune", kBlock, 2400);
    size_t before = ExternalBytesClaimed();
    auto detune = Make<DetuneEffect>();
    CHECK(ExternalBytesClaimed() - before == 2 * DetuneEffect::kLineSamples * sizeof(float));
    CHECK(sizeof(DetuneEffect) < 1024);
}

void TestHarmoniser() {
    CheckIndependent<HarmoniserEffect>("harmoniser");
    CheckKeptOnSelection<HarmoniserEffect>("harmoniser", kBlock, 2400);
    CheckClearedAfterLeaving<HarmoniserEffect>("harmoniser", kBlock, 2400);
    size_t before = ExternalBytesClaimed();
    auto harmoniser = Make<HarmoniserEffect>();
    CHECK(ExternalBytesClaimed() - before == 2 * HarmoniserEffect::kLineSamples * sizeof(float));
    CHECK(sizeof(HarmoniserEffect) < 1024);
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

// The delay's gain at a frequency for its nth repeat, wet only: a windowed
// burst in, and each repeat's own spectrum against the burst's
double RepeatGain(DelayEffect& e, double freq, int repeat) {
    constexpr size_t kBurst = 4800, kDelay = 9600;
    std::vector<float> in(kDelay * 5, 0.0f);
    for (size_t i = 0; i < kBurst; i++) {
        const double window = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * i / kBurst);
        in[i] = static_cast<float>(0.5 * window * std::sin(2.0 * 3.14159265358979 * freq * i / kSampleRate));
    }
    const std::vector<float> out = Run(e, in);
    auto size = [&](const std::vector<float>& x, size_t from) {
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < kDelay; i++) {
            const double a = 2.0 * 3.14159265358979 * freq * i / kSampleRate;
            re += x[from + i] * std::cos(a);
            im += x[from + i] * std::sin(a);
        }
        return std::sqrt(re * re + im * im);
    };
    return size(out, kDelay * repeat) / size(in, 0);
}

void TestDelayTone() {
    // Off, the default: bit for bit the delay as it was before it had a Tone,
    // in stereo and in mono, with the dry signal and without
    std::vector<float> inL(48000), inR(48000);
    uint32_t seed = 1;
    for (size_t i = 0; i < inL.size(); i++) {
        inL[i] = static_cast<float>(seed = seed * 1664525u + 1013904223u) / 4294967296.0f - 0.5f;
        inR[i] = static_cast<float>(seed = seed * 1664525u + 1013904223u) / 4294967296.0f - 0.5f;
    }
    static DelayLine<float, MAX_DELAY> lineL, lineR;
    for (bool wetOnly : {false, true}) {
        for (bool stereo : {false, true}) {
            auto e = Make<DelayEffect>();
            e->FindParameterById(3)->SetValue(37.0f);
            e->SetWetOnly(wetOnly);
            e->Update();
            CHECK(e->FindParameterById(7)->GetValue() == e->FindParameterById(7)->GetMax());
            lineL.Init();
            lineR.Init();
            lineL.SetDelay(kSampleRate * (37.0f / 1000.0f));
            lineR.SetDelay(kSampleRate * (37.0f / 1000.0f));
            const float mix = e->FindParameterById(0)->GetValue(), feedback = e->FindParameterById(1)->GetValue();
            bool same = true;
            float outL[kBlock], outR[kBlock];
            for (size_t p = 0; p < inL.size(); p += kBlock) {
                if (stereo) e->ProcessStereo(&inL[p], &inR[p], outL, outR, kBlock);
                else e->Process(&inL[p], outL, kBlock);
                for (size_t i = 0; i < kBlock; i++) {
                    const float l = lineL.Read(), r = lineR.Read();
                    lineL.Write(inL[p + i] + l * feedback);
                    lineR.Write(inR[p + i] + r * feedback);
                    same = same && outL[i] == (wetOnly ? l * mix : inL[p + i] + l * mix);
                    if (stereo) same = same && outR[i] == (wetOnly ? r * mix : inR[p + i] + r * mix);
                }
            }
            CHECK(same);
        }
    }

    // On: 3 dB down at its frequency for the first repeat, 6 for the second,
    // and the lows left alone
    for (float hz : {1000.0f, 3000.0f, 8000.0f}) {
        for (int repeat : {1, 2, 3}) {
            for (double freq : {100.0, static_cast<double>(hz), 12000.0}) {
                auto e = Make<DelayEffect>();
                e->FindParameterById(0)->SetValue(1.0f);
                e->FindParameterById(1)->SetValue(0.8f);
                e->FindParameterById(3)->SetValue(200.0f);
                e->FindParameterById(7)->SetValue(hz);
                e->SetWetOnly(true);
                e->Update();
                const double ratio = std::tan(3.14159265358979 * freq / kSampleRate) / std::tan(3.14159265358979 * hz / kSampleRate);
                const double want = -10.0 * repeat * std::log10(1.0 + ratio * ratio) + 20.0 * (repeat - 1) * std::log10(0.8);
                const double got = 20.0 * std::log10(RepeatGain(*e, freq, repeat));
                if (std::fabs(got - want) > 0.2) std::printf("  tone %g Hz, repeat %d at %g Hz: %.2f dB, not %.2f\n", hz, repeat, freq, got, want);
                CHECK(std::fabs(got - want) <= 0.2);
            }
        }
    }

    // Jumping between 1 kHz and off as a low note plays steps only by what the
    // filter changes in the note (about 0.05 of 0.5, its lag at 100 Hz), never
    // by something old in the filter
    auto e = Make<DelayEffect>();
    e->FindParameterById(0)->SetValue(1.0f);
    e->FindParameterById(1)->SetValue(0.0f);
    e->FindParameterById(3)->SetValue(50.0f);
    e->SetWetOnly(true);
    std::vector<float> in(48000), out(48000), right(48000);
    for (size_t i = 0; i < in.size(); i++) in[i] = static_cast<float>(0.5 * std::sin(2.0 * 3.14159265358979 * 100.0 * i / kSampleRate));
    for (size_t p = 0; p < in.size(); p += kBlock) {
        e->FindParameterById(7)->SetValue((p / 4800) % 2 ? 1000.0f : 20000.0f);
        e->Update();
        e->ProcessStereo(&in[p], &in[p], &out[p], &right[p], kBlock);
    }
    float step = 0.0f;
    for (size_t i = 4800; i < out.size(); i++) step = std::fmax(step, std::fabs(out[i] - out[i - 1]));
    std::printf("delay tone on and off: largest step %.4f (the note's own is 0.0065)\n", step);
    CHECK(out == right);
    CHECK(step < 0.06f);

    // Left with Tone on, it plays nothing old when selected again
    e = Make<DelayEffect>();
    e->FindParameterById(7)->SetValue(1000.0f);
    e->Update();
    Run(*e, Impulse(25008));
    e->OnDeselected();
    e->MarkAudioStale();
    e->ClearStaleAudio(SIZE_MAX);
    e->OnSelected();
    CHECK(Peak(Run(*e, Silence(48000))) == 0.0f);
}

void TestModDelay() {
    CheckClearedAfterLeaving<ModDelayEffect>("mod delay");
    CheckIndependent<ModDelayEffect>("mod delay");
    CheckKeptOnSelection<ModDelayEffect>("mod delay");
}

// The beat, for the LED and the metronome, in both the mono path (the amp
// build, and a split block's sides) and the stereo one. Up to v1.5.0 the mono
// path had neither.
void TestBeat(Effect& e, uint8_t toggleId, const char* name) {
    EffectParameter* toggle = nullptr;
    for (size_t i = 0; i < e.GetParameterCount(); i++) {
        if (e.GetParameter(i)->GetId() == toggleId) toggle = e.GetParameter(i);
    }
    CHECK(toggle != nullptr);
    if (!toggle) return;
    const std::vector<float> in = Silence(kBlock);
    std::vector<float> outL(kBlock), outR(kBlock);
    for (bool stereo : {true, false}) {
        for (bool tempo : {false, true}) {
            for (bool metronome : {false, true}) {
                toggle->SetValue(tempo ? 1.0f : 0.0f);
                e.SetTempo(2.0f);  // 120 BPM
                e.SetMetronomeEnabled(metronome);
                e.SetMetronomeLevel(0.7f);
                e.Update();
                int beats = 0;
                float last = 0.0f, peak = 0.0f;
                for (int block = 0; block < 2000; block++) {  // 2 s
                    if (stereo) e.ProcessStereo(in.data(), in.data(), outL.data(), outR.data(), kBlock);
                    else e.Process(in.data(), outL.data(), kBlock);
                    const float pulse = e.GetTempoPulseBrightness();
                    if (pulse > last + 0.5f) beats++;
                    last = pulse;
                    peak = std::fmax(peak, Peak(outL));
                }
                CHECK(e.MakesClick() == tempo);
                CHECK(tempo ? beats >= 3 && beats <= 5 : beats == 0);
                CHECK((peak > 0.001f) == (tempo && metronome));
                if (tempo && metronome) {
                    // Every metronome sound is heard, not only the bass
                    for (g_metronomeMode = 1; g_metronomeMode < 4; g_metronomeMode++) {
                        float heard = 0.0f;
                        for (int block = 0; block < 1100; block++) {
                            e.Process(in.data(), outL.data(), kBlock);
                            heard = std::fmax(heard, Peak(outL));
                        }
                        CHECK(heard > 0.01f && heard < 4.0f);
                    }
                    g_metronomeMode = 0;
                }
                if (tempo && metronome) std::printf("%s %s: %d beats in 2 s, click peak %.2f\n", name, stereo ? "stereo" : "mono", beats, peak);
            }
        }
    }
}

} // namespace

// The square wave switches smoothly, so it does not click, yet still spends
// nearly half its time silent and half at full; the others are as they were
void TestTremolo() {
    const std::vector<float> in(48000, 1.0f);
    for (float rate : {0.5f, 5.0f, 10.0f}) {
        for (int wave = 0; wave < 3; ++wave) {
            auto trem = Make<TremoloEffect>();
            trem->FindParameterById(0)->SetValue(1.0f);
            trem->FindParameterById(1)->SetValue(rate);
            trem->FindParameterById(2)->SetValue(static_cast<float>(wave));
            trem->FindParameterById(3)->SetValue(0.25f);
            trem->Update();
            std::vector<float> left(in.size()), right(in.size());
            for (size_t p = 0; p + kBlock <= in.size(); p += kBlock) {
                trem->ProcessStereo(&in[p], &in[p], &left[p], &right[p], kBlock);
            }
            const size_t used = in.size() / kBlock * kBlock;
            for (const std::vector<float>* v : {&left, &right}) {
                float step = 0.0f;
                size_t silent = 0, full = 0;
                bool within = true;
                for (size_t i = 1; i < used; ++i) step = std::max(step, std::fabs((*v)[i] - (*v)[i - 1]));
                for (size_t i = 0; i < used; ++i) {
                    silent += (*v)[i] == 0.0f;
                    full += (*v)[i] == 1.0f;
                    within = within && (*v)[i] >= 0.0f && (*v)[i] <= 1.0f;
                }
                CHECK(within);
                CHECK(step < 0.0065f);  // A smooth step over 240 samples moves at most 1.5 / 240
                if (wave == 2 && rate >= 5.0f) {
                    CHECK(silent > used * 44 / 100 && silent < used / 2);
                    CHECK(full > used * 44 / 100 && full < used / 2);
                }
            }
            if (wave == 1) CHECK(std::fabs(left[4800] - (rate == 0.5f ? 0.1f : rate == 5.0f ? 1.0f : 0.0f)) < 0.01f);
        }
    }
}

int main() {
    TestPool();
    TestRetainedAudio();
    TestReverb();
    TestTwelveString();
    TestSlapback();
    TestTremolo();
    TestModDelay();
    TestDelayPool();
    TestDelayTone();
    TestBeat(*Make<DelayEffect>(), 4, "delay");
    TestBeat(*Make<ModDelayEffect>(), 7, "mod delay");
    TestDetune();
    TestHarmoniser();
    TestChorusAndFlanger();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
