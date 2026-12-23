// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the factory chains (the standard chains from DaisyChains, as the built-in
// configuration effects/defaultconfiguration.h carries them):
// every record decodes and encodes back to the same bytes and fits the
// protocol; every chain builds from the real primitives and makes sound
// across its controls' ranges; and the behaviour the chains added or changed
// (Sandman's keyed gate, Mysterious's reverb, Streets's tempo). Until phase 6 merged, these also compared each chain sample
// for sample with the C++ compound it replaced; they were deleted in
// b6f024e, and its parent has them (tests/host/equivalencetests.cpp and
// tests/host/legacy).
//
// Build and run on a PC from the repository root, for example with MSVC.
// First DaisySP, once, into daisysp.lib (all of Source and DaisySP-LGPL\Source except
// Filters\ladder.cpp, which uses a GCC-only attribute), with /D_USE_MATH_DEFINES
// and /I for dependencies\DaisySP\Source, DaisySP\DaisySP-LGPL\Source and each
// folder in them:
//   cl /std:c++20 /EHsc /O2 /c /D_USE_MATH_DEFINES <includes> <sources> && lib /OUT:daisysp.lib *.obj
// Then, with the same includes:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs <includes> tests\host\factorychaintests.cpp effects\slapbackdelayeffect.cpp effects\moddelayeffect.cpp effects\choruseffect.cpp effects\tremoloeffect.cpp effects\detuneeffect.cpp effects\harmonisereffect.cpp effects\driveeffect.cpp effects\filtereffect.cpp effects\compressoreffect.cpp effects\twelvestringeffect.cpp effects\flangereffect.cpp effects\reverbeffect.cpp effects\autowaheffect.cpp effects\tonestackeffect.cpp effects\noisegateeffect.cpp effects\autowahv2effect.cpp effects\delayeffect.cpp effects\metronome.cpp effects\tempoeffect.cpp core\chain\chain.cpp core\config\config.cpp effects\blockeffect.cpp effects\chaineffect.cpp effects\effect.cpp effects\compoundeffect.cpp core\describe\description.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp daisysp.lib /Fe:factorychaintests.exe && factorychaintests.exe

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/chain/chain.h"
#include "core/describe/description.h"
#include "core/link/protocol.h"
#include "effects/chaineffect.h"
#include "effects/choruseffect.h"
#include "effects/tremoloeffect.h"
#include "effects/autowahv2effect.h"
#include "effects/compressoreffect.h"
#include "effects/flangereffect.h"
#include "effects/reverbeffect.h"
#include "effects/twelvestringeffect.h"
#include "effects/delayeffect.h"
#include "effects/moddelayeffect.h"
#include "effects/detuneeffect.h"
#include "effects/harmonisereffect.h"
#include "effects/driveeffect.h"
#include "effects/filtereffect.h"
#include "effects/noisegateeffect.h"
#include "effects/tonestackeffect.h"
#include "effects/slapbackdelayeffect.h"
#include "core/config/config.h"
#include "effects/defaultconfiguration.h"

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

// The primitives these tests can build without DaisySP
Effect* CreateHostPrimitive(const char* key) {
    if (std::strcmp(key, "drive") == 0) return new DriveEffect();
    if (std::strcmp(key, "tone_stack") == 0) return new ToneStackEffect();
    if (std::strcmp(key, "noise_gate") == 0) return new NoiseGateEffect();
    if (std::strcmp(key, "autowah_v2") == 0) return new AutowahV2Effect();
    if (std::strcmp(key, "delay") == 0) return new DelayEffect();
    if (std::strcmp(key, "mod_delay") == 0) return new ModDelayEffect();
    if (std::strcmp(key, "compressor") == 0) return new CompressorEffect();
    if (std::strcmp(key, "twelve_string") == 0) return new TwelveStringEffect();
    if (std::strcmp(key, "flanger") == 0) return new FlangerEffect();
    if (std::strcmp(key, "reverb") == 0) return new ReverbEffect();
    if (std::strcmp(key, "slapback") == 0) return new SlapbackDelayEffect();
    if (std::strcmp(key, "filter") == 0) return new FilterEffect();
    if (std::strcmp(key, "detune") == 0) return new DetuneEffect();
    if (std::strcmp(key, "harmoniser") == 0) return new HarmoniserEffect();
    if (std::strcmp(key, "chorus") == 0) return new ChorusEffect();
    if (std::strcmp(key, "tremolo") == 0) return new TremoloEffect();
    return nullptr;
}

// A factory chain's record, as the built-in configuration carries it
struct Record {
    const char* key;
    const uint8_t* data;
    size_t size;
};

const std::vector<Record>& FactoryChains() {
    static config::Configuration configuration;
    static std::vector<Record> all;
    if (all.empty() && config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), configuration) ==
                           config::Error::None) {
        for (const config::ChainEntry& e : configuration.chains) {
            if (e.kind == config::ChainKind::Chain) all.push_back({e.key, e.record, e.recordSize});
        }
    }
    return all;
}

const Record* FindRecord(const char* key) {
    for (const Record& r : FactoryChains()) {
        if (std::strcmp(r.key, key) == 0) return &r;
    }
    return nullptr;
}

ChainEffect* MakeChain(const char* key) {
    const Record* r = FindRecord(key);
    if (!r) return nullptr;
    chain::Spec spec;
    if (chain::Decode(r->data, r->size, spec) != chain::Error::None) return nullptr;
    ChainEffect* chain = new ChainEffect(spec, CreateHostPrimitive);
    chain->SetRecord(r->data, r->size);  // As CreateChain() does
    return chain;
}

// A guitar-like test signal: plucks with decaying partials, palm-muted chugs,
// silence with a little noise (for the gate), at a range of levels
std::vector<float> TestSignal(size_t samples, unsigned seed) {
    std::vector<float> x(samples);
    uint32_t state = seed;
    auto noise = [&state]() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / 8388608.0f - 1.0f;
    };
    const float freqs[] = {82.4f, 110.0f, 146.8f, 196.0f, 246.9f, 329.6f};
    for (size_t i = 0; i < samples; i++) {
        size_t note = i / 6000;           // A new event every 125 ms
        size_t t = i % 6000;
        float env = 0.0f;
        switch (note % 4) {
            case 0: env = 0.8f * std::exp(-static_cast<float>(t) / 9000.0f); break;   // Sustained pluck
            case 1: env = 0.5f * std::exp(-static_cast<float>(t) / 600.0f); break;    // Chug
            case 2: env = 0.0f; break;                                                 // Silence
            case 3: env = 0.1f * std::exp(-static_cast<float>(t) / 3000.0f); break;   // Quiet
        }
        float f = freqs[note % 6];
        float ph = 2.0f * 3.14159265f * f * static_cast<float>(i) / kSampleRate;
        x[i] = env * (std::sin(ph) + 0.5f * std::sin(2.0f * ph) + 0.25f * std::sin(3.0f * ph)) +
               0.002f * noise();
    }
    return x;
}

std::vector<uint8_t> Describe(Effect* e) {
    std::vector<uint8_t> buf(16384);
    buf.resize(describe::WriteDescription(e, 7, 0, buf.data(), buf.size()));
    return buf;
}

std::vector<uint8_t> Values(Effect* e) {
    std::vector<uint8_t> buf(4096);
    buf.resize(describe::WriteValues(e, 7, 0, buf.data(), buf.size()));
    return buf;
}

struct Setting {
    uint8_t id;      // 255: tap tempo at `value` Hz instead
    float value;
};

// What an effect did through a script: output and values after each step
struct Run {
    std::vector<std::vector<float>> mono;   // Defaults, then after each setting
    std::vector<std::vector<uint8_t>> values;
    std::vector<float> stereoL, stereoR;
    float envelope = 0.0f;
    float pulse = 0.0f;
};

void Process(Effect* e, const std::vector<float>& in, std::vector<float>& out) {
    out.assign(in.size(), 0.0f);
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) {
        e->SetKeyInput(in.data() + pos, kBlock);  // Keyed from the input, as the callback does
        e->Process(in.data() + pos, out.data() + pos, kBlock);
    }
}

// Selects the effect as the pedal does, runs the script, then deselects it.
// Some primitives share a single DSP instance (the reverb, the twelve
// string's pitch shifter, the slapback's delay line). Half a second of
// silence after selecting flushes what an earlier test left in the
// slapback, which is not reset on selection.
Run RunScript(Effect* e, const Setting* settings, size_t count,
              const std::vector<float>& in, const std::vector<float>& inR) {
    Run r;
    e->OnSelected();
    e->Update();
    {
        std::vector<float> silence(24000, 0.0f), outL(24000), outR(24000);
        for (size_t pos = 0; pos + kBlock <= silence.size(); pos += kBlock) {
            e->SetKeyInput(silence.data() + pos, kBlock);
            e->ProcessStereo(silence.data() + pos, silence.data() + pos, outL.data() + pos, outR.data() + pos, kBlock);
        }
    }
    r.values.push_back(Values(e));
    r.mono.emplace_back();
    Process(e, in, r.mono.back());
    for (size_t i = 0; i < count; i++) {
        const Setting& s = settings[i];
        if (s.id == 255) {
            e->SetTempo(s.value);
        } else {
            e->FindParameterById(s.id)->SetValue(s.value);
        }
        e->Update();
        r.values.push_back(Values(e));
        r.mono.emplace_back();
        Process(e, in, r.mono.back());
    }
    r.stereoL.assign(in.size(), 0.0f);
    r.stereoR.assign(in.size(), 0.0f);
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) {
        e->SetKeyInput(in.data() + pos, kBlock);
        e->ProcessStereo(in.data() + pos, inR.data() + pos, r.stereoL.data() + pos, r.stereoR.data() + pos, kBlock);
    }
    r.envelope = e->GetEnvelopeBrightness();
    r.pulse = e->GetTempoPulseBrightness();
    e->OnDeselected();
    return r;
}

float MaxDiff(const std::vector<float>& a, const std::vector<float>& b) {
    float d = 0.0f;
    for (size_t i = 0; i < a.size() && i < b.size(); i++) d = std::fmax(d, std::fabs(a[i] - b[i]));
    return a.size() == b.size() ? d : INFINITY;
}

float Peak(const std::vector<float>& a) {
    float p = 0.0f;
    for (float x : a) p = std::fmax(p, std::fabs(x));
    return p;
}

// Builds the chain and runs it through a script: valid, making sound (and
// nothing but finite samples) after every step, mono and stereo. Returns the
// chain, initialised, for further checks; the caller deletes it.
bool Finite(const std::vector<float>& a) {
    for (float x : a) {
        if (!std::isfinite(x)) return false;
    }
    return true;
}

ChainEffect* CheckChain(const char* key, const Setting* settings, size_t count) {
    ChainEffect* chain = MakeChain(key);
    CHECK(chain != nullptr);
    if (!chain) return nullptr;
    chain->Init(kSampleRate);
    CHECK(chain->IsValid());
    if (!chain->IsValid()) {
        std::printf("  %s: %s\n", key, chain->GetError());
        delete chain;
        return nullptr;
    }
    CHECK(std::strcmp(chain->GetTypeKey(), key) == 0);

    const std::vector<float> in = TestSignal(48000 * 2, 1);
    const std::vector<float> inR = TestSignal(48000 * 2, 2);
    const Run r = RunScript(chain, settings, count, in, inR);
    for (size_t i = 0; i < r.mono.size(); i++) {
        bool ok = Finite(r.mono[i]) && Peak(r.mono[i]) > 0.01f;
        if (!ok) {
            if (i == 0) std::printf("  %s defaults: silent or not finite\n", key);
            else std::printf("  %s id %u = %g: silent or not finite\n", key, settings[i - 1].id, settings[i - 1].value);
        }
        CHECK(ok);
    }
    CHECK(Finite(r.stereoL) && Finite(r.stereoR));
    CHECK(Peak(r.stereoL) > 0.01f && Peak(r.stereoR) > 0.01f);
    return chain;
}

void TestSandman() {
    const Setting settings[] = {
        {0, -18.0f}, {0, 6.0f}, {1, 12.0f}, {1, 48.0f}, {2, -80.0f}, {2, -20.0f},
        {3, 0.0f}, {3, 18.0f}, {4, -15.0f}, {4, 15.0f}, {5, 0.0f}, {5, 2.0f}, {5, 1.0f},
    };
    delete CheckChain("sandman", settings, sizeof(settings) / sizeof(settings[0]));

    // The gate is keyed from the clean input, which the chain passes down to
    // it: without the key it watches the distorted signal and gates
    // differently. Quiet notes against a high threshold show it.
    ChainEffect* chain = MakeChain("sandman");
    if (!chain) return;
    chain->Init(kSampleRate);
    chain->FindParameterById(2)->SetValue(-30.0f);  // Gate threshold
    chain->Update();
    chain->OnSelected();
    const std::vector<float> in = TestSignal(48000, 3);
    std::vector<float> keyed(in.size()), unkeyed(in.size());
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) {
        chain->SetKeyInput(in.data() + pos, kBlock);
        chain->Process(in.data() + pos, keyed.data() + pos, kBlock);
    }
    delete chain;
    chain = MakeChain("sandman");
    chain->Init(kSampleRate);
    chain->FindParameterById(2)->SetValue(-30.0f);
    chain->Update();
    chain->OnSelected();
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) {
        chain->SetKeyInput(nullptr, 0);
        chain->Process(in.data() + pos, unkeyed.data() + pos, kBlock);
    }
    delete chain;
    float d = MaxDiff(keyed, unkeyed);
    std::printf("  sandman: keyed and unkeyed gate differ by %.2g\n", d);
    CHECK(d > 0.01f);
}

void TestFly() {
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 400.0f}, {1, 1600.0f}, {2, 300.0f}, {2, 2200.0f},
        {7, 0.0f}, {7, 18.0f}, {8, 0.4f}, {8, 0.9f},
        {3, 0.0f}, {3, 0.8f}, {4, 0.0f}, {4, 0.65f},
        {5, 300.0f}, {5, 1500.0f},       // Tempo mode: the beat
        {255, 2.5f},                      // Tap tempo, 150 BPM
        {6, 0.0f}, {5, 400.0f}, {5, 2000.0f},  // Time mode: 3/16 of the time
        {255, 1.5f},                      // Tap in time mode
        {6, 1.0f}, {5, 10.0f},
    };
    ChainEffect* chain = CheckChain("fly", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;

    // Sens sets the level the wah hears, and the makeup after it undoes all
    // but 3 dB of that
    Effect* trim = chain->GetNode(1);
    Effect* lift = chain->GetNode(3);
    CHECK(trim && std::strcmp(trim->GetTypeKey(), "tone_stack") == 0);
    CHECK(lift && std::strcmp(lift->GetTypeKey(), "compressor") == 0);
    for (float sens : {0.0f, 6.0f, 18.0f}) {
        chain->FindParameterById(7)->SetValue(sens);
        chain->Update();
        CHECK(std::fabs(trim->FindParameterById(4)->GetValue() - (sens - 24.0f)) < 1e-3f);
        CHECK(std::fabs(lift->FindParameterById(4)->GetValue() - (21.0f - sens)) < 1e-3f);
    }
    delete chain;
}

void TestParallelDelay() {
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 0.0f}, {1, 0.95f}, {3, 0.0f}, {3, 1.0f}, {4, 0.0f}, {4, 0.95f},
        {0, 0.5f}, {3, 0.5f}, {1, 0.6f}, {4, 0.4f},
        // Time mode: Time x note, every note on delay 1, a few on delay 2
        {2, 0.0f}, {2, 1.0f}, {2, 2.0f}, {2, 4.0f}, {2, 5.0f}, {2, 6.0f}, {2, 7.0f},
        {5, 0.0f}, {5, 7.0f}, {6, 250.0f}, {6, 1300.0f}, {7, 2000.0f}, {7, 700.0f},
        {255, 2.0f},                      // Tap in time mode: no effect on the times
        // Tempo mode on delay 1 only, then both
        {8, 1.0f}, {2, 2.0f}, {6, 600.0f}, {255, 2.5f}, {9, 1.0f}, {5, 1.0f}, {255, 1.25f},
        {8, 0.0f}, {9, 0.0f},             // Back to time mode
    };
    delete CheckChain("parallel_delay", settings, sizeof(settings) / sizeof(settings[0]));
}

TempoEffect* Delay(Effect* streets, size_t which) {
    // series[parallel[series[parallel[mod_delay], split], series[parallel[delay], split]], slapback]
    Effect* node = streets->GetChild(0);
    if (node) node = node->GetChild(which);
    if (node) node = node->GetChild(0);
    return node ? static_cast<TempoEffect*>(node->GetChild(0)) : nullptr;
}

// Spread puts echo 1 in the right output and echo 2 in the left, and leaves
// the guitar in both
void TestStreetsSpread(ChainEffect* chain) {
    const float defaults[][2] = {{0, 0.85f}, {3, 0.3f}, {10, 0.0f}, {1, 0.0f}, {4, 0.0f}, {5, 0.0f}, {2, 2.0f}, {7, 1.125f}, {8, 1.0f}, {9, 128.0f}};
    for (const auto& d : defaults) chain->FindParameterById(static_cast<uint8_t>(d[0]))->SetValue(d[1]);
    const size_t echo1 = 16875, echo2 = 25312;  // 3/4 and 1.125 of a beat at 128 BPM
    for (const float spread : {0.0f, 0.5f, 1.0f}) {
        chain->FindParameterById(11)->SetValue(spread);
        chain->Update();
        std::vector<float> in(kBlock * 4000, 0.0f), left(in.size()), right(in.size());
        // Silence first, longer than the delay lines, so nothing is left from before
        const size_t start = kBlock * 3000;
        for (size_t i = 0; i < 480; i++) in[start + i] = 0.5f;
        for (size_t pos = 0; pos < in.size(); pos += kBlock) {
            chain->ProcessStereo(&in[pos], &in[pos], &left[pos], &right[pos], kBlock);
        }
        const auto near = [](float a, float b) { return std::fabs(a - b) < 0.002f; };
        CHECK(near(left[start + 240], 0.5f) && near(right[start + 240], 0.5f));
        CHECK(near(right[start + echo1 + 240], 0.5f * 0.85f));
        CHECK(near(left[start + echo1 + 240], 0.5f * 0.85f * (1.0f - spread)));
        CHECK(near(left[start + echo2 + 240], 0.5f * 0.3f));
        CHECK(near(right[start + echo2 + 240], 0.5f * 0.3f * (1.0f - spread)));
    }
}

void TestStreets() {
    // Streets changed by design: Delay 2 is a ratio of the beat, so it
    // moves with tap tempo; K5 picks Delay 1's note in tempo mode; Delay 1
    // plays Time alone in time mode.
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 0.0f}, {1, 0.95f}, {3, 0.0f}, {3, 1.0f},
        {4, 0.0f}, {4, 0.95f}, {5, 0.0f}, {5, 0.75f}, {0, 0.5f}, {1, 0.5f},
        {2, 0.0f}, {2, 7.0f}, {7, 0.5f}, {7, 2.0f}, {10, 0.0f}, {10, 1.0f},
        {11, 0.0f}, {11, 1.0f}, {255, 2.5f}, {8, 0.0f}, {6, 250.0f}, {6, 2000.0f},
    };
    ChainEffect* chain = CheckChain("streets", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;
    TestStreetsSpread(chain);

    // Tempo mode at 125.5 BPM, 3/16, Delay 2 at 510 ms of the beat
    chain->FindParameterById(8)->SetValue(1.0f);
    chain->FindParameterById(9)->SetValue(125.5f);
    chain->FindParameterById(2)->SetValue(2.0f);
    chain->FindParameterById(7)->SetValue(0.510f / (60.0f / 125.5f));
    chain->Update();
    TempoEffect* d1 = Delay(chain, 0);
    TempoEffect* d2 = Delay(chain, 1);
    CHECK(d1 && d2 && std::strcmp(d1->GetTypeKey(), "mod_delay") == 0 && std::strcmp(d2->GetTypeKey(), "delay") == 0);
    if (!d1 || !d2) return;
    CHECK(std::fabs(d2->GetDelayTime() - 0.510f) < 1e-5f);
    // Tap tempo moves both delays in step
    chain->SetTempo(2.0f);  // 120 BPM
    chain->Update();
    CHECK(std::fabs(chain->FindParameterById(9)->GetValue() - 120.0f) < 1e-4f);
    CHECK(std::fabs(d1->GetDelayTime() - 0.5f * 0.75f) < 1e-6f);
    CHECK(std::fabs(d2->GetDelayTime() - 0.5f * 0.510f / (60.0f / 125.5f)) < 1e-5f);
    // The Time row shows and edits the tempo in tempo mode
    char text[16];
    chain->FindParameterById(6)->GetValueAsString(text, sizeof(text));
    CHECK(std::strcmp(text, "120.0") == 0);
    // K5 picks Delay 1's note in tempo mode
    chain->FindParameterById(2)->SetValue(3.0f);
    chain->Update();
    CHECK(std::fabs(d1->GetDelayTime() - 0.5f) < 1e-6f);
    // Time mode: Delay 1 is Time alone; Delay 2 still follows the tempo
    chain->FindParameterById(8)->SetValue(0.0f);
    chain->FindParameterById(6)->SetValue(700.0f);
    chain->Update();
    CHECK(std::fabs(d1->GetDelayTime() - 0.7f) < 1e-6f);
    chain->FindParameterById(2)->SetValue(7.0f);
    chain->Update();
    CHECK(std::fabs(d1->GetDelayTime() - 0.7f) < 1e-6f);
    CHECK(std::fabs(d2->GetDelayTime() - 0.5f * 0.510f / (60.0f / 125.5f)) < 1e-5f);
    // Tempo mode at 30 BPM with a half note asks for 4 s and gets the 2 s
    // the delay lines hold
    chain->FindParameterById(8)->SetValue(1.0f);
    chain->SetTempo(0.5f);
    chain->Update();
    CHECK(std::fabs(d1->GetDelayTime() - TempoEffect::kMaxDelaySeconds) < 1e-6f);
    delete chain;
}

std::vector<float> RunStereo(Effect* e, const std::vector<float>& in);

void TestMysterious() {
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 8.0f}, {1, 32.0f}, {2, 0.0f}, {2, 12.0f},
        {3, 300.0f}, {3, 1700.0f}, {4, 0.0f}, {4, 0.65f}, {5, 0.0f}, {5, 0.75f},
        {6, 80.0f}, {6, 460.0f}, {7, 0.0f}, {7, 1.0f}, {8, 0.05f}, {8, 0.8f},
        {9, 0.0f}, {9, 1.0f}, {10, -80.0f}, {10, -40.0f},
        {255, 2.0f},                      // Tap tempo: Time has no tempo mode
        {5, 0.34f}, {4, 0.22f},
    };
    ChainEffect* chain = CheckChain("mysterious", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;

    // Echo and Space reach the reverb
    Effect* reverb = chain->GetNode(12);
    CHECK(reverb && std::strcmp(reverb->GetTypeKey(), "reverb") == 0);
    if (!reverb) return;
    chain->FindParameterById(4)->SetValue(0.5f);   // Echo
    chain->FindParameterById(5)->SetValue(0.5f);   // Space
    chain->Update();
    CHECK(std::fabs(reverb->FindParameterById(0)->GetValue() - (0.08f + 0.5f * 0.24f)) < 1e-6f);
    CHECK(std::fabs(reverb->FindParameterById(1)->GetValue() - (0.70f + 0.5f * 0.22f)) < 1e-6f);
    CHECK(std::fabs(reverb->FindParameterById(2)->GetValue() - (3400.0f - 0.5f * 1500.0f)) < 1e-3f);

    // At rest the wah sits open and picks out hiss: the gate, which listens to
    // the clean input, silences it, and opens for a note
    Effect* gate = chain->GetNode(8);
    CHECK(gate && std::strcmp(gate->GetTypeKey(), "noise_gate") == 0);
    chain->FindParameterById(4)->SetValue(0.0f);   // No echo to outlast it
    chain->Update();
    RunStereo(chain, std::vector<float>(48000 * 8, 0.0f));  // The reverb's tail from the checks above
    for (float amplitude : {0.0005f, 0.1f}) {
        std::vector<float> in(48000), l(48000), r(48000);
        for (size_t i = 0; i < in.size(); i++) in[i] = amplitude * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / kSampleRate);
        for (size_t i = 0; i < in.size(); i += kBlock) {
            chain->SetKeyInput(&in[i], kBlock);
            chain->ProcessStereo(&in[i], &in[i], &l[i], &r[i], kBlock);
        }
        float peak = 0.0f;
        for (size_t i = in.size() / 2; i < in.size(); i++) peak = std::max(peak, std::fabs(l[i]));
        std::printf("  mysterious, input %g: peak %g\n", static_cast<double>(amplitude), static_cast<double>(peak));
        CHECK(amplitude < 0.01f ? peak < 1e-4f : peak > 0.02f);
    }
    delete chain;
}

// Built in from December 2026. Each control at both ends, in both paths.
void TestExciterAndWetDryWet() {
    const Setting exciter[] = {{0, 0.0f}, {0, 1.0f}, {1, 12.0f}, {1, 48.0f}, {2, 700.0f}, {2, 6000.0f}, {3, 0.0f}, {3, 1.0f}};
    delete CheckChain("exciter", exciter, sizeof(exciter) / sizeof(exciter[0]));
    const Setting wet[] = {{0, 0.0f}, {0, 1.0f}, {1, 0.0f}, {1, 25.0f}, {2, 0.0f}, {2, 24.0f},
                           {3, 0.0f}, {3, 0.95f}, {4, 0.0f}, {4, 1.0f}, {5, 0.0f}, {5, 1.0f}};
    delete CheckChain("wet_dry_wet", wet, sizeof(wet) / sizeof(wet[0]));
}

// Built in from December 2026. Each control at both ends; then Swirl moves the
// chorus's mix and depth together, and at 0 leaves none.
void TestWaterfall() {
    const Setting settings[] = {{0, -18.0f}, {0, 6.0f}, {1, 0.0f}, {1, 1.0f}, {2, 0.05f}, {2, 3.0f},
                                {3, 40.0f}, {3, 400.0f}, {4, 0.0f}, {4, 0.6f}, {5, 0.0f}, {5, 0.5f}};
    ChainEffect* chain = CheckChain("waterfall", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;
    Effect* chorus = nullptr;
    for (size_t i = 0; i < 16 && !chorus; i++) {
        Effect* e = chain->GetNode(static_cast<uint8_t>(i));
        if (e && std::strcmp(e->GetTypeKey(), "chorus") == 0) chorus = e;
    }
    CHECK(chorus != nullptr);
    for (float swirl : {0.0f, 0.55f, 1.0f}) {
        if (!chorus) break;
        chain->FindParameterById(1)->SetValue(swirl);
        chain->Update();
        CHECK(std::fabs(chorus->FindParameterById(0)->GetValue() - 0.42f * swirl) < 1e-5f);
        CHECK(std::fabs(chorus->FindParameterById(1)->GetValue() - 0.6f * swirl) < 1e-5f);
    }
    delete chain;
}

// Tap tempo sets both tremolos: sixteenths, and a third of that
void TestHowSoon() {
    const Setting settings[] = {{0, 0.0f}, {0, 15.0f}, {1, 0.0f}, {1, 1.0f}, {2, 0.0f}, {2, 1.0f}, {3, 0.0f}, {3, 1.0f},
                                {4, 0.0f}, {4, 0.5f}, {5, 0.0f}, {5, 2.0f}, {6, 40.0f}, {6, 150.0f}, {255, 2.0f}};
    ChainEffect* chain = CheckChain("how_soon", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;
    Effect* fast = chain->GetNode(4);
    Effect* slow = chain->GetNode(5);
    CHECK(fast && slow && std::strcmp(fast->GetTypeKey(), "tremolo") == 0 && std::strcmp(slow->GetTypeKey(), "tremolo") == 0);
    if (fast && slow) {
        const float taps[][2] = {{60.0f, 60.0f}, {95.0f, 95.0f}, {150.0f, 150.0f}, {200.0f, 150.0f}};  // Past 150, the fast one's limit
        for (const auto& t : taps) {
            chain->SetTempo(t[0] / 60.0f);
            chain->Update();
            CHECK(std::fabs(fast->FindParameterById(1)->GetValue() - t[1] / 15.0f) < 1e-3f);
            CHECK(std::fabs(slow->FindParameterById(1)->GetValue() - t[1] / 45.0f) < 1e-3f);
        }
    }
    // It has a tempo but no delay, so the chain itself clicks and drives the
    // tempo LED, at its tempo control; with the metronome off, only the LED.
    // A new one, as the last still has a reverb's tail
    delete chain;
    chain = MakeChain("how_soon");
    chain->Init(kSampleRate);
    chain->OnSelected();
    CHECK(chain->MakesClick());
    const std::vector<float> silence(kBlock, 0.0f);
    std::vector<float> l(kBlock), r(kBlock);
    for (bool stereo : {true, false}) {
        for (bool on : {false, true}) {
            chain->SetTempo(2.0f);  // 120 BPM
            chain->Update();
            chain->SetMetronomeEnabled(on);
            chain->SetMetronomeLevel(0.7f);
            int beats = 0;
            float last = chain->GetTempoPulseBrightness(), peak = 0.0f;
            for (size_t n = 0; n < 4 * 48000; n += kBlock) {
                if (stereo) chain->ProcessStereo(silence.data(), silence.data(), l.data(), r.data(), kBlock);
                else chain->Process(silence.data(), l.data(), kBlock);
                if (stereo) CHECK(!on || std::fabs(l[0] - r[0]) < 1e-3f);
                for (float v : l) peak = std::fmax(peak, std::fabs(v));
                const float pulse = chain->GetTempoPulseBrightness();
                if (pulse > last + 0.5f) beats++;
                last = pulse;
            }
            CHECK(beats >= 7 && beats <= 9);
            CHECK(on ? peak > 0.05f : peak < 1e-4f);
        }
    }
    // The delays still make it in a chain that has one; one without a tempo
    // has no click
    for (const char* key : {"streets", "ducked", "sandman"}) {
        ChainEffect* other = MakeChain(key);
        CHECK(other != nullptr);
        if (!other) continue;
        other->Init(kSampleRate);
        CHECK(other->MakesClick() == (std::strcmp(key, "sandman") != 0));
        delete other;
    }
    delete chain;
}

// Follow: Self compresses by its own input whatever the key holds; Guitar by
// the key, so a steady sound ducks under the playing and comes back after it
void TestCompressorFollow() {
    const size_t half = 48000;
    std::vector<float> in(half * 2), loudFirst(half * 2);
    for (size_t i = 0; i < in.size(); i++) {
        in[i] = 0.05f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / kSampleRate);
        loudFirst[i] = i < half ? 0.5f * std::sin(2.0f * 3.14159265f * 200.0f * static_cast<float>(i) / kSampleRate) : 0.0f;
    }
    for (bool stereo : {false, true}) {
        auto run = [&](float follow, bool withKey) {
            CompressorEffect comp;
            comp.Init(kSampleRate);
            comp.FindParameterById(0)->SetValue(-35.0f);
            comp.FindParameterById(1)->SetValue(8.0f);
            comp.FindParameterById(4)->SetValue(0.0f);
            comp.FindParameterById(6)->SetValue(follow);
            comp.Update();
            std::vector<float> l(in.size()), r(in.size());
            for (size_t p = 0; p < in.size(); p += kBlock) {
                if (withKey) comp.SetKeyInput(&loudFirst[p], kBlock);
                if (stereo) comp.ProcessStereo(&in[p], &in[p], &l[p], &r[p], kBlock);
                else comp.Process(&in[p], &l[p], kBlock);
            }
            if (stereo) CHECK(l == r);
            return l;
        };
        auto peak = [](const std::vector<float>& v, size_t from) {
            float p = 0.0f;
            for (size_t i = from; i < from + 4800; i++) p = std::max(p, std::fabs(v[i]));
            return p;
        };
        const std::vector<float> self = run(0.0f, false);
        CHECK(run(0.0f, true) == self);
        CHECK(run(1.0f, false) == self);  // No key: its own input
        const std::vector<float> ducked = run(1.0f, true);
        CHECK(peak(ducked, half - 4800) < 0.05f * 0.2f);
        CHECK(peak(ducked, in.size() - 4800) > 0.05f * 0.98f);
    }
}

// The guitar passes untouched beside an echo and a reverb, which go through a
// compressor that follows the guitar; K3 turns its threshold down
void TestDucked() {
    const Setting settings[] = {{0, 0.0f}, {0, 1.0f}, {1, 0.0f}, {1, 1.0f}, {2, 0.0f}, {2, 1.0f}, {3, 0.0f}, {3, 0.9f},
                                {4, 0.0f}, {4, 7.0f}, {5, 50.0f}, {5, 1000.0f}, {9, 60.0f}, {9, 180.0f}, {255, 2.0f}};
    ChainEffect* chain = CheckChain("ducked", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;
    Effect* duck = nullptr;
    for (size_t i = 0; i < 16 && !duck; i++) {
        Effect* node = chain->GetNode(i);
        if (node && std::strcmp(node->GetTypeKey(), "compressor") == 0) duck = node;
    }
    CHECK(duck != nullptr);
    if (duck) {
        CHECK(duck->FindParameterById(6)->GetValue() == 1.0f);  // Follow: Guitar
        chain->FindParameterById(2)->SetValue(1.0f);
        chain->Update();
        CHECK(std::fabs(duck->FindParameterById(0)->GetValue() + 50.0f) < 1e-3f);
    }
    delete chain;
}

std::vector<float> RunStereo(Effect* e, const std::vector<float>& in);  // Below

// The first node of a type in a chain
Effect* FindNode(ChainEffect* chain, const char* type) {
    for (size_t i = 0; i < 16; i++) {
        Effect* node = chain->GetNode(i);
        if (node && std::strcmp(node->GetTypeKey(), type) == 0) return node;
    }
    return nullptr;
}

// Voice 1 above the guitar and voice 2 below, each from a list of 13
// intervals out of the harmoniser's 25; voice 2 is off until its level is up
void TestSlideHarmony() {
    const Setting settings[] = {{0, 0.0f}, {0, 1.0f}, {1, 0.0f}, {1, 12.0f}, {6, 1.0f}, {2, 0.0f}, {2, 12.0f}, {3, 0.0f}, {3, 0.7f},
                                {4, 0.0f}, {4, 0.9f}, {5, 0.0f}, {5, 0.6f}, {7, 0.0f}, {7, 7.0f}, {10, 60.0f}, {10, 180.0f}, {255, 2.0f}};
    ChainEffect* chain = CheckChain("slide_harmony", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;
    delete chain;
    chain = MakeChain("slide_harmony");
    chain->Init(kSampleRate);
    Effect* voices = FindNode(chain, "harmoniser");
    CHECK(voices != nullptr);
    if (voices) {
        CHECK(voices->FindParameterById(1)->GetValue() == 15.0f);  // +Min3
        CHECK(voices->FindParameterById(4)->GetValue() == 0.0f);   // Voice 2 off
        for (int i : {0, 7, 12}) {
            chain->FindParameterById(1)->SetValue(static_cast<float>(i));
            chain->FindParameterById(2)->SetValue(static_cast<float>(i));
            chain->Update();
            CHECK(voices->FindParameterById(1)->GetValue() == static_cast<float>(12 + i));
            CHECK(voices->FindParameterById(3)->GetValue() == static_cast<float>(i));
        }
    }
    delete chain;
}

// The gate listens to the clean guitar, so hiss alone stays silent however
// high the fuzz, and the level hardly follows the picking
void TestSynthLead() {
    const Setting settings[] = {{0, 12.0f}, {0, 48.0f}, {1, 300.0f}, {1, 6000.0f}, {2, 0.5f}, {2, 4.0f}, {3, 0.0f}, {3, 25.0f},
                                {4, 0.0f}, {4, 0.6f}, {5, 0.0f}, {5, 0.6f}, {6, -24.0f}, {6, -4.0f}, {7, -70.0f}, {7, -20.0f},
                                {8, 0.0f}, {8, 7.0f}, {11, 60.0f}, {11, 180.0f}, {255, 2.0f}};
    ChainEffect* chain = CheckChain("synth_lead", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;
    delete chain;
    float level[3] = {};
    const float in[] = {0.0005f, 0.05f, 0.5f};
    for (int n = 0; n < 3; n++) {
        chain = MakeChain("synth_lead");
        chain->Init(kSampleRate);
        chain->OnSelected();
        chain->FindParameterById(4)->SetValue(0.0f);
        chain->FindParameterById(5)->SetValue(0.0f);
        chain->Update();
        std::vector<float> x(48000);
        for (size_t i = 0; i < x.size(); i++) {
            x[i] = in[n] * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / kSampleRate);
        }
        const std::vector<float> out = RunStereo(chain, x);
        level[n] = Peak(std::vector<float>(out.begin() + 24000, out.end()));
        delete chain;
    }
    CHECK(level[0] < 1e-3f);
    CHECK(level[1] > 0.05f);
    CHECK(level[2] < level[1] * 1.12f && level[1] < level[2] * 1.12f);  // Within 1 dB, for 20 dB in
}

void TestRecords() {
    CHECK(FactoryChains().size() == 12);  // The twelve standard chains of the built-in configuration
    for (const Record& r : FactoryChains()) {
        chain::Spec spec;
        chain::Error e = chain::Decode(r.data, r.size, spec);
        if (e != chain::Error::None) std::printf("  %s: %s\n", r.key, chain::ErrorName(e));
        CHECK(e == chain::Error::None);
        CHECK(std::strcmp(spec.key, r.key) == 0);
        std::vector<uint8_t> again(r.size + 16);
        CHECK(chain::Encode(spec, again.data(), again.size()) == r.size);
        CHECK(std::memcmp(again.data(), r.data, r.size) == 0);
        CHECK(r.size <= 4096);  // One flash sector

        // For the app: GET_CHAIN returns the record, and every description
        // record fits its length byte and a message
        ChainEffect* chain = MakeChain(r.key);
        if (!chain) continue;
        chain->Init(kSampleRate);
        CHECK(describe::IsChain(chain));
        uint8_t buf[link::kMaxPayload];
        std::vector<uint8_t> joined;
        uint16_t start = 0;
        while (start < r.size) {
            size_t n = describe::WriteChain(chain, 0, start, buf, sizeof(buf));
            uint16_t count = static_cast<uint16_t>(buf[5] | (buf[6] << 8));
            if (n < 7 || count == 0) break;
            joined.insert(joined.end(), buf + 7, buf + n);
            start = static_cast<uint16_t>(start + count);
        }
        CHECK(joined.size() == r.size && std::memcmp(joined.data(), r.data, r.size) == 0);
        uint16_t total = 0;
        start = 0;
        do {
            size_t n = describe::WriteDescription(chain, 0, start, buf, sizeof(buf));
            if (n == 0) {
                std::printf("  %s: description record %u does not fit\n", r.key, start);
                CHECK(false);
                break;
            }
            total = static_cast<uint16_t>(buf[1] | (buf[2] << 8));
            start = static_cast<uint16_t>(start + buf[5]);
        } while (start < total);
        delete chain;
    }
}

// Leaving a chain with its delays and reverb ringing, as Perspective does
// (perspective.cpp): OnDeselected() and MarkAudioStale(), then 16 KB a pass
// from the foreground; selecting it again clears whatever is left first.
// Either way it plays nothing it held. Staying on the chain, as a sound
// change on the same chain does, keeps the tail.
constexpr size_t kPassBytes = 16 * 1024;  // Perspective::kStaleAudioBytesPerPass

std::vector<float> RunStereo(Effect* e, const std::vector<float>& in) {
    std::vector<float> outL(in.size(), 0.0f), outR(in.size(), 0.0f);
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) {
        e->SetKeyInput(in.data() + pos, kBlock);
        e->ProcessStereo(in.data() + pos, in.data() + pos, outL.data() + pos, outR.data() + pos, kBlock);
    }
    for (size_t i = 0; i < outL.size(); ++i) outL[i] = std::fmax(std::fabs(outL[i]), std::fabs(outR[i]));
    return outL;
}

void TestLeavingClears() {
    const char* keys[] = {"fly", "mysterious", "parallel_delay", "streets", "sandman", "exciter", "wet_dry_wet", "waterfall", "how_soon", "ducked",
                          "slide_harmony", "synth_lead"};
    const std::vector<float> in = TestSignal(48000, 4);
    const std::vector<float> silence(48000, 0.0f);
    for (const char* key : keys) {
        // Sandman and Exciter have no delay or reverb: nothing to keep
        const bool keepsNothing = std::strcmp(key, "sandman") == 0 || std::strcmp(key, "exciter") == 0;
        for (int mode = 0; mode < 3; ++mode) {  // Stay, cleared in passes, selected again mid-clear
            ChainEffect* chain = MakeChain(key);
            CHECK(chain != nullptr);
            if (!chain) continue;
            chain->Init(kSampleRate);
            CHECK(chain->IsValid());  // An invalid one passes audio through
            chain->OnSelected();
            chain->Update();
            RunStereo(chain, in);
            size_t total = 0, passes = 0, inSwitch = 0;
            std::vector<Effect*> kept;  // The effects that kept audio
            if (mode > 0) {
                chain->OnDeselected();
                chain->MarkAudioStale();
                total = chain->StaleAudioBytes();
                std::vector<Effect*> stack{chain};
                while (!stack.empty()) {
                    Effect* e = stack.back();
                    stack.pop_back();
                    if (e->GetChildCount() == 0 && e->StaleAudioBytes() > 0) kept.push_back(e);
                    for (size_t c = 0; c < e->GetChildCount(); ++c) stack.push_back(e->GetChild(c));
                }
                size_t limit = mode == 1 ? SIZE_MAX : 1;
                while (chain->StaleAudioBytes() > 0 && passes < limit && passes < 100000) {
                    chain->ClearStaleAudio(kPassBytes);
                    ++passes;
                }
                inSwitch = chain->ClearStaleAudio(SIZE_MAX);
                chain->OnSelected();
                chain->Update();
            } else {
                CHECK(chain->StaleAudioBytes() == 0 && chain->ClearStaleAudio(SIZE_MAX) == 0);
            }
            // Each effect that kept audio plays exact silence, before anything
            // else reaches it
            for (Effect* leaf : kept) {
                float stale = Peak(RunStereo(leaf, std::vector<float>(48000, 0.0f)));
                if (stale != 0.0f) std::printf("  %s: %s plays %g\n", key, leaf->GetTypeKey(), stale);
                CHECK(stale == 0.0f);
            }
            const std::vector<float> after = RunStereo(chain, silence);
            const float tail = Peak(after);
            if (mode == 0) {
                std::printf("  %s: stays, tail %.3g\n", key, tail);
                if (!keepsNothing) CHECK(tail > 0.01f);
            } else {
                std::printf("  %s: %s, %zu KB, %zu passes, %zu KB in the switch, then %.3g\n", key,
                            mode == 1 ? "cleared" : "selected again mid-clear", total / 1024, passes,
                            inSwitch / 1024, tail);
                CHECK(chain->StaleAudioBytes() == 0);
                if (mode == 1) CHECK(inSwitch == 0 && passes == (total + kPassBytes - 1) / kPassBytes);
                if (mode == 2 && total > kPassBytes) CHECK(inSwitch == total - kPassBytes);
                if (keepsNothing) {
                    CHECK(total == 0);  // Nothing kept, nothing cleared
                } else {
                    CHECK(total > 0 && !kept.empty());
                }
                // What is left is filter state ringing out for a few
                // milliseconds (the auto-wah's in fly and mysterious, which
                // fly's delay then echoes), which clearing does not touch:
                // no more than that. Without it, silence (parallel_delay,
                // streets). The drive and the filter start clean, or
                // synth_lead would click. Sandman's tone stack does not.
                if (std::strcmp(key, "sandman") != 0) CHECK(tail < 0.03f);
            }
            delete chain;
        }
    }
}

} // namespace

int main() {
    TestRecords();
    TestSandman();
    TestFly();
    TestExciterAndWetDryWet();
    TestWaterfall();
    TestHowSoon();
    TestCompressorFollow();
    TestDucked();
    TestSlideHarmony();
    TestSynthLead();
    TestMysterious();
    TestParallelDelay();
    TestStreets();
    TestLeavingClears();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
