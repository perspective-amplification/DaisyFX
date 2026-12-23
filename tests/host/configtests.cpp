// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the configuration record (core/config/) and the built-in
// default (configs/default.json, compiled into effects/defaultconfiguration.h):
// it decodes, encodes back to the same bytes, builds every chain from the
// real effects in the order the pedal has always listed them, and every
// sound fits its chain; and the sound list record and the sound helpers
// (sounds.cpp).
//
// Build and run on a PC from the repository root with MSVC, after building
// DaisySP into daisysp.lib as described at the top of factorychaintests.cpp,
// with the same includes, every effect's .cpp, and core\config\config.cpp:
//   cl /std:c++20 /EHsc /D_USE_MATH_DEFINES /I. /Itests\host\stubs <includes> tests\host\configtests.cpp core\config\config.cpp sounds.cpp core\chain\chain.cpp effects\*.cpp parameters\*.cpp core\describe\description.cpp core\link\*.cpp daisysp.lib /Fe:configtests.exe && configtests.exe

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/config/config.h"
#include "effects/defaultconfiguration.h"
#include "effects/effectfactory.h"
#include "effects/instancepool.h"
#include "effects/primitivefactory.h"
#include "effects/blockeffect.h"
#include "effects/innerparameters.h"
#include "core/chain/chain.h"
#include <algorithm>
#include "configlimits.h"
#include "controls.h"
#include "globalsettings.h"
#include "parameters/enumparameter.h"
#include "parameters/valueparameter.h"
#include "effects/tempoeffect.h"
#include "parameters/integerparameter.h"
#include <limits>
#include "sounds.h"
#include "core/link/pages.h"
#include "core/describe/description.h"
#include "core/link/protocol.h"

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

// The built-in configuration, in the order the pedal lists it
const char* const kExpectedOrder[] = {
    "delay", "mod_delay", "slapback", "reverb", "parallel_delay", "chorus", "flanger",
    "phaser", "tremolo", "autowah", "autowah_v2", "motor_wah", "wah", "twelve_string",
    "drive", "compressor", "noise_gate", "tone_stack", "filter", "detune", "harmoniser",
    // Chains for any song, then those made for one
    "exciter", "wet_dry_wet", "ducked", "synth_lead",
    "streets", "fly", "mysterious", "sandman", "waterfall", "how_soon", "slide_harmony",
};
constexpr size_t kExpectedCount = sizeof(kExpectedOrder) / sizeof(kExpectedOrder[0]);
constexpr size_t kSandman = 28;

void TestDefaultDecodes() {
    config::Configuration c;
    CHECK(config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c) == config::Error::None);
    CHECK(std::strcmp(c.name, "Default") == 0);
    CHECK(c.chains.size() == kExpectedCount);
    CHECK(c.sounds.size() == kExpectedCount + 1);
    for (size_t i = 0; i < c.chains.size() && i < kExpectedCount; i++) {
        CHECK(std::strcmp(c.chains[i].key, kExpectedOrder[i]) == 0);
    }
    // A sound for each at its defaults, and the flanger again before Sandman
    CHECK(std::strcmp(kExpectedOrder[kSandman], "sandman") == 0);
    for (size_t i = 0; i < c.sounds.size() && i < kExpectedCount + 1; i++) {
        const char* expected = i == kSandman ? "flanger" : kExpectedOrder[i < kSandman ? i : i - 1];
        CHECK(std::strcmp(c.sounds[i].chain, expected) == 0);
        CHECK(c.sounds[i].values.empty());
    }
    // The factory chains are chain records, the rest single effects
    CHECK(c.chains[0].kind == config::ChainKind::Effect);
    CHECK(c.chains[4].kind == config::ChainKind::Chain && c.chains[4].recordSize > 0);
    CHECK(c.chains[kSandman].kind == config::ChainKind::Chain);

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
    // Every shown parameter is on a row below INFO's row limit (protocol
    // version 17; 13-16: the display rows), and no two share a row
    for (Effect* e : effects) {
        bool used[NUM_PARAMETER_ROWS] = {};
        for (size_t k = 0; k < e->GetParameterCount(); k++) {
            const EffectParameter* p = e->GetParameter(k);
            int row = p->GetDisplayIndex();
            if (row >= NUM_PARAMETER_ROWS || row < -1) {
                std::printf("  %s: %s on row %d\n", e->GetTypeKey(), p->GetName(), row);
            }
            CHECK(row >= -1 && row < NUM_PARAMETER_ROWS);
            if (row >= 0 && row < NUM_PARAMETER_ROWS) {
                CHECK(!used[row]);
                used[row] = true;
            }
        }
    }

    // External RAM is counted per effect: a delay's pair, none for the tremolo
    CHECK(costs[0].externalBytes > 0);
    CHECK(costs[8].externalBytes == 0);

    // Every sound fits its chain
    for (const config::Sound& sound : c.sounds) CHECK(CheckSound(sound, effects) == SoundCheck::Ok);

    // ...and a sound with values is checked
    config::Sound sound;
    std::strcpy(sound.chain, "sandman");
    sound.schemaVersion = effects[kSandman]->GetSchemaVersion();
    sound.values.push_back({0, 2, -24.0f});  // Gate threshold
    CHECK(CheckSound(sound, effects) == SoundCheck::Ok);
    sound.values[0].value = 5.0f;  // Above the -10 maximum
    CHECK(CheckSound(sound, effects) == SoundCheck::BadValue);
    sound.values[0].value = -24.0f;
    sound.schemaVersion = 1;
    CHECK(CheckSound(sound, effects) == SoundCheck::SchemaMismatch);
    sound.values.clear();  // No values: any schema
    CHECK(CheckSound(sound, effects) == SoundCheck::Ok);
    std::strcpy(sound.chain, "looper");
    CHECK(CheckSound(sound, effects) == SoundCheck::UnknownEffect);

    for (Effect* e : effects) delete e;
}

void TestSoundList() {
    // The default's sounds, stored and read back
    config::Configuration c;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c);
    std::vector<uint8_t> buf(config::kMaxSoundListBytes);
    size_t n = config::EncodeSoundList(c.sounds, buf.data(), buf.size());
    CHECK(n > 0);
    std::vector<config::Sound> back;
    CHECK(config::DecodeSoundList(buf.data(), n, back) == config::Error::None);
    CHECK(back.size() == c.sounds.size());
    for (size_t i = 0; i < back.size() && i < c.sounds.size(); i++) {
        CHECK(std::strcmp(back[i].chain, c.sounds[i].chain) == 0);
        CHECK(std::strcmp(back[i].name, c.sounds[i].name) == 0);
        CHECK(back[i].flags == c.sounds[i].flags && back[i].values.size() == c.sounds[i].values.size());
    }
    CHECK(config::DecodeSoundList(buf.data(), n - 1, back) != config::Error::None);
    CHECK(config::EncodeSoundList(c.sounds, buf.data(), n - 1) == 0);
    buf[0] = config::kSoundListFormat + 1;
    CHECK(config::DecodeSoundList(buf.data(), n, back) != config::Error::None);

    // The longest list fits the bound the firmware's buffer is sized by
    std::vector<config::Sound> full(config::kMaxSounds);
    for (size_t i = 0; i < full.size(); i++) {
        std::memset(full[i].chain, 'k', config::kKeyLen - 1);
        std::memset(full[i].name, 'n', config::kNameLen - 1);
        for (size_t v = 0; v < config::kMaxValues; v++) {
            full[i].values.push_back({0, static_cast<uint8_t>(v), 1.5f});
        }
    }
    n = config::EncodeSoundList(full, buf.data(), buf.size());
    CHECK(n > 0 && n <= config::kMaxSoundListBytes);
    CHECK(config::DecodeSoundList(buf.data(), n, back) == config::Error::None && back.size() == full.size());
    full.emplace_back();  // One more than a list holds
    std::vector<uint8_t> bigger(config::kMaxSoundListBytes + 1024);
    CHECK(config::EncodeSoundList(full, bigger.data(), bigger.size()) == 0);
}

void TestSoundHelpers() {
    config::Configuration c;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c);
    std::vector<Effect*> effects;
    PopulateEffects(&effects, 48000.0f, c, nullptr);
    Effect* delay = effects[0];
    Effect* sandman = effects[kSandman];

    // A sound on a chain that is not built, or saved with another schema, is invalid
    config::Sound sound;
    std::strcpy(sound.chain, "sandman");
    CHECK(FindChainForSound(sound, effects) == kSandman);
    CHECK(SoundIsPlayable(sound, effects));
    CHECK(std::strcmp(SoundDisplayName(sound, effects), sandman->GetName()) == 0);
    std::strcpy(sound.name, "Solo");
    CHECK(std::strcmp(SoundDisplayName(sound, effects), "Solo") == 0);
    config::Sound other;
    std::strcpy(other.chain, "looper");
    CHECK(FindChainForSound(other, effects) == -1 && !SoundIsPlayable(other, effects));
    CHECK(std::strcmp(SoundDisplayName(other, effects), "looper") == 0);

    // Captured values apply back; anything else returns to its default
    EffectParameter* mix = delay->GetParameter(0);
    EffectParameter* feedback = delay->GetParameter(3);
    float mixDefault = mix->GetDefault();
    mix->SetValue(mixDefault > 0.5f ? 0.1f : 0.9f);
    float edited = mix->GetValue();
    config::Sound saved;
    CaptureSound(delay, saved);
    CHECK(std::strcmp(saved.chain, "delay") == 0);
    CHECK(saved.schemaVersion == delay->GetSchemaVersion());
    CHECK(!saved.values.empty());
    CHECK(!SoundDiffers(saved, delay, nullptr));
    feedback->SetValue(feedback->GetMax());
    CHECK(SoundDiffers(saved, delay, nullptr));
    CHECK(!SoundDiffers(saved, delay, feedback));  // Ignored, as the tempo is
    ApplySound(saved, delay);
    CHECK(mix->GetValue() == edited);
    CHECK(!SoundDiffers(saved, delay, nullptr));

    config::Sound bare;  // No values: every parameter at its default
    std::strcpy(bare.chain, "delay");
    CHECK(SoundDiffers(bare, delay, nullptr));
    ApplySound(bare, delay);
    CHECK(mix->GetValue() == mixDefault);
    CHECK(!SoundDiffers(bare, delay, nullptr));

    // The tempo parameter: a tempo effect's own, a chain's tempo control;
    // none where children hold the tempo (Fly) or there is no tempo. A
    // sound's tempo carries over through SetTempo(), which reaches both.
    CHECK(delay->GetTempoParameter() != nullptr);
    CHECK(effects[25]->GetTempoParameter() != nullptr);  // Streets
    CHECK(effects[26]->GetTempoParameter() == nullptr && effects[26]->HasTempoMode());  // Fly
    CHECK(sandman->GetTempoParameter() == nullptr && !sandman->HasTempoMode());
    CHECK(effects[14]->GetTempoParameter() == nullptr && !effects[14]->HasTempoMode());  // Drive
    delay->SetTempo(2.0f);
    CHECK(delay->GetTempoParameter()->GetValue() == 120.0f);

    // Names for copies
    std::vector<config::Sound> list(2);
    std::strcpy(list[0].name, "Lead");
    std::strcpy(list[1].name, "Lead 2");
    char name[config::kNameLen];
    NameForCopy("Lead", list, name, sizeof(name));
    CHECK(std::strcmp(name, "Lead 3") == 0);
    NameForCopy("Lead 2", list, name, sizeof(name));
    CHECK(std::strcmp(name, "Lead 3") == 0);
    NameForCopy("Rhythm", list, name, sizeof(name));
    CHECK(std::strcmp(name, "Rhythm 2") == 0);
    char longName[config::kNameLen];
    std::memset(longName, 'x', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = '\0';
    NameForCopy(longName, list, name, sizeof(name));
    CHECK(std::strlen(name) == config::kNameLen - 1);
    CHECK(std::strcmp(name + config::kNameLen - 3, " 2") == 0);

    for (Effect* e : effects) delete e;
}

// An effect with one parameter of each kind
class Probe : public Effect {
public:
    Probe() : Effect("probe", "Probe") {}
    void Init(float sampleRate) override {
        sampleRate_ = sampleRate;
        AddParameter(0, new ValueParameter("K1 Mix", 0.0f, 1.0f, 0.5f));
        AddParameter(3, new EnumParameter("K5 Shape", {"Sine", "Square", "Saw"}, 0));
        AddParameter(5, new IntegerParameter("E1 Steps", 1, 8, 4));
        SetSchemaVersion(2);
    }
    void Process(const float* in, float* out, size_t size) override {
        std::memcpy(out, in, size * sizeof(float));
    }
    void Update() override {}
};

// Checking and applying a sound: values by ID, checked against each
// parameter's range and kind
void TestSoundCheck() {
    Probe probe;
    probe.Init(48000.0f);
    std::vector<Effect*> effects = {&probe};
    config::Sound sound;
    std::strcpy(sound.chain, "probe");
    sound.schemaVersion = 2;
    sound.values = {{0, 0, 0.25f}, {0, 3, 2.0f}, {0, 5, 7.0f}};
    CHECK(CheckSound(sound, effects) == SoundCheck::Ok);

    auto withValue = [&](size_t i, uint8_t node, uint8_t id, float value) {
        config::Sound q = sound;
        q.values[i] = {node, id, value};
        return CheckSound(q, effects);
    };
    CHECK(withValue(0, 0, 0, 1.0f) == SoundCheck::Ok);
    CHECK(withValue(0, 0, 0, 1.5f) == SoundCheck::BadValue);   // Above the range
    CHECK(withValue(0, 0, 0, -0.1f) == SoundCheck::BadValue);  // Below
    CHECK(withValue(0, 0, 0, std::numeric_limits<float>::quiet_NaN()) == SoundCheck::BadValue);
    CHECK(withValue(0, 0, 0, std::numeric_limits<float>::infinity()) == SoundCheck::BadValue);
    CHECK(withValue(1, 0, 3, 1.5f) == SoundCheck::BadValue);   // Enum not whole
    CHECK(withValue(2, 0, 5, 3.5f) == SoundCheck::BadValue);   // Integer not whole
    CHECK(withValue(2, 0, 9, 1.0f) == SoundCheck::BadValue);   // No such ID
    CHECK(withValue(2, 0, 0, 0.5f) == SoundCheck::BadValue);   // ID repeated
    CHECK(withValue(2, 1, 5, 4.0f) == SoundCheck::BadValue);   // No such node

    // Applying: node 0 values by ID, defaults for the rest; IDs the effect
    // does not have are ignored
    probe.GetParameter(0)->SetValue(0.9f);
    probe.GetParameter(2)->SetValue(8.0f);
    config::Sound partial = sound;
    partial.values = {{0, 0, 0.25f}, {0, 9, 1.0f}};
    ApplySound(partial, &probe);
    CHECK(probe.GetParameter(0)->GetValue() == 0.25f);
    CHECK(probe.GetParameter(1)->GetValue() == 0.0f);  // Default
    CHECK(probe.GetParameter(2)->GetValue() == 4.0f);  // Default
}

uint16_t U16At(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

// Protocol version 6: reading the list in pages and sending one in pages
void TestSoundTransfer() {
    config::Configuration c;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c);
    std::vector<Effect*> effects;
    PopulateEffects(&effects, 48000.0f, c, nullptr);

    // A list larger than a page, as the pedal stores it
    std::vector<config::Sound> sounds = c.sounds;
    config::Sound saved;
    CaptureSound(effects[kSandman], saved);  // Every value of Sandman
    for (int i = 0; i < 30; i++) sounds.push_back(saved);
    std::vector<uint8_t> record(config::kMaxSoundListBytes);
    record.resize(config::EncodeSoundList(sounds, record.data(), record.size()));
    CHECK(record.size() > 1000);

    // Read it back a page at a time, as an app does
    std::vector<uint8_t> read;
    uint8_t page[508];
    size_t pages = 0;
    while (true) {
        size_t n = WriteSoundsPage(record.data(), record.size(), 7, static_cast<uint16_t>(read.size()), page,
                                   sizeof(page));
        CHECK(n >= 8 && n <= sizeof(page));
        if (n < 8) break;
        CHECK(U16At(page) == 7 && U16At(page + 2) == record.size() && U16At(page + 4) == read.size());
        CHECK(U16At(page + 6) == n - 8);
        read.insert(read.end(), page + 8, page + n);
        pages++;
        if (read.size() >= record.size() || n == 8) break;
    }
    CHECK(read == record);
    CHECK(pages == (record.size() + 499) / 500);
    // At the end: a page with no bytes; past it, nothing
    CHECK(WriteSoundsPage(record.data(), record.size(), 7, static_cast<uint16_t>(record.size()), page,
                          sizeof(page)) == 8);
    CHECK(WriteSoundsPage(record.data(), record.size(), 7, static_cast<uint16_t>(record.size() + 1), page,
                          sizeof(page)) == 0);

    // Send it in pages of 300
    std::vector<uint8_t> staging(config::kMaxSoundListBytes);
    link::PagedUpload upload(staging.data(), staging.size());
    uint16_t total = static_cast<uint16_t>(record.size());
    link::PagedUpload::Result result = link::PagedUpload::Result::Bad;
    for (size_t start = 0; start < record.size(); start += 300) {
        size_t count = record.size() - start < 300 ? record.size() - start : 300;
        result = upload.Accept(static_cast<uint16_t>(start), total, record.data() + start, count);
        CHECK(result == (start + count == record.size() ? link::PagedUpload::Result::Complete
                                                        : link::PagedUpload::Result::More));
    }
    CHECK(upload.Size() == record.size() && std::memcmp(upload.Data(), record.data(), record.size()) == 0);
    std::vector<config::Sound> back;
    CHECK(config::DecodeSoundList(upload.Data(), upload.Size(), back) == config::Error::None);
    CHECK(back.size() == sounds.size() && FindUnfitSound(back, effects) == -1);

    // Out of order, a changed total, past the total, too large: refused, and
    // the list in progress is gone
    CHECK(upload.Accept(0, total, record.data(), 300) == link::PagedUpload::Result::More);
    CHECK(upload.Accept(600, total, record.data() + 600, 300) == link::PagedUpload::Result::Bad);
    CHECK(upload.Accept(300, total, record.data() + 300, 300) == link::PagedUpload::Result::Bad);
    CHECK(upload.Accept(0, total, record.data(), 300) == link::PagedUpload::Result::More);
    CHECK(upload.Accept(300, static_cast<uint16_t>(total + 1), record.data() + 300, 300) == link::PagedUpload::Result::Bad);
    CHECK(upload.Accept(0, 10, record.data(), 11) == link::PagedUpload::Result::Bad);
    CHECK(upload.Accept(0, 0, record.data(), 0) == link::PagedUpload::Result::Bad);
    CHECK(upload.Accept(0, static_cast<uint16_t>(staging.size() + 1), record.data(), 10) == link::PagedUpload::Result::Bad);
    CHECK(upload.Accept(0, 10, record.data(), 0) == link::PagedUpload::Result::Bad);
    // A new start discards a list in progress
    CHECK(upload.Accept(0, total, record.data(), 300) == link::PagedUpload::Result::More);
    CHECK(upload.Accept(0, 2, record.data(), 2) == link::PagedUpload::Result::Complete);
    CHECK(upload.Size() == 2);

    // Protocol version 15: each page names the list version it replaces
    auto versionedPage = [&](uint16_t version, size_t start) {
        size_t count = record.size() - start < 300 ? record.size() - start : 300;
        std::vector<uint8_t> p = {static_cast<uint8_t>(version), static_cast<uint8_t>(version >> 8),
                                  static_cast<uint8_t>(start), static_cast<uint8_t>(start >> 8),
                                  static_cast<uint8_t>(total), static_cast<uint8_t>(total >> 8)};
        p.insert(p.end(), record.begin() + static_cast<long>(start), record.begin() + static_cast<long>(start + count));
        return p;
    };
    using R = link::PagedUpload::Result;
    const uint16_t current = 9;
    // The right version, every page: the list arrives whole
    result = R::Bad;
    for (size_t start = 0; start < record.size(); start += 300) {
        std::vector<uint8_t> p = versionedPage(current, start);
        result = upload.AcceptVersioned(current, p.data(), p.size());
        CHECK(result == (start + 300 >= record.size() ? R::Complete : R::More));
    }
    CHECK(result == R::Complete && upload.Size() == record.size());
    CHECK(std::memcmp(upload.Data(), record.data(), record.size()) == 0);
    // A stale version on the first page: CHANGED, nothing collected
    {
        std::vector<uint8_t> p = versionedPage(current - 1, 0);
        CHECK(upload.AcceptVersioned(current, p.data(), p.size()) == R::Changed);
        CHECK(upload.Size() == 0);
    }
    // The list changes on the pedal during an upload: a later page gets
    // CHANGED and the list in progress is discarded, so it cannot complete
    {
        std::vector<uint8_t> p0 = versionedPage(current, 0);
        CHECK(upload.AcceptVersioned(current, p0.data(), p0.size()) == R::More);
        std::vector<uint8_t> p1 = versionedPage(current, 300);
        CHECK(upload.AcceptVersioned(current + 1, p1.data(), p1.size()) == R::Changed);  // Saved on the pedal
        CHECK(upload.Size() == 0);
        std::vector<uint8_t> p2 = versionedPage(current + 1, 600);
        CHECK(upload.AcceptVersioned(current + 1, p2.data(), p2.size()) == R::Bad);  // Nothing to continue
    }
    // Too short to hold the version, start, total and a byte
    {
        const uint8_t shortPage[6] = {9, 0, 0, 0, 1, 0};
        CHECK(upload.AcceptVersioned(current, shortPage, sizeof(shortPage)) == R::Bad);
    }

    // What an uploaded list may hold
    CHECK(FindUnfitSound({}, effects) == 0);  // At least one sound
    std::vector<config::Sound> list = {c.sounds[0], saved};
    CHECK(FindUnfitSound(list, effects) == -1);
    std::strcpy(list[0].chain, "looper");  // Not built here: kept as invalid
    CHECK(FindUnfitSound(list, effects) == -1);
    list[1].schemaVersion = static_cast<uint16_t>(list[1].schemaVersion + 1);  // Another schema: kept
    CHECK(FindUnfitSound(list, effects) == -1);
    list[1] = saved;
    list[1].values[0].value = 1e9f;  // Out of range for a chain that matches
    CHECK(FindUnfitSound(list, effects) == 1);
    list[1] = saved;
    list[1].values.push_back({0, 250, 0.0f});  // An ID the chain does not have
    CHECK(FindUnfitSound(list, effects) == 1);

    // Protocol version 15: a sound whose values do not fit its chain, as a
    // configuration can store, cannot be played at startup or when selected
    // (Perspective::SelectSound(), SELECT_EFFECT and the log at startup all
    // ask SoundIsPlayable())
    CHECK(SoundIsPlayable(saved, effects));
    config::Sound unfit = saved;
    unfit.values[0].value = 1e9f;
    CHECK(CheckSound(unfit, effects) == SoundCheck::BadValue && !SoundIsPlayable(unfit, effects));
    CHECK(std::strcmp(SoundCheckText(SoundCheck::BadValue), "a value the chain cannot take") == 0);
    unfit = saved;
    unfit.values.push_back({0, 250, 0.0f});
    CHECK(!SoundIsPlayable(unfit, effects));
    unfit = saved;
    unfit.schemaVersion = static_cast<uint16_t>(saved.schemaVersion + 1);
    CHECK(!SoundIsPlayable(unfit, effects));   // Another schema, as before
    std::strcpy(unfit.chain, "looper");
    CHECK(!SoundIsPlayable(unfit, effects));   // No such chain, as before
    config::Sound bare;
    std::strcpy(bare.chain, saved.chain);
    bare.schemaVersion = 999;
    CHECK(SoundIsPlayable(bare, effects));     // No values: any schema
    // A configuration with an unfit sound decodes and stores it, as
    // PUT_CONFIGURATION does; only playing it is refused
    {
        config::Configuration withUnfit = c;
        config::Sound bad = saved;
        bad.values[0].value = 1e9f;
        withUnfit.sounds = {c.sounds[0], bad};
        std::vector<uint8_t> enc(16384);
        enc.resize(config::Encode(withUnfit, enc.data(), enc.size()));
        CHECK(!enc.empty());
        config::Configuration decoded;
        CHECK(config::Decode(enc.data(), enc.size(), decoded) == config::Error::None);
        CHECK(decoded.sounds.size() == 2 && SoundIsPlayable(decoded.sounds[0], effects));
        CHECK(!SoundIsPlayable(decoded.sounds[1], effects));
    }

    for (Effect* e : effects) delete e;
}

// Protocol version 16: PUT_CONFIGURATION pages start with the sound list
// version; the pedal keeps the last page's and compares it once the record
// is complete and has passed its other checks, and only if the configuration
// has sounds. AppLink::HandlePutConfiguration() replies CHANGED before
// anything is written; that ordering needs checking on the pedal.
void TestConfigurationUpload() {
    using R = link::PagedUpload::Result;
    std::vector<uint8_t> staging(65535);
    link::PagedUpload upload(staging.data(), staging.size());
    auto page = [](uint16_t version, const std::vector<uint8_t>& record, size_t start, size_t size) {
        size_t count = record.size() - start < size ? record.size() - start : size;
        uint16_t total = static_cast<uint16_t>(record.size());
        std::vector<uint8_t> p = {static_cast<uint8_t>(version), static_cast<uint8_t>(version >> 8),
                                  static_cast<uint8_t>(start), static_cast<uint8_t>(start >> 8),
                                  static_cast<uint8_t>(total), static_cast<uint8_t>(total >> 8)};
        p.insert(p.end(), record.begin() + static_cast<long>(start), record.begin() + static_cast<long>(start + count));
        return p;
    };
    // Sends the record in 500-byte pages, each naming version; the result of the last
    auto send = [&](const std::vector<uint8_t>& record, uint16_t version) {
        R result = R::Bad;
        for (size_t start = 0; start < record.size(); start += 500) {
            std::vector<uint8_t> p = page(version, record, start, 500);
            result = upload.AcceptKeepingVersion(p.data(), p.size());
            if (result != (start + 500 >= record.size() ? R::Complete : R::More)) return R::Bad;
        }
        return result;
    };

    const std::vector<uint8_t> withSounds(kDefaultConfiguration, kDefaultConfiguration + sizeof(kDefaultConfiguration));
    CHECK(withSounds.size() > 1000);  // Several pages
    const uint16_t current = 0x5A17;

    // The version the app read: the record arrives whole and is not refused
    CHECK(send(withSounds, current) == R::Complete);
    CHECK(upload.Size() == withSounds.size() && upload.PageVersion() == current);
    CHECK(std::memcmp(upload.Data(), withSounds.data(), withSounds.size()) == 0);
    config::Configuration c;
    CHECK(config::Decode(upload.Data(), upload.Size(), c) == config::Error::None && !c.sounds.empty());
    CHECK(!ConfigurationReplacesChangedList(c, upload.PageVersion(), current));

    // A stale version: the pages are still collected (the check comes after
    // the record's own), then the configuration with sounds is refused
    upload.Reset();
    CHECK(send(withSounds, static_cast<uint16_t>(current - 1)) == R::Complete);
    CHECK(upload.PageVersion() == static_cast<uint16_t>(current - 1));
    CHECK(ConfigurationReplacesChangedList(c, upload.PageVersion(), current));

    // It is the last page's version that counts
    upload.Reset();
    {
        std::vector<uint8_t> p0 = page(current, withSounds, 0, 500);
        CHECK(upload.AcceptKeepingVersion(p0.data(), p0.size()) == R::More);
        R result = R::More;
        for (size_t start = 500; start < withSounds.size(); start += 500) {
            std::vector<uint8_t> p = page(static_cast<uint16_t>(current + 1), withSounds, start, 500);
            result = upload.AcceptKeepingVersion(p.data(), p.size());
        }
        CHECK(result == R::Complete && upload.PageVersion() == static_cast<uint16_t>(current + 1));
        CHECK(ConfigurationReplacesChangedList(c, upload.PageVersion(), current));
    }

    // Without sounds the list is left alone, so its version is not compared,
    // but it is still sent
    config::Configuration noSounds = c;
    noSounds.sounds.clear();
    std::vector<uint8_t> bare(65535);
    bare.resize(config::Encode(noSounds, bare.data(), bare.size()));
    CHECK(!bare.empty());
    upload.Reset();
    CHECK(send(bare, static_cast<uint16_t>(current + 7)) == R::Complete);
    config::Configuration decoded;
    CHECK(config::Decode(upload.Data(), upload.Size(), decoded) == config::Error::None && decoded.sounds.empty());
    CHECK(!ConfigurationReplacesChangedList(decoded, upload.PageVersion(), current));

    // Shorter than version, start, total and one byte: BAD_PAYLOAD, and the
    // record in progress is discarded
    upload.Reset();
    {
        std::vector<uint8_t> p0 = page(current, withSounds, 0, 500);
        CHECK(upload.AcceptKeepingVersion(p0.data(), p0.size()) == R::More);
        const uint8_t shortPage[6] = {0x17, 0x5A, 0xF4, 0x01, 0, 0};
        CHECK(upload.AcceptKeepingVersion(shortPage, sizeof(shortPage)) == R::Bad);
        CHECK(upload.Size() == 0);
        std::vector<uint8_t> p1 = page(current, withSounds, 500, 500);
        CHECK(upload.AcceptKeepingVersion(p1.data(), p1.size()) == R::Bad);  // Nothing to continue
    }
    // A version 15 page (start, total, bytes) is read as having a version:
    // its start and total are taken from the wrong bytes and it is refused
    {
        std::vector<uint8_t> old = {0, 0, static_cast<uint8_t>(withSounds.size()),
                                    static_cast<uint8_t>(withSounds.size() >> 8)};
        old.insert(old.end(), withSounds.begin(), withSounds.begin() + 500);
        CHECK(upload.AcceptKeepingVersion(old.data(), old.size()) == R::Bad);
    }

    // The list version's start (Perspective::Init() gives it
    // daisy::Random::GetValue(), which returns 0 on failure)
    CHECK(SoundListVersionStart(0) == 1);
    CHECK(SoundListVersionStart(0x12345678u) == 0x5678);
    CHECK(SoundListVersionStart(5) == 5);
    CHECK(SoundListVersionStart(0xFFFF0000u) == 0);  // Not 0 from the RNG: a version like any other
}

// A configuration, encoded, for the decoder's checks
std::vector<uint8_t> Encoded(const config::Configuration& c) {
    std::vector<uint8_t> buf(65535);
    buf.resize(config::Encode(c, buf.data(), buf.size()));
    return buf;
}

// Each primitive's instance limit is its pool's size: that many claim
// buffers, one more does not, and deleting them gives the buffers back
// The characters shown, not bytes: the note values are display-font glyphs
size_t ShownLength(const EffectParameter* p) {
    char text[16] = {};
    p->GetValueAsString(text, sizeof(text));
    size_t length = 0;
    for (const char* c = text; *c; c++) length += (static_cast<unsigned char>(*c) & 0xC0) != 0x80;
    return length;
}

// Every value of every effect type fits its place on the pedal's display
void TestValuesFitDisplay() {
    for (size_t t = 0; t < PrimitiveCount(); t++) {
        Effect* e = CreatePrimitiveEffect(PrimitiveKey(t));
        e->Init(48000.0f);
        for (size_t i = 0; i < e->GetParameterCount(); i++) {
            EffectParameter* p = e->GetParameter(i);
            const bool isEnum = p->GetKind() == ParameterKind::ENUM;
            const int steps = isEnum ? static_cast<int>(p->GetMax()) : 200;
            for (int s = 0; s <= steps; s++) {
                p->SetValue(p->GetMin() + (p->GetMax() - p->GetMin()) * static_cast<float>(s) / static_cast<float>(steps));
                if (ShownLength(p) > static_cast<size_t>(kMaxValueChars)) {
                    char text[16];
                    p->GetValueAsString(text, sizeof(text));
                    std::printf("  %s, %s: \"%s\" is too long for the display\n", e->GetTypeKey(), p->GetName(), text);
                    CHECK(false);
                    break;
                }
            }
        }
        delete e;
    }
    // Short on the pedal, in full in the app
    Effect* filter = CreatePrimitiveEffect("filter");
    filter->Init(48000.0f);
    auto* type = static_cast<EnumParameter*>(filter->FindParameterById(0));
    CHECK(std::strcmp(type->GetOptionName(0), "HPF") == 0 && std::strcmp(type->GetOptionLabel(0), "High-pass") == 0);
    CHECK(std::strcmp(type->GetOptionLabel(6), "High shelf") == 0);
    char text[16];
    EffectParameter* freq = filter->FindParameterById(1);
    for (auto [value, want] : {std::pair{150.0f, "150.00"}, {999.99f, "999.99"}, {1000.0f, "1000"}, {12000.0f, "12000"}}) {
        freq->SetValue(value);
        freq->GetValueAsString(text, sizeof(text));
        CHECK(std::strcmp(text, want) == 0);
    }
    delete filter;
}

void TestInstanceLimits() {
    const char* const keys[] = {"autowah", "autowah_v2", "chorus", "compressor", "delay", "detune", "drive",
                                "filter", "flanger", "harmoniser", "mod_delay", "motor_wah", "noise_gate", "phaser", "reverb",
                                "slapback", "tone_stack", "tremolo", "twelve_string", "wah"};
    for (const char* key : keys) {
        size_t limit = PrimitiveInstanceLimit(key);
        CHECK(limit > 0);
        size_t start = ExternalBytesClaimed();
        if (limit == SIZE_MAX) {
            Effect* e = CreatePrimitiveEffect(key);
            e->Init(48000.0f);
            CHECK(ExternalBytesClaimed() == start);  // No pool
            delete e;
            continue;
        }
        std::vector<Effect*> built;
        size_t perInstance = 0;
        for (size_t i = 0; i <= limit; i++) {
            size_t before = ExternalBytesClaimed();
            Effect* e = CreatePrimitiveEffect(key);
            e->Init(48000.0f);
            built.push_back(e);
            size_t claimed = ExternalBytesClaimed() - before;
            if (i == 0) perInstance = claimed;
            if (i < limit) CHECK(claimed == perInstance && claimed > 0);
            else CHECK(claimed == 0);  // The pool is exhausted
            if ((i < limit && claimed != perInstance) || (i == limit && claimed != 0)) {
                std::printf("  %s: instance %u claimed %u bytes\n", key, static_cast<unsigned>(i + 1),
                            static_cast<unsigned>(claimed));
            }
        }
        for (Effect* e : built) delete e;
        CHECK(ExternalBytesClaimed() == start);
    }
    CHECK(PrimitiveInstanceLimit("looper") == 0);
    CHECK(PrimitiveInstanceLimit(nullptr) == 0);
}

// What PUT_CONFIGURATION checks before storing a configuration
void TestConfigurationFits() {
    char why[64] = {};
    config::Configuration c;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c);
    CHECK(ConfigurationFits(c, why, sizeof(why)));

    // 32 delays fit, 33 do not
    config::Configuration delays;
    std::strcpy(delays.name, "Delays");
    for (int i = 0; i < 33; i++) {
        config::ChainEntry e;
        std::strcpy(e.key, "delay");
        delays.chains.push_back(e);
    }
    CHECK(!ConfigurationFits(delays, why, sizeof(why)));
    CHECK(std::strstr(why, "delay") != nullptr);
    delays.chains.pop_back();
    CHECK(ConfigurationFits(delays, why, sizeof(why)));

    // Effects inside chains count too: the default already uses some
    // reverbs, inside its chains, so adding up to the pool's size refuses
    config::Configuration more = c;
    size_t added = 0;
    const size_t reverbs = PrimitiveInstanceLimit("reverb");
    while (ConfigurationFits(more, why, sizeof(why)) && added <= reverbs) {
        config::ChainEntry e;
        std::strcpy(e.key, "reverb");
        more.chains.push_back(e);
        added++;
    }
    CHECK(reverbs == 16 && added == reverbs - 8 + 1);  // The default uses 6, so 10 more fit
    CHECK(std::strstr(why, "reverb") != nullptr);

    config::Configuration unknown = c;
    std::strcpy(unknown.chains[0].key, "looper");
    CHECK(!ConfigurationFits(unknown, why, sizeof(why)));
    CHECK(std::strstr(why, "looper") != nullptr);

    config::Configuration broken = c;
    broken.chains[kSandman].recordSize = 3;  // Sandman's record, cut short
    CHECK(!ConfigurationFits(broken, why, sizeof(why)));

    config::Configuration empty;
    CHECK(!ConfigurationFits(empty, why, sizeof(why)));
}

// The page header GET_CONFIGURATION adds, as GET_SOUNDS does its version
void TestWritePage() {
    std::vector<uint8_t> record(1200);
    for (size_t i = 0; i < record.size(); i++) record[i] = static_cast<uint8_t>(i);
    uint8_t page[508];
    const uint8_t header[] = {3};
    size_t n = link::WritePage(header, 1, record.data(), record.size(), 1000, page, sizeof(page));
    CHECK(n == 7 + 200);
    CHECK(page[0] == 3 && U16At(page + 1) == 1200 && U16At(page + 3) == 1000 && U16At(page + 5) == 200);
    CHECK(page[7] == record[1000] && page[n - 1] == record[1199]);
    n = link::WritePage(header, 1, record.data(), record.size(), 0, page, sizeof(page));
    CHECK(n == sizeof(page) && U16At(page + 5) == sizeof(page) - 7);
    CHECK(link::WritePage(header, 1, record.data(), record.size(), 1201, page, sizeof(page)) == 0);
}

// Protocol version 8: the use counts GET_COSTS reports, and its encoding
void TestLimits() {
    // Uses: every primitive in key order; the default's single effects and
    // the effects inside its chains
    CHECK(PrimitiveCount() == 20);
    CHECK(std::strcmp(PrimitiveKey(0), "autowah") == 0 && PrimitiveKey(20) == nullptr);
    for (size_t t = 1; t < PrimitiveCount(); t++) CHECK(std::strcmp(PrimitiveKey(t - 1), PrimitiveKey(t)) < 0);
    config::Configuration c;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c);
    std::vector<size_t> uses(PrimitiveCount());
    char why[64] = {};
    CHECK(CountPrimitiveUses(c, uses.data(), why, sizeof(why)));
    size_t reverbs = 0, total = 0;
    for (size_t t = 0; t < uses.size(); t++) {
        CHECK(uses[t] >= 1);  // Each is listed on its own
        CHECK(uses[t] <= PrimitiveInstanceLimit(PrimitiveKey(t)));
        if (std::strcmp(PrimitiveKey(t), "reverb") == 0) reverbs = uses[t];
        total += uses[t];
    }
    CHECK(reverbs >= 2);  // Its own, and Mysterious'
    CHECK(total > 17);    // The chains' effects count too
    config::Configuration unknown = c;
    std::strcpy(unknown.chains[0].key, "looper");
    CHECK(!CountPrimitiveUses(unknown, uses.data(), why, sizeof(why)));
    CountPrimitiveUses(c, uses.data(), why, sizeof(why));

    // LIMITS
    limits::Limits l;
    l.blockUs = 1000;
    l.heapFree = 0x12345678;
    l.heapReserve = 32768;
    l.maxChains = 48;
    l.maxConfigBytes = 65516;
    uint8_t buf[508];
    CHECK(limits::WriteLimits(l, buf, sizeof(buf)) == 23);
    CHECK(U16At(buf) == 1000 && U16At(buf + 2) == 700 && U16At(buf + 4) == 850);
    CHECK(U16At(buf + 6) == 0x5678 && U16At(buf + 8) == 0x1234);
    CHECK(buf[14] == 48 && U16At(buf + 19) == 65516);
    // Protocol version 18: keep, last; every earlier field where it was
    CHECK(U16At(buf + 21) == 920 && limits::kKeepPerMille == 920);
    CHECK(limits::WriteLimits(l, buf, 22) == 0);

    // The CPU levels (protocol version 18): refuse on the first startup
    // after an upload, keep on any other; warn alike on both
    using limits::CpuCheck;
    CHECK(limits::LeaveOutPerMille(true) == 850 && limits::LeaveOutPerMille(false) == 920);
    for (bool first : {true, false}) {
        CHECK(limits::CheckChainCpu(0, first) == CpuCheck::Ok);
        CHECK(limits::CheckChainCpu(699, first) == CpuCheck::Ok);
        CHECK(limits::CheckChainCpu(700, first) == CpuCheck::Warn);
        CHECK(limits::CheckChainCpu(849, first) == CpuCheck::Warn);
        CHECK(limits::CheckChainCpu(920, first) == CpuCheck::LeftOut);
        CHECK(limits::CheckChainCpu(limits::kUnknown - 1, first) == CpuCheck::LeftOut);
    }
    CHECK(limits::CheckChainCpu(850, true) == CpuCheck::LeftOut);
    CHECK(limits::CheckChainCpu(919, true) == CpuCheck::LeftOut);
    CHECK(limits::CheckChainCpu(850, false) == CpuCheck::KeptOverRefuse);  // Kept, with a warning
    CHECK(limits::CheckChainCpu(919, false) == CpuCheck::KeptOverRefuse);

    CHECK(limits::PerMille(500, 1000.0f) == 500);
    CHECK(limits::PerMille(1, 3.0f) == 333);
    CHECK(limits::PerMille(100000, 10.0f) == limits::kUnknown - 1);
    CHECK(limits::PerMille(5, 0.0f) == limits::kUnknown);

    // COSTS: an effect type entry is 1 + key + 18 bytes, the last 4 the
    // figures on one channel (protocol version 20)
    std::vector<limits::CostEntry> types(PrimitiveCount());
    for (size_t t = 0; t < types.size(); t++) {
        types[t].key = PrimitiveKey(t);
        types[t].used = static_cast<uint8_t>(uses[t]);
        types[t].heapBytes = static_cast<uint32_t>(1000 + t);
        types[t].defaultPerMille = static_cast<uint16_t>(t);
        types[t].monoDefaultPerMille = static_cast<uint16_t>(100 + t);
        types[t].monoMaxPerMille = static_cast<uint16_t>(200 + t);
    }
    size_t n = limits::WriteCostsPage(limits::Table::EffectTypes, types.data(), types.size(), 0, buf, sizeof(buf));
    CHECK(n > 4 && buf[0] == 0 && buf[1] == types.size() && buf[2] == 0 && buf[3] > 0 && buf[3] <= types.size());
    const size_t first = buf[3];  // The rest are on the next page
    size_t pos = 4;
    for (size_t i = 0; i < buf[3]; i++) {
        const limits::CostEntry& e = types[i];
        size_t keyLen = buf[pos];
        CHECK(keyLen == std::strlen(e.key) && std::memcmp(buf + pos + 1, e.key, keyLen) == 0);
        pos += 1 + keyLen;
        CHECK(buf[pos] == e.limit && buf[pos + 1] == e.used);
        CHECK(U16At(buf + pos + 2) == e.heapBytes);
        CHECK(U16At(buf + pos + 10) == e.defaultPerMille && U16At(buf + pos + 12) == limits::kUnknown);
        CHECK(U16At(buf + pos + 14) == e.monoDefaultPerMille && U16At(buf + pos + 16) == e.monoMaxPerMille);
        pos += 18;
    }
    CHECK(pos == n);
    if (first < types.size()) {
        limits::WriteCostsPage(limits::Table::EffectTypes, types.data(), types.size(), first, buf, sizeof(buf));
        CHECK(buf[2] == first && buf[3] == types.size() - first);
        CHECK(std::memcmp(buf + 5, types[first].key, buf[4]) == 0);
    }
    // A small page stops before the entry that does not fit, and the next
    // carries on from it
    n = limits::WriteCostsPage(limits::Table::EffectTypes, types.data(), types.size(), 0, buf, 4 + 40);
    CHECK(buf[3] == 1 && n == 4 + 1 + std::strlen(types[0].key) + 18);
    CHECK(limits::WriteCostsPage(limits::Table::EffectTypes, types.data(), types.size(), types.size(), buf,
                                 sizeof(buf)) == 4);  // At the end: none
    CHECK(limits::WriteCostsPage(limits::Table::EffectTypes, types.data(), types.size(), types.size() + 1, buf,
                                 sizeof(buf)) == 0);
    CHECK(limits::WriteCostsPage(limits::Table::EffectTypes, types.data(), types.size(), 0, buf, 10) == 0);

    // Chains: 12 bytes each, so 48 take two pages
    std::vector<limits::CostEntry> chains(48);
    n = limits::WriteCostsPage(limits::Table::Chains, chains.data(), chains.size(), 0, buf, sizeof(buf));
    CHECK(buf[0] == 1 && buf[3] == 42 && n == 4 + 42 * 12);
    n = limits::WriteCostsPage(limits::Table::Chains, chains.data(), chains.size(), 42, buf, sizeof(buf));
    CHECK(buf[2] == 42 && buf[3] == 6 && n == 4 + 6 * 12);
}

// ---- Split blocks (protocol version 20) with the real effects ----------------

constexpr size_t kSplitBlock = 48;

// Plucks with silence between them, for gates and envelopes
std::vector<float> SplitSignal(size_t samples, float hz) {
    std::vector<float> x(samples);
    for (size_t i = 0; i < samples; i++) {
        float env = 0.6f * std::exp(-static_cast<float>(i % 9600) / 1500.0f);
        x[i] = env * std::sin(6.2831853f * hz * static_cast<float>(i) / 48000.0f);
    }
    return x;
}

// Each effect type on each side of a split sounds exactly as it does alone in
// mono, whatever the other side does: the sides share nothing. On one channel
// (the amp build) the output is their average.
void TestSplitWithRealEffects() {
    const size_t samples = kSplitBlock * 500;
    const std::vector<float> inL = SplitSignal(samples, 110.0f), inR = SplitSignal(samples, 311.0f);
    // The key input a gate follows is the pedal's left input, on both sides
    auto alone = [&](const char* key, const std::vector<float>& in) {
        std::vector<float> out(samples);
        Effect* e = CreatePrimitiveEffect(key);
        e->Init(48000.0f);
        e->OnSelected();
        e->Update();
        for (size_t p = 0; p < samples; p += kSplitBlock) {
            e->SetKeyInput(&inL[p], kSplitBlock);
            e->Process(&in[p], &out[p], kSplitBlock);
        }
        delete e;
        return out;
    };
    for (size_t t = 0; t < PrimitiveCount(); t++) {
        const char* key = PrimitiveKey(t);
        const std::vector<float> wantL = alone(key, inL), wantR = alone(key, inR), wantMono = alone(key, inL);
        chain::Spec s;
        std::strcpy(s.key, "sides");
        std::strcpy(s.name, "Sides");
        s.nodes.resize(3);
        s.nodes[0].kind = chain::NodeKind::Split;
        for (size_t n = 1; n < 3; n++) {
            s.nodes[n].kind = chain::NodeKind::Effect;
            s.nodes[n].parent = 0;
            std::strcpy(s.nodes[n].key, key);
        }
        for (bool mono : {false, true}) {
            ChainEffect split(s, CreatePrimitiveEffect);
            split.Init(48000.0f);
            CHECK(split.IsValid());
            split.OnSelected();
            split.Update();
            float worst = 0.0f, peak = 0.0f;
            std::vector<float> l(kSplitBlock), r(kSplitBlock);
            for (size_t p = 0; p < samples; p += kSplitBlock) {
                split.SetKeyInput(&inL[p], kSplitBlock);
                if (mono) split.Process(&inL[p], l.data(), kSplitBlock);
                else split.ProcessStereo(&inL[p], &inR[p], l.data(), r.data(), kSplitBlock);
                for (size_t i = 0; i < kSplitBlock; i++) {
                    // Both sides are the same effect at the same settings on
                    // the same input, so their average is either
                    worst = std::fmax(worst, std::fabs(l[i] - (mono ? wantMono : wantL)[p + i]));
                    if (!mono) worst = std::fmax(worst, std::fabs(r[i] - wantR[p + i]));
                    peak = std::fmax(peak, std::fabs(l[i]));
                }
            }
            if (!(worst <= 1e-6f) || !(peak > 0.0f)) {
                std::printf("  split of %s (%s): differs by %g, peak %g\n", key, mono ? "mono" : "stereo", worst, peak);
            }
            CHECK(worst <= 1e-6f && peak > 0.0f);
        }
    }
}

// The example in docs/design/chain-json.md as chainc.py compiles it: the
// record decodes to the tree it describes, encodes back to the same bytes and
// builds from the real effects
void TestSplitExample() {
    const uint8_t record[] = {
        0x01, 0x08, 't', 'w', 'o', '_', 'a', 'm', 'p', 's', 0x08, 'T', 'w', 'o', ' ', 'A', 'm', 'p', 's',
        0x01, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x07, 0x01, 0xFF, 0x00, 0x00, 0x05, 'd', 'r', 'i', 'v', 'e',
        0x03, 0x00, 0x00, 0x02, 0x05, 'd', 'e', 'l', 'a', 'y', 0x01, 0x02, 0x00, 0x04, 0x06, 'c', 'h', 'o', 'r', 'u', 's',
        0x00, 0x04, 0x06, 'r', 'e', 'v', 'e', 'r', 'b', 0x01, 0x02, 0x91, 0xCD, 0xCC, 0x4C, 0x3F, 0x00, 0x00};
    chain::Spec s;
    CHECK(chain::Decode(record, sizeof(record), s) == chain::Error::None);
    CHECK(s.nodes.size() == 7 && s.nodes[2].kind == chain::NodeKind::Split && s.nodes[4].parent == 2);
    uint8_t back[sizeof(record) + 8];
    CHECK(chain::Encode(s, back, sizeof(back)) == sizeof(record) && std::memcmp(back, record, sizeof(record)) == 0);
    ChainEffect* built = CreateChain(record, sizeof(record));
    CHECK(built != nullptr);
    if (!built) return;
    built->Init(48000.0f);
    CHECK(built->IsValid());
    built->OnSelected();
    built->Update();
    const std::vector<float> in = SplitSignal(4800, 196.0f);
    float peakL = 0.0f, peakR = 0.0f, apart = 0.0f;
    std::vector<float> l(kSplitBlock), r(kSplitBlock);
    for (size_t p = 0; p < in.size(); p += kSplitBlock) {
        built->ProcessStereo(&in[p], &in[p], l.data(), r.data(), kSplitBlock);
        for (size_t i = 0; i < kSplitBlock; i++) {
            peakL = std::fmax(peakL, std::fabs(l[i]));
            peakR = std::fmax(peakR, std::fabs(r[i]));
            apart = std::fmax(apart, std::fabs(l[i] - r[i]));
        }
    }
    CHECK(peakL > 0.01f && peakR > 0.01f && apart > 0.01f);
    delete built;
}

// The same effect more than once in a chain: three delays in parallel, each
// with its own buffers, its own parameters and its own echo, built from a
// record as the pedal builds a configuration's chains
void TestThreeDelays() {
    chain::Spec s;
    std::snprintf(s.key, sizeof(s.key), "three_delays");
    std::snprintf(s.name, sizeof(s.name), "Three Delays");
    s.nodes.resize(4);
    s.nodes[0].kind = chain::NodeKind::Parallel;
    for (uint8_t n = 1; n <= 3; n++) {
        s.nodes[n].kind = chain::NodeKind::Effect;
        s.nodes[n].parent = 0;
        std::snprintf(s.nodes[n].key, sizeof(s.nodes[n].key), "delay");
        s.fixed.push_back({n, 0, 1.0f});  // Mix: all wet
        s.fixed.push_back({n, 1, 0.0f});  // Feedback: one echo each
        s.fixed.push_back({0, static_cast<uint8_t>(BlockEffect::kBranchWetOnlyId + n - 1), 1.0f});
        chain::Control time;
        time.id = static_cast<uint8_t>(n - 1);
        time.min = 10.0f;
        time.max = 2000.0f;
        time.def = 500.0f;
        std::snprintf(time.name, sizeof(time.name), "Time %u", static_cast<unsigned>(n));
        s.controls.push_back(time);
        chain::Mapping m;
        m.control = time.id;
        m.node = n;
        m.id = 3;  // The delay's Time
        s.mappings.push_back(m);
    }
    s.fixed.push_back({0, BlockEffect::kDryLevelId, 0.0f});
    std::vector<uint8_t> record(4096);
    record.resize(chain::Encode(s, record.data(), record.size()));
    CHECK(!record.empty());

    size_t perDelay = 0;
    {
        size_t before = ExternalBytesClaimed();
        Effect* one = CreatePrimitiveEffect("delay");
        one->Init(48000.0f);
        perDelay = ExternalBytesClaimed() - before;
        delete one;
    }
    size_t before = ExternalBytesClaimed();
    ChainEffect* chain = CreateChain(record.data(), record.size());
    CHECK(chain != nullptr);
    if (!chain) return;
    chain->Init(48000.0f);
    CHECK(chain->IsValid());
    CHECK(perDelay > 0 && ExternalBytesClaimed() - before == 3 * perDelay);  // Three sets of buffers

    // Each time control sets its own delay
    const float times[] = {10.0f, 20.0f, 30.0f};
    for (uint8_t n = 0; n < 3; n++) chain->FindParameterById(n)->SetValue(times[n]);
    chain->Update();
    for (uint8_t n = 1; n <= 3; n++) {
        Effect* d = chain->GetNode(n);
        CHECK(d && std::strcmp(d->GetTypeKey(), "delay") == 0);
        CHECK(d->FindParameterById(3)->GetValue() == times[n - 1]);
        CHECK(d->FindParameterById(0)->GetValue() == 1.0f && d->FindParameterById(1)->GetValue() == 0.0f);
    }
    CHECK(chain->GetNode(1) != chain->GetNode(2) && chain->GetNode(2) != chain->GetNode(3));

    // An impulse comes out three times, at 10, 20 and 30 ms. A second of
    // silence first lets any smoothing of the delay times settle.
    chain->OnSelected();
    std::vector<float> in(48), out(48), heard;
    for (int b = 0; b < 1000; b++) chain->Process(in.data(), out.data(), in.size());
    for (int b = 0; b < 40; b++) {
        std::fill(in.begin(), in.end(), 0.0f);
        if (b == 0) in[0] = 1.0f;
        chain->Process(in.data(), out.data(), in.size());
        heard.insert(heard.end(), out.begin(), out.end());
    }
    float loudest = 0.0f;
    for (float v : heard) loudest = std::fmax(loudest, std::fabs(v));
    std::vector<size_t> echoes;
    for (size_t i = 1; i + 1 < heard.size(); i++) {
        float v = std::fabs(heard[i]);
        if (v > 0.3f * loudest && v >= std::fabs(heard[i - 1]) && v > std::fabs(heard[i + 1])) echoes.push_back(i);
    }
    CHECK(loudest > 0.1f);
    CHECK(echoes.size() == 3);
    const size_t expected[] = {480, 960, 1440};
    for (size_t e = 0; e < echoes.size() && e < 3; e++) {
        CHECK(echoes[e] + 2 >= expected[e] && echoes[e] <= expected[e] + 2);
    }
    if (echoes.size() != 3) {
        std::printf("  echoes at");
        for (size_t e : echoes) std::printf(" %u", static_cast<unsigned>(e));
        std::printf(" (loudest %.3f)\n", static_cast<double>(loudest));
    }

    // A sound keeps each delay's time apart
    config::Sound sound;
    CaptureSound(chain, sound);
    for (uint8_t n = 0; n < 3; n++) chain->FindParameterById(n)->SetValue(500.0f);
    ApplySound(sound, chain);
    chain->Update();
    for (uint8_t n = 1; n <= 3; n++) CHECK(chain->GetNode(n)->FindParameterById(3)->GetValue() == times[n - 1]);

    delete chain;
    CHECK(ExternalBytesClaimed() == before);
}

// Starting values (chain record format 2, protocol version 10): an editable
// inner parameter's default in the chain, which sounds and the app follow
void TestStartValues() {
    chain::Spec one;
    std::snprintf(one.key, sizeof(one.key), "start_delay");
    std::snprintf(one.name, sizeof(one.name), "Start Delay");
    one.nodes.resize(2);
    one.nodes[0].kind = chain::NodeKind::Series;
    one.nodes[1].kind = chain::NodeKind::Effect;
    one.nodes[1].parent = 0;
    std::snprintf(one.nodes[1].key, sizeof(one.nodes[1].key), "delay");
    chain::Control time;
    time.id = 0;
    time.min = 10.0f;
    time.max = 2000.0f;
    time.def = 500.0f;
    std::snprintf(time.name, sizeof(time.name), "Time");
    one.controls.push_back(time);
    chain::Mapping toTime;
    toTime.control = 0;
    toTime.node = 1;
    toTime.id = 3;
    one.mappings.push_back(toTime);

    // Without starting values the record stays format 1
    std::vector<uint8_t> plain(1024);
    plain.resize(chain::Encode(one, plain.data(), plain.size()));
    CHECK(!plain.empty() && plain[0] == chain::kFormatPlain);

    chain::Spec started = one;
    started.starts = {{1, 0, 0.3f}, {1, 1, 0.3f}};  // Mix and feedback
    std::vector<uint8_t> record(1024);
    record.resize(chain::Encode(started, record.data(), record.size()));
    CHECK(record.size() == plain.size() + 1 + 2 * 6 && record[0] == chain::kFormat);
    static chain::Spec back;
    CHECK(chain::Decode(record.data(), record.size(), back) == chain::Error::None);
    CHECK(back.starts.size() == 2 && back.starts[1].id == 1 && back.starts[1].value == 0.3f);
    std::vector<uint8_t> again(1024);
    again.resize(chain::Encode(back, again.data(), again.size()));
    CHECK(again == record);
    CHECK(chain::Decode(record.data(), record.size() - 1, back) == chain::Error::Truncated);
    std::vector<uint8_t> noStarts = plain;
    noStarts[0] = chain::kFormat;  // Format 2 needs the start count
    CHECK(chain::Decode(noStarts.data(), noStarts.size(), back) == chain::Error::Truncated);

    // What the record refuses
    auto refused = [&](chain::Fixed start, bool alsoFixed) {
        chain::Spec bad = one;
        bad.starts = {start};
        if (alsoFixed) bad.fixed = {start};
        return chain::Validate(bad);
    };
    CHECK(refused({0, 128, 0.0f}, false) == chain::Error::BadReference);  // Node 0
    CHECK(refused({2, 0, 0.0f}, false) == chain::Error::BadReference);    // No such node
    CHECK(refused({1, 1, std::numeric_limits<float>::infinity()}, false) == chain::Error::BadControl);
    CHECK(refused({1, 1, 0.3f}, true) == chain::Error::BadControl);       // Also fixed
    {
        chain::Spec twice = one;
        twice.starts = {{1, 1, 0.3f}, {1, 1, 0.4f}};
        CHECK(chain::Validate(twice) == chain::Error::BadControl);
    }

    // Built: the starting values are the delay's values and defaults
    std::vector<Effect*> effects;
    Effect* chainEffect = CreateChain(record.data(), record.size());
    CHECK(chainEffect != nullptr);
    if (!chainEffect) return;
    chainEffect->Init(48000.0f);
    effects.push_back(chainEffect);
    CHECK(static_cast<ChainEffect*>(chainEffect)->IsValid());
    Effect* delay = static_cast<ChainEffect*>(chainEffect)->GetNode(1);
    EffectParameter* mix = delay->FindParameterById(0);
    EffectParameter* feedback = delay->FindParameterById(1);
    CHECK(mix->GetValue() == 0.3f && mix->GetDefault() == 0.3f);
    CHECK(feedback->GetValue() == 0.3f && feedback->GetDefault() == 0.3f);
    CHECK(IsEditableInner(mix) && IsEditableInner(feedback));

    // A sound with no values plays the starting values, and a sound saved at
    // them holds no inner values
    config::Sound plainSound;
    std::strcpy(plainSound.chain, "start_delay");
    mix->SetValue(0.9f);
    CHECK(SoundDiffers(plainSound, chainEffect, nullptr));
    ApplySound(plainSound, chainEffect);
    CHECK(mix->GetValue() == 0.3f && feedback->GetValue() == 0.3f);
    CHECK(!SoundDiffers(plainSound, chainEffect, nullptr));
    config::Sound captured;
    CaptureSound(chainEffect, captured);
    for (const config::SoundValue& v : captured.values) CHECK(v.node == 0);
    // Moving one away from its starting value saves it
    feedback->SetValue(0.7f);
    CHECK(SoundDiffers(plainSound, chainEffect, nullptr));
    config::Sound washy;
    CaptureSound(chainEffect, washy);
    CHECK(washy.values.size() == captured.values.size() + 1);
    CHECK(washy.values.back().node == 1 && washy.values.back().id == 1 && washy.values.back().value == 0.7f);
    CHECK(CheckSound(washy, effects) == SoundCheck::Ok);
    ApplySound(plainSound, chainEffect);
    CHECK(feedback->GetValue() == 0.3f);
    ApplySound(washy, chainEffect);
    CHECK(feedback->GetValue() == 0.7f && mix->GetValue() == 0.3f);

    // A starting value on what the chain sets, or one the parameter cannot
    // take, builds the chain invalid
    auto builds = [&](chain::Fixed start) {
        chain::Spec spec = one;
        spec.starts = {start};
        std::vector<uint8_t> r(1024);
        r.resize(chain::Encode(spec, r.data(), r.size()));
        Effect* e = CreateChain(r.data(), r.size());
        if (!e) return false;
        e->Init(48000.0f);
        bool valid = static_cast<ChainEffect*>(e)->IsValid();
        if (!valid) std::printf("  refused as expected: %s\n", static_cast<ChainEffect*>(e)->GetError());
        delete e;
        return valid;
    };
    CHECK(builds({1, 0, 0.6f}));
    CHECK(!builds({1, 3, 300.0f}));   // Mapped: the chain sets it
    CHECK(!builds({1, delay->GetTempoParameter()->GetId(), 100.0f}));  // Tap tempo sets it
    CHECK(!builds({1, 0, 1.5f}));     // Above the range
    CHECK(!builds({1, 2, 2.5f}));     // Enum not whole
    CHECK(!builds({1, 120, 0.0f}));   // No such parameter

    for (Effect* e : effects) delete e;
}

// A chain's inner parameters (protocol version 9): those the chain sets are
// not editable; the others are saved in sounds where changed, applied with
// every sound, and checked when a list arrives
void TestInnerParameters() {
    config::Configuration c;
    config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), c);
    std::vector<Effect*> effects;
    PopulateEffects(&effects, 48000.0f, c, nullptr);

    // Every factory chain: fixed and mapped targets and tempo parameters are
    // not editable, nor are blocks' settings
    static chain::Spec spec;
    size_t editableTotal = 0;
    for (size_t i = 0; i < c.chains.size(); i++) {
        const config::ChainEntry& entry = c.chains[i];
        Effect* effect = effects[i];
        size_t editable = 0;
        ForEachInnerParameter(effect, [&](uint8_t node, EffectParameter* p) {
            CHECK(node > 0 && !p->IsInternal());
            CHECK(FindInnerParameter(effect, node, p->GetId()) == p);
            editable++;
        });
        if (entry.kind == config::ChainKind::Effect) {
            CHECK(editable == 0);  // A single effect has no inner parameters
            continue;
        }
        CHECK(chain::Decode(entry.record, entry.recordSize, spec) == chain::Error::None);
        for (const chain::Fixed& f : spec.fixed) {
            if (f.node != 0) CHECK(!IsEditableInner(FindInnerParameter(effect, f.node, f.id)));
        }
        for (const chain::Mapping& m : spec.mappings) {
            if (m.node != 0) CHECK(!IsEditableInner(FindInnerParameter(effect, m.node, m.id)));
        }
        auto* chainEffect = static_cast<ChainEffect*>(effect);
        for (uint8_t n = 1; chainEffect->GetNode(n); n++) {
            EffectParameter* tempo = chainEffect->GetNode(n)->GetTempoParameter();
            if (tempo) CHECK(!IsEditableInner(tempo));
        }
        std::printf("  %s: %u editable inner parameters\n", entry.key, static_cast<unsigned>(editable));
        editableTotal += editable;
    }
    CHECK(editableTotal > 0);
    CHECK(FindInnerParameter(effects[kSandman], 0, 0) == nullptr);   // Node 0 is not inner
    CHECK(FindInnerParameter(effects[kSandman], 40, 0) == nullptr);  // No such node

    // A chain that maps only a delay's time: its mix, feedback and the rest
    // are editable; its time and tempo are not
    chain::Spec one;
    std::snprintf(one.key, sizeof(one.key), "one_delay");
    std::snprintf(one.name, sizeof(one.name), "One Delay");
    one.nodes.resize(2);
    one.nodes[0].kind = chain::NodeKind::Series;
    one.nodes[1].kind = chain::NodeKind::Effect;
    one.nodes[1].parent = 0;
    std::snprintf(one.nodes[1].key, sizeof(one.nodes[1].key), "delay");
    chain::Control time;
    time.id = 0;
    time.min = 10.0f;
    time.max = 2000.0f;
    time.def = 500.0f;
    std::snprintf(time.name, sizeof(time.name), "Time");
    one.controls.push_back(time);
    chain::Mapping toTime;
    toTime.control = 0;
    toTime.node = 1;
    toTime.id = 3;
    one.mappings.push_back(toTime);
    std::vector<uint8_t> record(1024);
    record.resize(chain::Encode(one, record.data(), record.size()));
    Effect* oneDelay = CreateChain(record.data(), record.size());
    CHECK(oneDelay != nullptr);
    if (!oneDelay) return;
    oneDelay->Init(48000.0f);
    effects.push_back(oneDelay);  // So sounds find it, and deleted with the rest
    {
        Effect* delay = static_cast<ChainEffect*>(oneDelay)->GetNode(1);
        CHECK(!IsEditableInner(delay->FindParameterById(3)));  // Mapped
        CHECK(!IsEditableInner(delay->GetTempoParameter()));   // Tap tempo
        CHECK(IsEditableInner(delay->FindParameterById(0)) && IsEditableInner(delay->FindParameterById(1)));
        size_t editable = 0;
        ForEachInnerParameter(oneDelay, [&](uint8_t, EffectParameter*) { editable++; });
        CHECK(editable == delay->GetParameterCount() - 2);
    }
    uint8_t node = 0;
    EffectParameter* inner = nullptr;
    ForEachInnerParameter(oneDelay, [&](uint8_t n, EffectParameter* p) {
        if (!inner && p->GetKind() == ParameterKind::VALUE) {
            node = n;
            inner = p;
        }
    });
    CHECK(inner != nullptr);
    if (!inner) return;
    size_t own = 0;
    for (size_t i = 0; i < oneDelay->GetParameterCount(); i++) own += oneDelay->GetParameter(i)->IsInternal() ? 0 : 1;
    config::Sound plain;
    CHECK(CaptureSound(oneDelay, plain) == 0);
    CHECK(plain.values.size() == own);  // At its defaults: node 0 only

    float changed = inner->GetDefault() == inner->GetMax() ? inner->GetMin() : inner->GetMax();
    inner->SetValue(changed);
    CHECK(SoundDiffers(plain, oneDelay, nullptr));  // An inner edit counts as an edit
    config::Sound tuned;
    CHECK(CaptureSound(oneDelay, tuned) == 0);
    CHECK(tuned.values.size() == own + 1);
    CHECK(tuned.values.back().node == node && tuned.values.back().id == inner->GetId());
    CHECK(tuned.values.back().value == changed);
    CHECK(!SoundDiffers(tuned, oneDelay, nullptr));
    CHECK(CheckSound(tuned, effects) == SoundCheck::Ok);

    // Applying a sound without it returns it to its default; with it, sets it
    ApplySound(plain, oneDelay);
    CHECK(inner->GetValue() == inner->GetDefault());
    CHECK(!SoundDiffers(plain, oneDelay, nullptr));
    ApplySound(tuned, oneDelay);
    CHECK(inner->GetValue() == changed);

    // Checks: a value the chain sets, an unknown node or ID, out of range
    config::Sound bad = plain;
    bad.values.push_back({node, inner->GetId(), inner->GetMax() + 1.0f});
    CHECK(CheckSound(bad, effects) == SoundCheck::BadValue);
    bad = plain;
    bad.values.push_back({40, 0, 0.0f});
    CHECK(CheckSound(bad, effects) == SoundCheck::BadValue);
    bad = plain;
    bad.values.push_back({node, 120, 0.0f});
    CHECK(CheckSound(bad, effects) == SoundCheck::BadValue);
    CHECK(chain::Decode(record.data(), record.size(), spec) == chain::Error::None);
    const chain::Mapping* mapped = nullptr;
    for (const chain::Mapping& m : spec.mappings) {
        if (m.node != 0 && !mapped) mapped = &m;
    }
    CHECK(mapped != nullptr);
    if (mapped) {
        EffectParameter* target = FindInnerParameter(oneDelay, mapped->node, mapped->id);
        bad = plain;
        bad.values.push_back({mapped->node, mapped->id, target->GetDefault()});
        CHECK(CheckSound(bad, effects) == SoundCheck::BadValue);
    }
    std::vector<config::Sound> list = {plain, tuned};
    CHECK(FindUnfitSound(list, effects) == -1);
    list.push_back(bad);
    CHECK(FindUnfitSound(list, effects) == 2);

    // Mysterious, the largest chain: every editable inner parameter changed
    // still fits in a sound, or the rest are counted as dropped
    Effect* mysterious = effects[c.FindChain("mysterious")];
    size_t count = 0;
    ForEachInnerParameter(mysterious, [&](uint8_t, EffectParameter* p) {
        p->SetValue(p->GetDefault() == p->GetMax() ? p->GetMin() : p->GetMax());
        if (p->GetValue() != p->GetDefault()) count++;
    });
    own = 0;
    for (size_t i = 0; i < mysterious->GetParameterCount(); i++) own += mysterious->GetParameter(i)->IsInternal() ? 0 : 1;
    config::Sound all;
    size_t dropped = CaptureSound(mysterious, all);
    CHECK(all.values.size() <= config::kMaxValues);
    CHECK(all.values.size() + dropped == own + count);
    std::printf("  mysterious: %u own and %u changed inner values, %u dropped\n", static_cast<unsigned>(own),
                static_cast<unsigned>(count), static_cast<unsigned>(dropped));

    for (Effect* e : effects) delete e;
}

// The settings record: as Perspective's constructor builds the settings,
// stereo the first four, amp all seven
std::vector<EffectParameter*> MakeSettings(bool amp) {
    static const char* kModes[] = {"Bass", "Snare", "High", "Click"};
    static const char* kBypass[] = {"Pass", "True"};
    std::vector<EffectParameter*> s = {new ValueParameter("E1 Tuner Ref", 420.0f, 460.0f, 440.0f, 2),
                                       new ValueParameter("K1 Met Vol", 0.0f, 1.0f, 0.7f, 0),
                                       new EnumParameter("K2 Met Mode", kModes, 4, 0, 1),
                                       new EnumParameter("E2 Bypass", kBypass, 2, 0, 3)};
    if (amp) {
        s.push_back(new ValueParameter("K3 Cab Roll", 2500.0f, 7000.0f, 4200.0f, 4));
        s.push_back(new ValueParameter("K4 Cab Pres", -6.0f, 9.0f, 4.0f, 5));
        s.push_back(new ValueParameter("K5 Cab Vol", -12.0f, 12.0f, 0.0f, 6));
    }
    for (size_t i = 0; i < s.size(); i++) s[i]->SetId(static_cast<uint8_t>(i));
    return s;
}

void TestGlobalSettings() {
    std::vector<EffectParameter*> amp = MakeSettings(true), stereo = MakeSettings(false);
    amp[0]->SetValue(432.0f);
    amp[1]->SetValue(0.25f);
    amp[2]->SetValue(3.0f);
    amp[3]->SetValue(1.0f);
    amp[4]->SetValue(5000.0f);
    amp[5]->SetValue(-2.0f);
    amp[6]->SetValue(3.5f);
    uint8_t buf[64];
    size_t len = settings::Encode(amp, buf, sizeof(buf));
    CHECK(len == 2 + 7 * 5 && buf[0] == settings::kFormat && buf[1] == 7);
    CHECK(settings::Encode(amp, buf, len - 1) == 0);

    // Round trip, onto settings at their defaults
    std::vector<EffectParameter*> back = MakeSettings(true);
    CHECK(settings::Apply(buf, len, back));
    for (size_t i = 0; i < back.size(); i++) CHECK(back[i]->GetValue() == amp[i]->GetValue());

    // An amp record on a stereo pedal sets the four it has; a stereo record
    // on an amp pedal leaves the cab at its defaults
    CHECK(settings::Apply(buf, len, stereo));
    for (size_t i = 0; i < stereo.size(); i++) CHECK(stereo[i]->GetValue() == amp[i]->GetValue());
    uint8_t small[64];
    size_t smallLen = settings::Encode(stereo, small, sizeof(small));
    CHECK(smallLen == 2 + 4 * 5);
    std::vector<EffectParameter*> fresh = MakeSettings(true);
    CHECK(settings::Apply(small, smallLen, fresh));
    CHECK(fresh[0]->GetValue() == 432.0f && fresh[3]->GetValue() == 1.0f);
    CHECK(fresh[4]->GetValue() == 4200.0f && fresh[5]->GetValue() == 4.0f && fresh[6]->GetValue() == 0.0f);

    // Unknown IDs are ignored, values clamped, enums rounded, non-finite
    // values skipped
    auto put = [](uint8_t* p, uint8_t id, float v) {
        p[0] = id;
        std::memcpy(p + 1, &v, sizeof(v));
    };
    uint8_t odd[2 + 5 * 5] = {settings::kFormat, 5};
    put(odd + 2, 40, 1.0f);
    put(odd + 7, 0, 999.0f);
    put(odd + 12, 2, 1.6f);
    put(odd + 17, 1, std::nanf(""));
    put(odd + 22, 6, -50.0f);
    std::vector<EffectParameter*> clamped = MakeSettings(true);
    CHECK(settings::Apply(odd, sizeof(odd), clamped));
    CHECK(clamped[0]->GetValue() == 460.0f && clamped[2]->GetValue() == 2.0f);
    CHECK(clamped[1]->GetValue() == 0.7f && clamped[6]->GetValue() == -12.0f);

    // Not a record this firmware reads: nothing changes
    std::vector<EffectParameter*> untouched = MakeSettings(true);
    uint8_t wrongFormat[sizeof(odd)];
    std::memcpy(wrongFormat, odd, sizeof(odd));
    wrongFormat[0] = 2;
    CHECK(!settings::Apply(wrongFormat, sizeof(wrongFormat), untouched));
    CHECK(!settings::Apply(odd, sizeof(odd) - 1, untouched));
    CHECK(!settings::Apply(odd, 1, untouched));
    CHECK(untouched[0]->GetValue() == 440.0f);

    for (auto* list : {&amp, &stereo, &back, &fresh, &clamped, &untouched}) {
        for (EffectParameter* p : *list) delete p;
    }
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

// Protocol version 11: settings by ID for the app, expression pedal
// calibration and writes held for a quiet moment
void TestSettingsLink() {
    // The settings as the pedal makes them, with the four added in version 11
    std::vector<EffectParameter*> list = MakeSettings(true);
    auto* startOn = new EnumParameter("E2 Btn Start", {"First", "Last"}, 0, 7);
    startOn->SetId(settings::kIdStartOn);
    auto* last = new IntegerParameter("Last Sound", 0, 63, 0, -1);
    last->SetInternal(true);
    last->SetId(settings::kIdLastSound);
    auto* heel = new ValueParameter("Exp Heel", 0.0f, 1.0f, settings::kDefaultExpHeel, -1);
    heel->SetId(settings::kIdExpHeel);
    auto* toe = new ValueParameter("Exp Toe", 0.0f, 1.0f, settings::kDefaultExpToe, -1);
    toe->SetId(settings::kIdExpToe);
    for (EffectParameter* p : {static_cast<EffectParameter*>(startOn), static_cast<EffectParameter*>(last),
                               static_cast<EffectParameter*>(heel), static_cast<EffectParameter*>(toe)}) {
        list.push_back(p);
    }
    CHECK(settings::Find(list, settings::kIdExpToe) == toe);
    CHECK(settings::Find(list, settings::kIdCabLevel) == list[6]);
    CHECK(settings::Find(list, 99) == nullptr);

    // The record keeps them all, the internal one too; an older record
    // leaves the new ones at their defaults
    startOn->SetValue(1.0f);
    last->SetValue(12.0f);
    heel->SetValue(0.12f);
    toe->SetValue(0.88f);
    uint8_t record[128];
    size_t len = settings::Encode(list, record, sizeof(record));
    CHECK(len == 2 + 11 * 5);
    std::vector<EffectParameter*> back = MakeSettings(true);
    auto* last2 = new IntegerParameter("Last Sound", 0, 63, 0, -1);
    last2->SetId(settings::kIdLastSound);
    back.push_back(last2);
    CHECK(settings::Apply(record, len, back));
    CHECK(last2->GetValue() == 12.0f);

    // SETTINGS pages: internal settings are left out
    uint8_t page[link::kMaxPayload];
    size_t n = describe::WriteSettings(list, 0, page, sizeof(page));
    CHECK(n > 3 && page[0] == 10 && page[1] == 0 && page[2] >= 1);
    size_t got = 0, start = 0;
    bool sawLast = false, sawToe = false;
    while (start < 10) {
        n = describe::WriteSettings(list, static_cast<uint8_t>(start), page, sizeof(page));
        CHECK(n > 0);
        if (n == 0) break;
        uint8_t count = page[2];
        size_t pos = 3;
        for (uint8_t i = 0; i < count; i++) {
            CHECK(page[pos] == 2);  // Parameter record
            uint8_t id = page[pos + 3];
            sawLast = sawLast || id == settings::kIdLastSound;
            sawToe = sawToe || id == settings::kIdExpToe;
            pos += 2 + page[pos + 1];
        }
        CHECK(pos == n);
        got += count;
        start += count;
    }
    CHECK(got == 10 && !sawLast && sawToe);
    CHECK(describe::WriteSettings(list, 11, page, sizeof(page)) == 0);  // Past the end

    // Expression pedal ranges and sweeps
    CHECK(settings::ExpRangeUsable(settings::kDefaultExpHeel, settings::kDefaultExpToe));
    CHECK(settings::ExpRangeUsable(0.1f, 0.3f));
    CHECK(!settings::ExpRangeUsable(0.1f, 0.29f));   // Under the minimum span
    CHECK(!settings::ExpRangeUsable(0.8f, 0.2f));    // Reversed
    CHECK(!settings::ExpRangeUsable(-0.1f, 0.5f));
    CHECK(!settings::ExpRangeUsable(0.2f, std::nanf("")));
    settings::ExpSweep sweep;
    float h = -1.0f, t = -1.0f;
    CHECK(!sweep.Result(h, t) && h == -1.0f);  // Nothing yet
    for (float r : {0.5f, 0.31f, 0.27f, 0.6f, 0.93f, 0.91f, std::nanf("")}) sweep.Add(r);
    CHECK(sweep.Low() == 0.27f && sweep.High() == 0.93f);
    CHECK(sweep.Result(h, t));
    CHECK(std::fabs(h - 0.29f) < 1e-6f && std::fabs(t - 0.91f) < 1e-6f);
    sweep.Reset();
    for (float r : {0.40f, 0.55f, 0.62f}) sweep.Add(r);  // Too short once trimmed
    CHECK(!sweep.Result(h, t) && std::fabs(h - 0.29f) < 1e-6f);

    // A write waits until it is due and the pedal has been quiet for a second
    settings::QuietWrite w;
    CHECK(!w.Ready(0));
    w.Want(5000);
    CHECK(w.Wanted());
    w.Listen(100, 0.5f);            // Playing
    w.Listen(4500, 0.0005f);        // Quiet from 4.5 s
    CHECK(!w.Ready(4900));          // Not due
    CHECK(!w.Ready(5200));          // Due, but quiet for only 0.7 s
    w.Listen(5300, 0.0f);
    CHECK(w.Ready(5500));           // Quiet for a second
    CHECK(!w.Wanted() && !w.Ready(5600));  // Once
    w.Want(6000);
    w.Listen(6500, 0.002f);         // A note
    w.Listen(6600, 0.0f);
    CHECK(!w.Ready(7000));
    CHECK(w.Ready(7600));
    w.Want(8000);
    w.Want(9000);                   // A later want moves it
    CHECK(!w.Ready(8800));
    CHECK(w.Ready(9000));
    w.Want(10000);
    w.Cancel();
    CHECK(!w.Ready(20000));

    for (EffectParameter* p : list) delete p;
    for (EffectParameter* p : back) delete p;
}

// Every primitive is described by key (DESCRIBE_TYPE) as EffectBuilder
// captures it at startup: in the arena, with room to spare, giving the
// records EFFECT_DESCRIPTION gives for a fresh instance except that every
// value is its default, in pages that a TYPE_DESCRIPTION reply holds
void TestTypeDescriptions() {
    std::vector<uint8_t> arena(describe::kTypeDescriptionBytes);
    describe::TypeDescriptions types(arena.data(), arena.size());
    types.Reset(PrimitiveCount());
    for (size_t t = 0; t < PrimitiveCount(); t++) {
        Effect* e = CreatePrimitiveEffect(PrimitiveKey(t));
        e->Init(48000.0f);
        CHECK(types.Capture(t, e));
        delete e;
    }
    std::printf("  type descriptions: %u of %u bytes\n", static_cast<unsigned>(types.Used()),
                static_cast<unsigned>(arena.size()));
    CHECK(types.Used() * 4 <= arena.size() * 3);  // A quarter to spare for new types

    uint8_t page[link::kMaxPayload];
    for (size_t t = 0; t < PrimitiveCount(); t++) {
        const char* key = PrimitiveKey(t);
        CHECK(types.Captured(t));
        // The records of a fresh instance, as EFFECT_DESCRIPTION pages them
        Effect* fresh = CreatePrimitiveEffect(key);
        fresh->Init(48000.0f);
        std::vector<uint8_t> expected;
        uint16_t total = 0;
        for (uint16_t start = 0;;) {
            size_t n = describe::WriteDescription(fresh, 0, start, page, sizeof(page));
            CHECK(n >= 6);
            if (n < 6) break;
            total = static_cast<uint16_t>(page[1] | (page[2] << 8));
            expected.insert(expected.end(), page + 6, page + n);
            start = static_cast<uint16_t>(start + page[5]);
            if (start >= total || page[5] == 0) break;
        }
        delete fresh;
        // A type's description gives each value as its default; a fresh
        // instance need not be there (the wah's sweep is not)
        for (size_t pos = 0; pos + 2 <= expected.size(); pos += 2 + expected[pos + 1]) {
            if (expected[pos] == describe::kRecordParameter) {
                std::memcpy(expected.data() + pos + 2 + 20, expected.data() + pos + 2 + 16, 4);
            }
        }

        size_t keyLen = std::strlen(key);
        size_t header = 1 + keyLen + 5;
        std::vector<uint8_t> records;
        uint16_t start = 0;
        int pages = 0;
        do {
            size_t n = types.WritePage(t, key, start, page, sizeof(page));
            CHECK(n >= header && n <= link::kMaxPayload);
            if (n < header) break;
            CHECK(page[0] == keyLen && std::memcmp(page + 1, key, keyLen) == 0);
            const uint8_t* h = page + 1 + keyLen;
            CHECK((h[0] | (h[1] << 8)) == total);
            CHECK((h[2] | (h[3] << 8)) == start);
            records.insert(records.end(), page + header, page + n);
            start = static_cast<uint16_t>(start + h[4]);
            if (h[4] == 0) break;
        } while (start < total && ++pages < 50);
        CHECK(start == total);
        CHECK(records == expected);

        // One node, a primitive, then parameters at their defaults
        size_t pos = 0, count = 0;
        while (pos + 2 <= records.size()) {
            uint8_t tag = records[pos];
            const uint8_t* f = records.data() + pos + 2;
            if (count == 0) {
                CHECK(tag == describe::kRecordNode && f[0] == 0 && f[1] == 0xFF && f[2] == describe::kRoutingNone);
                CHECK(f[5] == keyLen && std::memcmp(f + 6, key, keyLen) == 0);
            } else {
                CHECK(tag == describe::kRecordParameter && f[0] == 0);
                CHECK((f[3] & describe::kParamDerived) == 0);
                CHECK(std::memcmp(f + 16, f + 20, 4) == 0);  // value == default
                // On a knob, the expression pedal (binding 4, control 0: the
                // wah's sweep) or none (protocol version 13)
                CHECK(f[4] < NUM_PARAMETER_ROWS || f[4] == describe::kNoIndex);  // Below the row limit
                CHECK(f[5] <= 1 || f[5] == 4);
                CHECK((f[5] == 0) == (f[6] == describe::kNoIndex));
                if (f[5] == 1) CHECK(f[6] < NUM_PANEL_KNOBS);
                if (f[5] == 4) CHECK(f[6] == 0 && std::strcmp(key, "wah") == 0);
            }
            pos += 2 + records[pos + 1];
            count++;
        }
        CHECK(pos == records.size() && count == total);
    }
}

int main() {
    TestDefaultDecodes();
    TestDefaultBuilds();
    TestDecodeRefuses();
    TestSoundList();
    TestSoundHelpers();
    TestSoundCheck();
    TestSoundTransfer();
    TestConfigurationUpload();
    TestValuesFitDisplay();
    TestInstanceLimits();
    TestConfigurationFits();
    TestWritePage();
    TestLimits();
    TestSplitWithRealEffects();
    TestSplitExample();
    TestThreeDelays();
    TestInnerParameters();
    TestStartValues();
    TestGlobalSettings();
    TestSettingsLink();
    TestTypeDescriptions();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
