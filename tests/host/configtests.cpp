// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the configuration record (core/config/) and the built-in
// default (configs/default.json, compiled into effects/defaultconfiguration.h):
// it decodes, encodes back to the same bytes, builds every chain from the
// real effects in the order the pedal has always listed them, and every
// sound fits its chain.
//
// Build and run on a PC from the repository root with MSVC, after building
// DaisySP into daisysp.lib as described at the top of factorychaintests.cpp,
// with the same includes, every effect's .cpp, and core\config\config.cpp:
//   cl /std:c++20 /EHsc /D_USE_MATH_DEFINES /I. /Itests\host\stubs <includes> tests\host\configtests.cpp core\config\config.cpp core\chain\chain.cpp effects\*.cpp parameters\*.cpp preset.cpp core\describe\description.cpp core\link\*.cpp daisysp.lib /Fe:configtests.exe && configtests.exe

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/config/config.h"
#include "effects/defaultconfiguration.h"
#include "effects/effectfactory.h"
#include "effects/tempoeffect.h"
#include "preset.h"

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

// The pedal's list before configurations: the built-in one keeps it
const char* const kExpectedOrder[] = {
    "delay", "mod_delay", "slapback", "reverb", "parallel_delay", "chorus", "flanger",
    "phaser", "tremolo", "autowah", "autowah_v2", "motor_wah", "wah", "twelve_string",
    "drive", "compressor", "noise_gate", "tone_stack", "streets", "fly", "mysterious", "sandman",
};
constexpr size_t kExpectedCount = sizeof(kExpectedOrder) / sizeof(kExpectedOrder[0]);

void TestDefaultDecodes() {
    config::Configuration c;
    CHECK(config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c) == config::Error::None);
    CHECK(std::strcmp(c.name, "Default") == 0);
    CHECK(c.chains.size() == kExpectedCount);
    CHECK(c.sounds.size() == kExpectedCount);
    for (size_t i = 0; i < c.chains.size() && i < kExpectedCount; i++) {
        CHECK(std::strcmp(c.chains[i].key, kExpectedOrder[i]) == 0);
        CHECK(std::strcmp(c.sounds[i].chain, kExpectedOrder[i]) == 0);
        CHECK(c.sounds[i].values.empty());
    }
    // The factory chains are chain records, the rest single effects
    CHECK(c.chains[0].kind == config::ChainKind::Effect);
    CHECK(c.chains[4].kind == config::ChainKind::Chain && c.chains[4].recordSize > 0);
    CHECK(c.chains[21].kind == config::ChainKind::Chain);

    // Encodes back to the bytes the compiler wrote
    std::vector<uint8_t> buf(sizeof(kDefaultConfiguration) + 16);
    size_t n = config::Encode(c, buf.data(), buf.size());
    CHECK(n == sizeof(kDefaultConfiguration));
    CHECK(std::memcmp(buf.data(), kDefaultConfiguration, sizeof(kDefaultConfiguration)) == 0);
    CHECK(config::Encode(c, buf.data(), sizeof(kDefaultConfiguration) - 1) == 0);
}

void TestDefaultBuilds() {
    config::Configuration c;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c);
    std::vector<Effect*> effects;
    std::vector<EffectCost> costs;
    PopulateEffects(&effects, 48000.0f, c, &costs);
    CHECK(effects.size() == kExpectedCount);
    CHECK(costs.size() == effects.size());
    for (size_t i = 0; i < effects.size() && i < kExpectedCount; i++) {
        CHECK(std::strcmp(effects[i]->GetTypeKey(), kExpectedOrder[i]) == 0);
        if (c.chains[i].kind == config::ChainKind::Chain) {
            auto* chain = static_cast<ChainEffect*>(effects[i]);
            if (!chain->IsValid()) std::printf("  %s: %s\n", kExpectedOrder[i], chain->GetError());
            CHECK(chain->IsValid());
        }
    }
    // External RAM is counted per effect: a delay's pair, none for the tremolo
    CHECK(costs[0].externalBytes > 0);
    CHECK(costs[8].externalBytes == 0);

    // Every sound fits its chain
    for (const config::Sound& sound : c.sounds) CHECK(CheckSound(sound, effects) == PresetCheck::Ok);

    // ...and a sound with values is checked as a preset is
    config::Sound sound;
    std::strcpy(sound.chain, "sandman");
    sound.schemaVersion = effects[21]->GetSchemaVersion();
    sound.values.push_back({0, 2, -24.0f});  // Gate threshold
    CHECK(CheckSound(sound, effects) == PresetCheck::Ok);
    sound.values[0].value = 5.0f;  // Above the -10 maximum
    CHECK(CheckSound(sound, effects) == PresetCheck::BadValue);
    sound.values[0].value = -24.0f;
    sound.schemaVersion = 1;
    CHECK(CheckSound(sound, effects) == PresetCheck::SchemaMismatch);
    sound.values.clear();  // No values: any schema
    CHECK(CheckSound(sound, effects) == PresetCheck::Ok);
    std::strcpy(sound.chain, "looper");
    CHECK(CheckSound(sound, effects) == PresetCheck::UnknownEffect);

    for (Effect* e : effects) delete e;
}

// A small configuration, encoded, for the decoder's checks
std::vector<uint8_t> Encoded(const config::Configuration& c) {
    std::vector<uint8_t> buf(8192);
    buf.resize(config::Encode(c, buf.data(), buf.size()));
    return buf;
}

void TestDecodeRefuses() {
    config::Configuration base;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), base);
    config::Configuration c;

    std::vector<uint8_t> good = Encoded(base);
    // Every shorter prefix is refused, and so is a byte left over
    bool allRefused = true;
    for (size_t n = 0; n < good.size(); n += 7) {
        if (config::Decode(good.data(), n, c) == config::Error::None) allRefused = false;
    }
    CHECK(allRefused);
    good.push_back(0);
    CHECK(config::Decode(good.data(), good.size(), c) == config::Error::Truncated);

    std::vector<uint8_t> bad = Encoded(base);
    bad[0] = config::kFormat + 1;
    CHECK(config::Decode(bad.data(), bad.size(), c) == config::Error::BadFormat);

    config::Configuration dup = base;
    std::strcpy(dup.chains[1].key, "delay");
    std::strcpy(dup.sounds[1].chain, "delay");
    bad = Encoded(dup);
    CHECK(config::Decode(bad.data(), bad.size(), c) == config::Error::DuplicateKey);

    config::Configuration missing = base;
    std::strcpy(missing.sounds[3].chain, "looper");
    bad = Encoded(missing);
    CHECK(config::Decode(bad.data(), bad.size(), c) == config::Error::BadReference);

    config::Configuration badKey = base;
    std::strcpy(badKey.chains[2].key, "Slap Back");
    bad = Encoded(badKey);
    CHECK(config::Decode(bad.data(), bad.size(), c) == config::Error::BadString);

    // A chain record whose key is not its entry's
    config::Configuration renamed = base;
    std::strcpy(renamed.chains[4].key, "parallel");
    std::strcpy(renamed.sounds[4].chain, "parallel");
    bad = Encoded(renamed);
    CHECK(config::Decode(bad.data(), bad.size(), c) == config::Error::BadChain);

    config::Configuration values = base;
    values.sounds[0].schemaVersion = 1;
    values.sounds[0].values = {{0, 1, 0.5f}, {0, 1, 0.6f}};
    bad = Encoded(values);
    CHECK(config::Decode(bad.data(), bad.size(), c) == config::Error::BadValue);
    values.sounds[0].values = {{0, 1, NAN}};
    bad = Encoded(values);
    CHECK(config::Decode(bad.data(), bad.size(), c) == config::Error::BadValue);

    // A sound with a name and the tempo flag survives a round trip
    config::Configuration named = base;
    std::strcpy(named.sounds[0].name, "Intro");
    named.sounds[0].flags = config::kSoundUseTempo;
    named.sounds[0].schemaVersion = 3;
    named.sounds[0].values = {{0, 0, 0.25f}};
    std::vector<uint8_t> rt = Encoded(named);
    CHECK(config::Decode(rt.data(), rt.size(), c) == config::Error::None);
    CHECK(std::strcmp(c.sounds[0].name, "Intro") == 0);
    CHECK(c.sounds[0].flags == config::kSoundUseTempo);
    CHECK(c.sounds[0].schemaVersion == 3 && c.sounds[0].values.size() == 1);
}

} // namespace

int main() {
    TestDefaultDecodes();
    TestDefaultBuilds();
    TestDecodeRefuses();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
