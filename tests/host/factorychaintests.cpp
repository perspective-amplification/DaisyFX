// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the factory chains (chains/*.json, as the built-in
// configuration effects/defaultconfiguration.h carries them):
// every record decodes and encodes back to the same bytes and fits the
// protocol; every chain builds from the real primitives and makes sound
// across its controls' ranges; and the behaviour the chains added or changed
// (Sandman's keyed gate, Mysterious's reverb, Streets's tempo and preset
// conversion). Until phase 6 merged, these also compared each chain sample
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
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs <includes> tests\host\factorychaintests.cpp effects\slapbackdelayeffect.cpp effects\driveeffect.cpp effects\compressoreffect.cpp effects\twelvestringeffect.cpp effects\flangereffect.cpp effects\reverbeffect.cpp effects\autowaheffect.cpp effects\tonestackeffect.cpp effects\noisegateeffect.cpp effects\autowahv2effect.cpp effects\delayeffect.cpp effects\tempoeffect.cpp core\chain\chain.cpp core\config\config.cpp effects\blockeffect.cpp effects\chaineffect.cpp effects\chainmigrations.cpp effects\effect.cpp effects\compoundeffect.cpp core\describe\description.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp preset.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp daisysp.lib /Fe:factorychaintests.exe && factorychaintests.exe

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/chain/chain.h"
#include "core/describe/description.h"
#include "core/link/protocol.h"
#include "effects/chaineffect.h"
#include "effects/autowahv2effect.h"
#include "effects/compressoreffect.h"
#include "effects/flangereffect.h"
#include "effects/reverbeffect.h"
#include "effects/twelvestringeffect.h"
#include "effects/delayeffect.h"
#include "effects/driveeffect.h"
#include "effects/noisegateeffect.h"
#include "effects/tonestackeffect.h"
#include "effects/slapbackdelayeffect.h"
#include "preset.h"
#include "core/config/config.h"
#include "effects/defaultconfiguration.h"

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

// The primitives these tests can build without DaisySP
Effect* CreateHostPrimitive(const char* key) {
    if (std::strcmp(key, "drive") == 0) return new DriveEffect();
    if (std::strcmp(key, "tone_stack") == 0) return new ToneStackEffect();
    if (std::strcmp(key, "noise_gate") == 0) return new NoiseGateEffect();
    if (std::strcmp(key, "autowah_v2") == 0) return new AutowahV2Effect();
    if (std::strcmp(key, "delay") == 0) return new DelayEffect();
    if (std::strcmp(key, "compressor") == 0) return new CompressorEffect();
    if (std::strcmp(key, "twelve_string") == 0) return new TwelveStringEffect();
    if (std::strcmp(key, "flanger") == 0) return new FlangerEffect();
    if (std::strcmp(key, "reverb") == 0) return new ReverbEffect();
    if (std::strcmp(key, "slapback") == 0) return new SlapbackDelayEffect();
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
        {0, 0.0f}, {0, 1.0f}, {1, 250.0f}, {1, 1600.0f}, {2, 300.0f}, {2, 2200.0f},
        {3, 0.0f}, {3, 0.8f}, {4, 0.0f}, {4, 0.65f},
        {5, 300.0f}, {5, 1500.0f},       // Tempo mode: the beat
        {255, 2.5f},                      // Tap tempo, 150 BPM
        {6, 0.0f}, {5, 400.0f}, {5, 2000.0f},  // Time mode: 3/16 of the time
        {255, 1.5f},                      // Tap in time mode
        {6, 1.0f}, {5, 10.0f},
    };
    delete CheckChain("fly", settings, sizeof(settings) / sizeof(settings[0]));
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
    // series[parallel[d1, d2], slapback]: nodes 2 and 3
    Effect* split = streets->GetChild(0);
    return split ? static_cast<TempoEffect*>(split->GetChild(which)) : nullptr;
}

// A preset as the C++ Streets saved it: IDs 0-8, Time as the beat in ms,
// Perc as Delay 2's time in ms
PresetData OldStreetsPreset(bool tempoMode, float beatMs, float note, float percMs) {
    PresetData p{};
    p.occupied = true;
    std::snprintf(p.effectKey, sizeof(p.effectKey), "streets");
    p.schemaVersion = 1;
    std::snprintf(p.name, sizeof(p.name), "Old");
    const float values[9] = {0.6f, 0.4f, note, 0.45f, 0.3f, 0.3f, beatMs, percMs, tempoMode ? 1.0f : 0.0f};
    for (uint8_t id = 0; id < 9; id++) p.params[p.paramCount++] = {0, id, values[id]};
    return p;
}

void TestStreets() {
    // Streets changed by design: Delay 2 is a ratio of the beat, so it moves
    // with tap tempo; K5 picks Delay 1's note in tempo mode; Delay 1 plays
    // Time alone in time mode. Older presets are converted to the delay
    // times the C++ Streets played: in tempo mode Delay 1 at 3/16 of the
    // beat (K5 was ignored) and Delay 2 at Perc ms; in time mode Delay 1 at
    // Time x K5's note.
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 0.0f}, {1, 0.95f}, {3, 0.0f}, {3, 1.0f},
        {4, 0.0f}, {4, 0.95f}, {5, 0.0f}, {5, 0.75f}, {0, 0.5f}, {1, 0.5f},
        {2, 0.0f}, {2, 7.0f}, {7, 0.5f}, {7, 2.0f}, {255, 2.5f}, {8, 0.0f}, {6, 250.0f}, {6, 2000.0f},
    };
    ChainEffect* chain = CheckChain("streets", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;

    struct Expected {
        PresetData preset;
        float delay1, delay2;  // Seconds, as the C++ Streets played them
    };
    const Expected presets[] = {
        {OldStreetsPreset(true, 400.0f, 5.0f, 430.0f), 0.400f * 0.75f, 0.430f},
        {OldStreetsPreset(false, 600.0f, 4.0f, 700.0f), 0.600f * 1.25f, 0.700f},  // 5/16
        {OldStreetsPreset(true, 1200.0f, 0.0f, 1000.0f), 1.200f * 0.75f, 1.000f},
    };
    for (const Expected& e : presets) {
        ApplyPresetValues(e.preset, chain);
        chain->Update();
        const float want[2] = {e.delay1, e.delay2};
        for (size_t d = 0; d < 2; d++) {
            float got = Delay(chain, d)->GetDelayTime();
            if (std::fabs(got - want[d]) >= 1e-5f) std::printf("  streets preset delay %zu: %g s, want %g s\n", d + 1, got, want[d]);
            CHECK(std::fabs(got - want[d]) < 1e-5f);
        }
    }
    // Converted: Tempo from the beat, Perc as the ratio
    CHECK(std::fabs(chain->FindParameterById(9)->GetValue() - 50.0f) < 1e-4f);
    CHECK(std::fabs(chain->FindParameterById(7)->GetValue() - 1000.0f / 1200.0f) < 1e-6f);

    // A preset the chain saves has Tempo, and is not converted again
    PresetBank bank;
    uint8_t ids[16];
    float values[16];
    size_t n = 0;
    for (size_t i = 0; i < chain->GetParameterCount(); i++) {
        EffectParameter* p = chain->GetParameter(i);
        if (p->IsInternal()) continue;
        ids[n] = p->GetId();
        values[n++] = p->GetValue();
    }
    bank.Save(0, "streets", 1, "New", ids, values, n);
    CHECK(PresetHasValue(bank.Get(0), 0, 9));
    chain->FindParameterById(7)->SetValue(1.5f);
    ApplyPresetValues(bank.Get(0), chain);
    CHECK(std::fabs(chain->FindParameterById(7)->GetValue() - 1000.0f / 1200.0f) < 1e-6f);

    // New behaviour. Defaults: tempo mode at 125.5 BPM.
    ApplyPresetValues(OldStreetsPreset(true, 60000.0f / 125.5f, 2.0f, 510.0f), chain);
    chain->Update();
    TempoEffect* d1 = Delay(chain, 0);
    TempoEffect* d2 = Delay(chain, 1);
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

void TestMysterious() {
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 300.0f}, {1, 2600.0f}, {2, 0.0f}, {2, 1.0f},
        {3, 0.05f}, {3, 0.8f}, {4, 0.0f}, {4, 0.65f}, {5, 0.0f}, {5, 0.75f},
        {6, 80.0f}, {6, 450.0f}, {7, 0.0f}, {7, 3.0f},
        {255, 2.0f},                      // Tap tempo: Time has no tempo mode
        {5, 0.34f}, {4, 0.22f},
    };
    ChainEffect* chain = CheckChain("mysterious", settings, sizeof(settings) / sizeof(settings[0]));
    if (!chain) return;

    // Echo and Space reach the reverb
    Effect* reverb = chain->GetNode(6);
    CHECK(reverb && std::strcmp(reverb->GetTypeKey(), "reverb") == 0);
    if (!reverb) return;
    chain->FindParameterById(4)->SetValue(0.5f);   // Echo
    chain->FindParameterById(5)->SetValue(0.5f);   // Space
    chain->Update();
    CHECK(std::fabs(reverb->FindParameterById(0)->GetValue() - (0.08f + 0.5f * 0.24f)) < 1e-6f);
    CHECK(std::fabs(reverb->FindParameterById(1)->GetValue() - (0.70f + 0.5f * 0.22f)) < 1e-6f);
    CHECK(std::fabs(reverb->FindParameterById(2)->GetValue() - (3400.0f - 0.5f * 1500.0f)) < 1e-3f);
    delete chain;
}

void TestRecords() {
    CHECK(FactoryChains().size() == 5);  // Every chain in chains/ is in the built-in configuration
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

} // namespace

int main() {
    TestRecords();
    TestSandman();
    TestFly();
    TestMysterious();
    TestParallelDelay();
    TestStreets();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
