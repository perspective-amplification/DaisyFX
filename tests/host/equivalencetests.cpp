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
// First DaisySP, once, into daisysp.lib (all of Source except
// Filters\ladder.cpp, which uses a GCC-only attribute), with /D_USE_MATH_DEFINES
// and /I for dependencies\DaisySP\Source and each folder in it:
//   cl /std:c++20 /EHsc /O2 /c /D_USE_MATH_DEFINES <includes> <sources> && lib /OUT:daisysp.lib *.obj
// Then, with the same includes:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs <includes> tests\host\equivalencetests.cpp tests\host\legacy\sandmaneffect.cpp tests\host\legacy\flyeffect.cpp effects\driveeffect.cpp effects\tonestackeffect.cpp effects\noisegateeffect.cpp effects\autowahv2effect.cpp effects\delayeffect.cpp effects\tempoeffect.cpp core\chain\chain.cpp effects\blockeffect.cpp effects\chaineffect.cpp effects\effect.cpp effects\compoundeffect.cpp core\describe\description.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp preset.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp daisysp.lib /Fe:equivalencetests.exe && equivalencetests.exe

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/chain/chain.h"
#include "core/describe/description.h"
#include "effects/chaineffect.h"
#include "effects/autowahv2effect.h"
#include "effects/delayeffect.h"
#include "effects/driveeffect.h"
#include "effects/factorychains.h"
#include "effects/noisegateeffect.h"
#include "effects/tonestackeffect.h"
#include "tests/host/legacy/flyeffect.h"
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
    return new ChainEffect(spec, CreateHostPrimitive);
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

struct Diff {
    float maxAbs = 0.0f;
    float peak = 0.0f;
};

// Runs both effects over the signal in blocks, keyed from the input as the
// callback does, and returns the largest difference
Diff CompareMono(Effect* a, Effect* b, const std::vector<float>& in) {
    Diff d;
    std::vector<float> outA(kBlock), outB(kBlock);
    for (size_t pos = 0; pos + kBlock <= in.size(); pos += kBlock) {
        const float* block = in.data() + pos;
        a->SetKeyInput(block, kBlock);
        b->SetKeyInput(block, kBlock);
        a->Process(block, outA.data(), kBlock);
        b->Process(block, outB.data(), kBlock);
        for (size_t i = 0; i < kBlock; i++) {
            d.maxAbs = std::fmax(d.maxAbs, std::fabs(outA[i] - outB[i]));
            d.peak = std::fmax(d.peak, std::fabs(outA[i]));
        }
    }
    return d;
}

Diff CompareStereo(Effect* a, Effect* b, const std::vector<float>& inL, const std::vector<float>& inR) {
    Diff d;
    std::vector<float> aL(kBlock), aR(kBlock), bL(kBlock), bR(kBlock);
    for (size_t pos = 0; pos + kBlock <= inL.size(); pos += kBlock) {
        const float* l = inL.data() + pos;
        const float* r = inR.data() + pos;
        a->SetKeyInput(l, kBlock);
        b->SetKeyInput(l, kBlock);
        a->ProcessStereo(l, r, aL.data(), aR.data(), kBlock);
        b->ProcessStereo(l, r, bL.data(), bR.data(), kBlock);
        for (size_t i = 0; i < kBlock; i++) {
            d.maxAbs = std::fmax(d.maxAbs, std::fmax(std::fabs(aL[i] - bL[i]), std::fabs(aR[i] - bR[i])));
            d.peak = std::fmax(d.peak, std::fmax(std::fabs(aL[i]), std::fabs(aR[i])));
        }
    }
    return d;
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

// Sets parameter `id` on both to `value` and updates them
void SetBoth(Effect* a, Effect* b, uint8_t id, float value) {
    a->FindParameterById(id)->SetValue(value);
    b->FindParameterById(id)->SetValue(value);
    a->Update();
    b->Update();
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
    }
}

void TestSandman() {
    SandmanEffect old;
    old.Init(kSampleRate);
    ChainEffect* chain = MakeChain("sandman");
    CHECK(chain != nullptr);
    if (!chain) return;
    chain->Init(kSampleRate);
    CHECK(chain->IsValid());
    if (!chain->IsValid()) {
        std::printf("  sandman: %s\n", chain->GetError());
        delete chain;
        return;
    }

    // Same key, name, schema, parameters and description for the app
    CHECK(std::strcmp(chain->GetTypeKey(), old.GetTypeKey()) == 0);
    CHECK(std::strcmp(chain->GetName(), old.GetName()) == 0);
    CHECK(chain->GetSchemaVersion() == old.GetSchemaVersion());
    CHECK(Describe(chain) == Describe(&old));
    CHECK(Values(chain) == Values(&old));

    const std::vector<float> in = TestSignal(48000 * 2, 1);
    const std::vector<float> inR = TestSignal(48000 * 2, 2);

    // Defaults, then each macro across its range, then each stage count
    Diff d = CompareMono(&old, chain, in);
    CHECK(d.maxAbs == 0.0f && d.peak > 0.01f);
    struct Setting { uint8_t id; float value; } settings[] = {
        {0, -18.0f}, {0, 6.0f}, {1, 12.0f}, {1, 48.0f}, {2, -80.0f}, {2, -20.0f},
        {3, 0.0f}, {3, 18.0f}, {4, -15.0f}, {4, 15.0f}, {5, 0.0f}, {5, 2.0f}, {5, 1.0f},
    };
    for (const Setting& s : settings) {
        SetBoth(&old, chain, s.id, s.value);
        d = CompareMono(&old, chain, in);
        if (d.maxAbs != 0.0f) std::printf("  sandman id %u = %g: differs by %g\n", s.id, s.value, d.maxAbs);
        CHECK(d.maxAbs == 0.0f);
        CHECK(Values(chain) == Values(&old));
    }
    d = CompareStereo(&old, chain, in, inR);
    CHECK(d.maxAbs == 0.0f && d.peak > 0.01f);

    // The LED follows the drive
    CHECK(chain->GetEnvelopeBrightness() == old.GetEnvelopeBrightness());
    delete chain;
}

struct Setting {
    uint8_t id;      // 255: tap tempo at `value` Hz instead
    float value;
};

// Builds the chain, checks it presents as `old` does, then runs both through
// each setting in turn, comparing output and values after each
void CheckEquivalent(Effect& old, const char* key, const Setting* settings, size_t count) {
    old.Init(kSampleRate);
    ChainEffect* chain = MakeChain(key);
    CHECK(chain != nullptr);
    if (!chain) return;
    chain->Init(kSampleRate);
    CHECK(chain->IsValid());
    if (!chain->IsValid()) {
        std::printf("  %s: %s\n", key, chain->GetError());
        delete chain;
        return;
    }
    CHECK(std::strcmp(chain->GetTypeKey(), old.GetTypeKey()) == 0);
    CHECK(std::strcmp(chain->GetName(), old.GetName()) == 0);
    CHECK(chain->GetSchemaVersion() == old.GetSchemaVersion());
    CHECK(Describe(chain) == Describe(&old));
    CHECK(Values(chain) == Values(&old));

    const std::vector<float> in = TestSignal(48000 * 2, 1);
    const std::vector<float> inR = TestSignal(48000 * 2, 2);
    Diff d = CompareMono(&old, chain, in);
    if (d.maxAbs != 0.0f) std::printf("  %s defaults: differs by %g\n", key, d.maxAbs);
    CHECK(d.maxAbs == 0.0f && d.peak > 0.01f);
    for (size_t i = 0; i < count; i++) {
        const Setting& s = settings[i];
        if (s.id == 255) {
            old.SetTempo(s.value);
            chain->SetTempo(s.value);
            old.Update();
            chain->Update();
        } else {
            SetBoth(&old, chain, s.id, s.value);
        }
        d = CompareMono(&old, chain, in);
        if (d.maxAbs != 0.0f) std::printf("  %s id %u = %g: differs by %g\n", key, s.id, s.value, d.maxAbs);
        CHECK(d.maxAbs == 0.0f);
        CHECK(Values(chain) == Values(&old));
    }
    d = CompareStereo(&old, chain, in, inR);
    CHECK(d.maxAbs == 0.0f && d.peak > 0.01f);
    CHECK(chain->GetEnvelopeBrightness() == old.GetEnvelopeBrightness());
    CHECK(chain->GetTempoPulseBrightness() == old.GetTempoPulseBrightness());
    CHECK(chain->HasTempoMode() == old.HasTempoMode());
    delete chain;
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
    CheckEquivalent(old, "fly", settings, sizeof(settings) / sizeof(settings[0]));
}

} // namespace

int main() {
    TestRecords();
    TestSandman();
    TestFly();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
