// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the factory chains (chains/*.json, effects/factorychains.h):
// every record decodes and encodes back to the same bytes, and each converted
// compound's chain matches the C++ compound it replaces (tests/host/legacy)
// sample for sample, with the same description and values for the control
// app.
//
// Build and run on a PC from the repository root, for example with MSVC.
// First DaisySP, once, into daisysp.lib (all of Source and DaisySP-LGPL\Source except
// Filters\ladder.cpp, which uses a GCC-only attribute), with /D_USE_MATH_DEFINES
// and /I for dependencies\DaisySP\Source, DaisySP\DaisySP-LGPL\Source and each
// folder in them:
//   cl /std:c++20 /EHsc /O2 /c /D_USE_MATH_DEFINES <includes> <sources> && lib /OUT:daisysp.lib *.obj
// Then, with the same includes:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs <includes> tests\host\equivalencetests.cpp tests\host\legacy\sandmaneffect.cpp tests\host\legacy\flyeffect.cpp tests\host\legacy\mysteriouseffect.cpp tests\host\legacy\paralleldelayeffect.cpp tests\host\legacy\streetseffect.cpp effects\slapbackdelayeffect.cpp effects\driveeffect.cpp effects\compressoreffect.cpp effects\twelvestringeffect.cpp effects\flangereffect.cpp effects\reverbeffect.cpp effects\autowaheffect.cpp effects\tonestackeffect.cpp effects\noisegateeffect.cpp effects\autowahv2effect.cpp effects\delayeffect.cpp effects\tempoeffect.cpp core\chain\chain.cpp effects\blockeffect.cpp effects\chaineffect.cpp effects\chainmigrations.cpp effects\effect.cpp effects\compoundeffect.cpp core\describe\description.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp preset.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp daisysp.lib /Fe:equivalencetests.exe && equivalencetests.exe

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
#include "effects/factorychains.h"
#include "effects/noisegateeffect.h"
#include "effects/tonestackeffect.h"
#include "effects/slapbackdelayeffect.h"
#include "preset.h"
#include "tests/host/legacy/flyeffect.h"
#include "tests/host/legacy/mysteriouseffect.h"
#include "tests/host/legacy/paralleldelayeffect.h"
#include "tests/host/legacy/streetseffect.h"
#include "tests/host/legacy/sandmaneffect.h"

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

const factory_chains::Record* FindRecord(const char* key) {
    for (const factory_chains::Record& r : factory_chains::kAll) {
        if (std::strcmp(r.key, key) == 0) return &r;
    }
    return nullptr;
}

ChainEffect* MakeChain(const char* key) {
    const factory_chains::Record* r = FindRecord(key);
    if (!r) return nullptr;
    chain::Spec spec;
    if (chain::Decode(r->data, r->size, spec) != chain::Error::None) return nullptr;
    ChainEffect* chain = new ChainEffect(spec, CreateHostPrimitive);
    chain->SetRecord(r->data, r->size);  // As CreateFactoryChain() does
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
// The old and new effects run one after the other, not interleaved: some
// primitives share a single DSP instance (the reverb, the twelve string's
// pitch shifter, the slapback's delay line). Half a second of silence after
// selecting flushes what the other left in the slapback, which is not reset
// on selection; for a freshly built effect it changes nothing.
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

// Builds the chain, checks it presents as `old` does, then runs both through
// the same script and compares output and values after each step. Returns
// the chain, initialised, for further checks; the caller deletes it.
ChainEffect* CheckEquivalent(Effect& old, const char* key, const Setting* settings, size_t count) {
    old.Init(kSampleRate);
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
    CHECK(std::strcmp(chain->GetTypeKey(), old.GetTypeKey()) == 0);
    CHECK(std::strcmp(chain->GetName(), old.GetName()) == 0);
    CHECK(chain->GetSchemaVersion() == old.GetSchemaVersion());
    CHECK(chain->HasTempoMode() == old.HasTempoMode());
    CHECK(Describe(chain) == Describe(&old));

    const std::vector<float> in = TestSignal(48000 * 2, 1);
    const std::vector<float> inR = TestSignal(48000 * 2, 2);
    const Run a = RunScript(&old, settings, count, in, inR);
    const Run b = RunScript(chain, settings, count, in, inR);
    for (size_t i = 0; i < a.mono.size(); i++) {
        float d = MaxDiff(a.mono[i], b.mono[i]);
        if (d != 0.0f || a.values[i] != b.values[i]) {
            if (i == 0) std::printf("  %s defaults: differs by %g\n", key, d);
            else std::printf("  %s id %u = %g: differs by %g\n", key, settings[i - 1].id, settings[i - 1].value, d);
        }
        CHECK(d == 0.0f);
        CHECK(a.values[i] == b.values[i]);
        CHECK(Peak(a.mono[i]) > 0.01f);  // Not silent
    }
    CHECK(MaxDiff(a.stereoL, b.stereoL) == 0.0f && MaxDiff(a.stereoR, b.stereoR) == 0.0f);
    CHECK(Peak(a.stereoL) > 0.01f);
    CHECK(a.envelope == b.envelope && a.pulse == b.pulse);
    return chain;
}

void TestSandman() {
    SandmanEffect old;
    const Setting settings[] = {
        {0, -18.0f}, {0, 6.0f}, {1, 12.0f}, {1, 48.0f}, {2, -80.0f}, {2, -20.0f},
        {3, 0.0f}, {3, 18.0f}, {4, -15.0f}, {4, 15.0f}, {5, 0.0f}, {5, 2.0f}, {5, 1.0f},
    };
    delete CheckEquivalent(old, "sandman", settings, sizeof(settings) / sizeof(settings[0]));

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
    FlyEffect old;
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 250.0f}, {1, 1600.0f}, {2, 300.0f}, {2, 2200.0f},
        {3, 0.0f}, {3, 0.8f}, {4, 0.0f}, {4, 0.65f},
        {5, 300.0f}, {5, 1500.0f},       // Tempo mode: the beat
        {255, 2.5f},                      // Tap tempo, 150 BPM
        {6, 0.0f}, {5, 400.0f}, {5, 2000.0f},  // Time mode: 3/16 of the time
        {255, 1.5f},                      // Tap in time mode
        {6, 1.0f}, {5, 10.0f},
    };
    delete CheckEquivalent(old, "fly", settings, sizeof(settings) / sizeof(settings[0]));
}

void TestParallelDelay() {
    ParallelDelayEffect old;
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
    delete CheckEquivalent(old, "parallel_delay", settings, sizeof(settings) / sizeof(settings[0]));
}

// The largest difference between two runs, relative to the first's peak
float RelativeDiff(const Run& a, const Run& b) {
    float d = 0.0f, peak = 1e-9f;
    for (size_t i = 0; i < a.mono.size() && i < b.mono.size(); i++) {
        d = std::fmax(d, MaxDiff(a.mono[i], b.mono[i]));
        peak = std::fmax(peak, Peak(a.mono[i]));
    }
    d = std::fmax(d, std::fmax(MaxDiff(a.stereoL, b.stereoL), MaxDiff(a.stereoR, b.stereoR)));
    return d / peak;
}

TempoEffect* Delay(Effect* streets, size_t which) {
    // Old: series[ParallelDelay[d1, d2], slapback]; chain nodes 2 and 3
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
    // Time alone in time mode. Where old and new should sound the same, they
    // must, within float rounding of the delay times: the beat is now
    // 60 / BPM rather than a time in ms, so Delay 2 is a few thousandths of a
    // sample from where it was, which high feedback compounds to a fraction
    // of a percent. Older presets are converted.
    StreetsEffect old;
    old.Init(kSampleRate);
    ChainEffect* chain = MakeChain("streets");
    CHECK(chain != nullptr);
    if (!chain) return;
    chain->Init(kSampleRate);
    CHECK(chain->IsValid());
    if (!chain->IsValid()) {
        std::printf("  streets: %s\n", chain->GetError());
        delete chain;
        return;
    }
    const std::vector<float> in = TestSignal(48000 * 2, 1);
    const std::vector<float> inR = TestSignal(48000 * 2, 2);

    // Defaults and the controls that did not change, in tempo mode
    const Setting same[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 0.0f}, {1, 0.95f}, {3, 0.0f}, {3, 1.0f},
        {4, 0.0f}, {4, 0.95f}, {5, 0.0f}, {5, 0.75f}, {0, 0.5f}, {1, 0.5f},
    };
    const size_t sameCount = sizeof(same) / sizeof(same[0]);
    Run a = RunScript(&old, same, sameCount, in, inR);
    Run b = RunScript(chain, same, sameCount, in, inR);
    float rel = RelativeDiff(a, b);
    std::printf("  streets, unchanged controls: largest difference %.2g of peak\n", rel);
    CHECK(rel < 1e-2f && Peak(a.mono[0]) > 0.01f);
    for (size_t d = 0; d < 2; d++) {
        CHECK(std::fabs(Delay(&old, d)->GetDelayTime() - Delay(chain, d)->GetDelayTime()) < 1e-6f);
    }

    // Presets the C++ Streets saved sound as they did: tempo mode, where K5
    // was ignored, and time mode, where Time x note was Delay 1
    const PresetData presets[] = {
        OldStreetsPreset(true, 400.0f, 5.0f, 430.0f),
        OldStreetsPreset(false, 600.0f, 4.0f, 700.0f),
        OldStreetsPreset(true, 1200.0f, 0.0f, 1000.0f),
    };
    for (const PresetData& p : presets) {
        ApplyPresetValues(p, &old);
        ApplyPresetValues(p, chain);
        old.Update();
        chain->Update();
        for (size_t d = 0; d < 2; d++) {
            float to = Delay(&old, d)->GetDelayTime(), tn = Delay(chain, d)->GetDelayTime();
            if (std::fabs(to - tn) >= 1e-6f) std::printf("  streets preset delay %zu: %g s against %g s\n", d + 1, tn, to);
            CHECK(std::fabs(to - tn) < 1e-6f);
        }
        a = RunScript(&old, nullptr, 0, in, inR);
        b = RunScript(chain, nullptr, 0, in, inR);
        rel = RelativeDiff(a, b);
        std::printf("  streets, converted preset: largest difference %.2g of peak\n", rel);
        CHECK(rel < 1e-2f);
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
    delete chain;
}

void TestMysterious() {
    MysteriousEffect old;  // With Echo and Space wired to the reverb
    const Setting settings[] = {
        {0, 0.0f}, {0, 1.0f}, {1, 300.0f}, {1, 2600.0f}, {2, 0.0f}, {2, 1.0f},
        {3, 0.05f}, {3, 0.8f}, {4, 0.0f}, {4, 0.65f}, {5, 0.0f}, {5, 0.75f},
        {6, 80.0f}, {6, 450.0f}, {7, 0.0f}, {7, 3.0f},
        {255, 2.0f},                      // Tap tempo: Time has no tempo mode
        {5, 0.34f}, {4, 0.22f},
    };
    ChainEffect* chain = CheckEquivalent(old, "mysterious", settings, sizeof(settings) / sizeof(settings[0]));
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
    CHECK(sizeof(factory_chains::kAll) / sizeof(factory_chains::kAll[0]) >= 1);
    for (const factory_chains::Record& r : factory_chains::kAll) {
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
