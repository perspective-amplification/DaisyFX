// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for PedalStore: the configuration, the sound list, the
// settings and the cab impulse responses at their fixed addresses, against a fake 8 MiB NOR flash, and
// the flag that passes audio through dry during a write. Build and run on
// a PC with MSVC, for example:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\pedalstoretests.cpp pedal\pedalstore.cpp pedal\cabirs.cpp core\config\cabir.cpp core\storage\crc32.cpp core\storage\slotstore.cpp core\config\config.cpp core\chain\chain.cpp globalsettings.cpp parameters\*.cpp core\link\*.cpp /Fe:pedalstoretests.exe && pedalstoretests.exe

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "fakeflash.h"
#include "globalsettings.h"
#include "parameters/enumparameter.h"
#include "parameters/valueparameter.h"
#include "configlimits.h"
#include "core/config/uploadmarker.h"
#include "core/config/cabir.h"
#include "pedal/cabirs.h"
#include "pedal/pedalstore.h"

using namespace perspective;
using storage::Flash;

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

constexpr size_t kFlashSize = 8 * 1024 * 1024;

// Notes what the dry flag was while bytes were programmed
class WatchedFlash : public FakeFlash {
public:
    WatchedFlash() : FakeFlash(kFlashSize) {}
    bool Program(uint32_t offset, const void* src, size_t len) override {
        if (flag) {
            sawDry = sawDry || *flag;
            sawLive = sawLive || !*flag;
        }
        lowest = offset < lowest ? offset : lowest;
        highest = offset + len > highest ? static_cast<uint32_t>(offset + len) : highest;
        return FakeFlash::Program(offset, src, len);
    }
    void Watch() {
        sawDry = sawLive = false;
        lowest = UINT32_MAX;
        highest = 0;
    }

    const bool* flag = nullptr;
    bool sawDry = false, sawLive = false;
    uint32_t lowest = UINT32_MAX, highest = 0;
};

config::Sound MakeSound(const char* chain, int values) {
    config::Sound sound;
    std::strncpy(sound.chain, chain, config::kKeyLen - 1);
    std::snprintf(sound.name, config::kNameLen, "%s %d", chain, values);
    sound.schemaVersion = 1;
    for (int i = 0; i < values; i++) {
        config::SoundValue v;
        v.node = static_cast<uint8_t>(i / 8);
        v.id = static_cast<uint8_t>(i % 8);
        v.value = 0.25f * static_cast<float>(i);
        sound.values.push_back(v);
    }
    return sound;
}

bool SameSounds(const std::vector<config::Sound>& a, const std::vector<config::Sound>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (std::strcmp(a[i].chain, b[i].chain) != 0 || std::strcmp(a[i].name, b[i].name) != 0
            || a[i].flags != b[i].flags || a[i].schemaVersion != b[i].schemaVersion
            || a[i].values.size() != b[i].values.size()) {
            return false;
        }
        for (size_t v = 0; v < a[i].values.size(); v++) {
            if (a[i].values[v].node != b[i].values[v].node || a[i].values[v].id != b[i].values[v].id
                || a[i].values[v].value != b[i].values[v].value) {
                return false;
            }
        }
    }
    return true;
}

std::vector<EffectParameter*> MakeSettings() {
    static const char* kModes[] = {"Bass", "Snare", "High", "Click"};
    std::vector<EffectParameter*> s = {new ValueParameter("E1 Tuner Ref", 420.0f, 460.0f, 440.0f, 2),
                                       new ValueParameter("K1 Met Vol", 0.0f, 1.0f, 0.7f, 0),
                                       new EnumParameter("K2 Met Mode", kModes, 4, 0, 1)};
    for (size_t i = 0; i < s.size(); i++) s[i]->SetId(static_cast<uint8_t>(i));
    return s;
}

// Every region where it always was, inside the reserved area, apart
void TestLayout() {
    CHECK(PedalStore::kSettingsOffset == 0x7AD000);
    CHECK(PedalStore::kConfigOffset == 0x7AF000);
    CHECK(PedalStore::kSoundOffset == 0x7CF000);
    CHECK(PedalStore::kSettingsOffset + storage::SlotStore::RegionSize(1, 1) == PedalStore::kConfigOffset);
    CHECK(PedalStore::kConfigOffset + storage::SlotStore::RegionSize(1, PedalStore::kConfigSectors)
          == PedalStore::kSoundOffset);
    CHECK(PedalStore::kSoundOffset + storage::SlotStore::RegionSize(1, PedalStore::kSoundSectors) == 0x7DF000);

    // Each write stays in its own region
    WatchedFlash flash;
    PedalStore store(flash);
    std::vector<EffectParameter*> settings = MakeSettings();
    uint8_t record[100];
    for (size_t i = 0; i < sizeof(record); i++) record[i] = static_cast<uint8_t>(i);

    flash.Watch();
    CHECK(store.SaveSettings(settings, false));
    CHECK(flash.lowest >= PedalStore::kSettingsOffset && flash.highest <= PedalStore::kConfigOffset);
    flash.Watch();
    CHECK(store.SaveConfiguration(record, sizeof(record), false));
    CHECK(flash.lowest >= PedalStore::kConfigOffset && flash.highest <= PedalStore::kSoundOffset);
    flash.Watch();
    CHECK(store.SaveSounds({MakeSound("delay", 3)}, false));
    CHECK(flash.lowest >= PedalStore::kSoundOffset && flash.highest <= PedalStore::kOldPresetsStart);

    // Nothing below the reserved area or in the old presets' area was touched
    bool clean = true;
    for (size_t i = 0; i < PedalStore::kReservedStart; i++) clean = clean && flash.mem[i] == 0xFF;
    for (size_t i = PedalStore::kOldPresetsStart; i < kFlashSize; i++) clean = clean && flash.mem[i] == 0xFF;
    CHECK(clean);

    for (EffectParameter* p : settings) delete p;
}

void TestConfiguration() {
    WatchedFlash flash;
    PedalStore store(flash);
    static uint8_t out[PedalStore::kMaxConfigBytes];
    size_t len = 99;
    CHECK(store.LoadConfiguration(out, len) == PedalStore::LoadResult::Absent && len == 0);
    CHECK(store.LoadPreviousConfiguration(out, len) == PedalStore::LoadResult::Absent);
    CHECK(store.MaxConfigurationBytes() == storage::SlotStore::PayloadFor(PedalStore::kConfigSectors));

    // A record of several sectors, then a second: the first is the one before
    std::vector<uint8_t> first(3 * Flash::kSectorSize + 17), second(500);
    for (size_t i = 0; i < first.size(); i++) first[i] = static_cast<uint8_t>(i * 7);
    for (size_t i = 0; i < second.size(); i++) second[i] = static_cast<uint8_t>(255 - i);
    CHECK(store.SaveConfiguration(first.data(), first.size(), false));
    CHECK(store.LoadConfiguration(out, len) == PedalStore::LoadResult::Loaded);
    CHECK(len == first.size() && std::memcmp(out, first.data(), len) == 0);
    CHECK(store.SaveConfiguration(second.data(), second.size(), false));
    CHECK(store.LoadConfiguration(out, len) == PedalStore::LoadResult::Loaded);
    CHECK(len == second.size() && std::memcmp(out, second.data(), len) == 0);
    CHECK(store.LoadPreviousConfiguration(out, len) == PedalStore::LoadResult::Loaded);
    CHECK(len == first.size() && std::memcmp(out, first.data(), len) == 0);

    // Too long for a copy: refused, and what was stored stays
    std::vector<uint8_t> huge(store.MaxConfigurationBytes() + 1, 0x55);
    CHECK(!store.SaveConfiguration(huge.data(), huge.size(), false));
    CHECK(store.LoadConfiguration(out, len) == PedalStore::LoadResult::Loaded && len == second.size());
}

// Protocol version 18: which level a startup leaves a chain out at. An
// upload stores a copy and leaves a marker naming it by sequence number;
// the next startup takes the marker and uses refuse only for that copy
void TestUploadMarker() {
    using config::FirstBuildAfterUpload;
    uint32_t ram[config::kUploadMarkerWords] = {};
    uint32_t marked = 0;

    // Nothing there, or what memory holds at power-up: no marker
    CHECK(!config::TakeUploadMarker(ram, marked));
    ram[0] = config::kUploadMarkerMagic;
    ram[1] = 7;
    ram[2] = 7;  // Not the complement
    CHECK(!config::TakeUploadMarker(ram, marked));
    CHECK(ram[0] == 0 && ram[1] == 0 && ram[2] == 0);  // Cleared all the same

    WatchedFlash flash;
    PedalStore store(flash);
    static uint8_t out[PedalStore::kMaxConfigBytes];
    size_t len = 0;
    std::vector<uint8_t> a(300, 1), b(400, 2), c(500, 3);
    uint32_t seqA = 0, seqB = 0, seqC = 0, loaded = 0;
    CHECK(store.SaveConfiguration(a.data(), a.size(), false, &seqA));
    CHECK(store.SaveConfiguration(b.data(), b.size(), false, &seqB));
    CHECK(seqA != 0 && seqB == seqA + 1);
    CHECK(store.LoadConfiguration(out, len, &loaded) == PedalStore::LoadResult::Loaded && loaded == seqB);
    CHECK(store.LoadPreviousConfiguration(out, len, &loaded) == PedalStore::LoadResult::Loaded && loaded == seqA);

    // An upload: stored, then the marker left before the restart
    CHECK(store.SaveConfiguration(c.data(), c.size(), false, &seqC));
    CHECK(seqC == seqB + 1);
    config::LeaveUploadMarker(ram, seqC);
    // The first startup: the marker names the newest copy, so refuse
    const bool present = config::TakeUploadMarker(ram, marked);
    CHECK(present && marked == seqC);
    CHECK(store.LoadConfiguration(out, len, &loaded) == PedalStore::LoadResult::Loaded && loaded == seqC);
    CHECK(FirstBuildAfterUpload(present, marked, loaded));
    CHECK(limits::LeaveOutPerMille(FirstBuildAfterUpload(present, marked, loaded)) == limits::kRefusePerMille);
    // If that copy is refused, the fallback to the copy before keeps
    CHECK(store.LoadPreviousConfiguration(out, len, &loaded) == PedalStore::LoadResult::Loaded && loaded == seqB);
    CHECK(!FirstBuildAfterUpload(present, marked, loaded));
    // The built-in configuration is never the first after an upload (Build()
    // passes false), and keeps
    CHECK(limits::LeaveOutPerMille(false) == limits::kKeepPerMille);

    // The next startup (a restart, a power cycle, a firmware update): the
    // marker was taken, so keep
    bool again = config::TakeUploadMarker(ram, marked);
    CHECK(!again);
    CHECK(store.LoadConfiguration(out, len, &loaded) == PedalStore::LoadResult::Loaded && loaded == seqC);
    CHECK(!FirstBuildAfterUpload(again, marked, loaded));

    // A marker naming another copy (one left before a power cut that lost
    // the write, say): keep
    config::LeaveUploadMarker(ram, seqC + 5);
    const bool stale = config::TakeUploadMarker(ram, marked);
    CHECK(stale && marked == seqC + 5);
    CHECK(!FirstBuildAfterUpload(stale, marked, seqC));
    CHECK(!FirstBuildAfterUpload(stale, marked, seqB));
}

void TestSounds() {
    WatchedFlash flash;
    PedalStore store(flash);
    std::vector<config::Sound> sounds;
    config::Error error = config::Error::BadValue;
    CHECK(store.LoadSounds(sounds, error) == PedalStore::LoadResult::Absent && error == config::Error::None);

    // A list longer than a sector
    std::vector<config::Sound> list;
    for (int i = 0; i < 40; i++) list.push_back(MakeSound(i % 2 ? "delay" : "chorus", i % 30));
    CHECK(store.SaveSounds(list, false));
    CHECK(store.LoadSounds(sounds, error) == PedalStore::LoadResult::Loaded && error == config::Error::None);
    CHECK(SameSounds(sounds, list));

    // An empty list stores, but does not load as a list to use
    CHECK(store.SaveSounds({}, false));
    CHECK(store.LoadSounds(sounds, error) == PedalStore::LoadResult::Unreadable);
    CHECK(error == config::Error::None);

    // A slot holding something that is not a sound list
    storage::SlotStore raw(flash, PedalStore::kSoundOffset, 1, PedalStore::kSoundSectors);
    const uint8_t junk[] = {0x7F, 1, 2, 3};
    CHECK(raw.Save(0, junk, sizeof(junk)));
    CHECK(store.LoadSounds(sounds, error) == PedalStore::LoadResult::Unreadable);
    CHECK(error != config::Error::None);
}

// RESTORE_DEFAULTS (protocol version 22): sounds, then the configuration
void TestRestoreDefaults() {
    WatchedFlash flash;
    PedalStore store(flash);
    static uint8_t out[PedalStore::kMaxConfigBytes];
    size_t len = 0;
    std::vector<config::Sound> sounds;
    config::Error error = config::Error::None;
    std::vector<EffectParameter*> settings = MakeSettings();
    const std::vector<uint8_t> a(700, 0xA1), b(5000, 0xB2);

    // Nothing stored: still fine, and still nothing
    CHECK(store.DeleteSounds() && store.DeleteConfiguration());
    CHECK(store.LoadConfiguration(out, len) == PedalStore::LoadResult::Absent && len == 0);
    CHECK(store.LoadSounds(sounds, error) == PedalStore::LoadResult::Absent && error == config::Error::None);

    settings[0]->SetValue(430.0f);
    CHECK(store.SaveSettings(settings, false));
    CHECK(store.SaveConfiguration(a.data(), a.size(), false));
    CHECK(store.SaveConfiguration(b.data(), b.size(), false));
    CHECK(store.SaveSounds({MakeSound("delay", 3)}, false));

    // Cut between the two: the stored configuration, with no list of its own
    CHECK(store.DeleteSounds());
    {
        PedalStore restarted(flash);
        CHECK(restarted.LoadSounds(sounds, error) == PedalStore::LoadResult::Absent);
        CHECK(restarted.LoadConfiguration(out, len) == PedalStore::LoadResult::Loaded && len == b.size());
    }

    // Both gone, and the configuration beside the deletion is not a previous one
    CHECK(store.DeleteConfiguration());
    {
        PedalStore restarted(flash);
        CHECK(restarted.LoadConfiguration(out, len) == PedalStore::LoadResult::Absent && len == 0);
        CHECK(restarted.LoadPreviousConfiguration(out, len) == PedalStore::LoadResult::Absent && len == 0);
        CHECK(restarted.LoadSounds(sounds, error) == PedalStore::LoadResult::Absent);
        settings[0]->SetValue(440.0f);
        CHECK(restarted.LoadSettings(settings) == PedalStore::LoadResult::Loaded);
        CHECK(std::fabs(settings[0]->GetValue() - 430.0f) < 0.01f);  // Kept
    }

    // An upload after it works as the first one does
    CHECK(store.SaveConfiguration(a.data(), a.size(), false));
    CHECK(store.LoadConfiguration(out, len) == PedalStore::LoadResult::Loaded && len == a.size());
    CHECK(store.LoadPreviousConfiguration(out, len) == PedalStore::LoadResult::Absent);
    CHECK(store.SaveSounds({MakeSound("chorus", 2)}, false));
    CHECK(store.LoadSounds(sounds, error) == PedalStore::LoadResult::Loaded && sounds.size() == 1);

    for (EffectParameter* p : settings) delete p;
}

void TestSettings() {
    WatchedFlash flash;
    PedalStore store(flash);
    std::vector<EffectParameter*> settings = MakeSettings(), back = MakeSettings();
    CHECK(store.LoadSettings(back) == PedalStore::LoadResult::Absent);
    settings[0]->SetValue(432.0f);
    settings[2]->SetValue(2.0f);
    CHECK(store.SaveSettings(settings, false));
    CHECK(store.LoadSettings(back) == PedalStore::LoadResult::Loaded);
    CHECK(back[0]->GetValue() == 432.0f && back[1]->GetValue() == 0.7f && back[2]->GetValue() == 2.0f);

    // A record of a format this firmware does not read
    storage::SlotStore raw(flash, PedalStore::kSettingsOffset, 1, 1);
    const uint8_t other[] = {static_cast<uint8_t>(settings::kFormat + 1), 0};
    CHECK(raw.Save(0, other, sizeof(other)));
    std::vector<EffectParameter*> fresh = MakeSettings();
    CHECK(store.LoadSettings(fresh) == PedalStore::LoadResult::Unreadable);
    CHECK(fresh[0]->GetValue() == 440.0f);

    for (auto* list : {&settings, &back, &fresh}) {
        for (EffectParameter* p : *list) delete p;
    }
}

// dry = true sets the flag for the write and puts it back; dry = false
// leaves it alone
void TestDryFlag() {
    WatchedFlash flash;
    PedalStore store(flash);
    bool dryFlag = false;
    flash.flag = &dryFlag;
    std::vector<EffectParameter*> settings = MakeSettings();
    uint8_t record[16] = {1, 2, 3};

    // No flag given: a dry write still works
    flash.Watch();
    CHECK(store.SaveSounds({MakeSound("delay", 1)}, true));
    CHECK(!flash.sawDry && flash.sawLive);

    store.SetDryFlag(&dryFlag);
    flash.Watch();
    CHECK(store.SaveSounds({MakeSound("delay", 2)}, true));
    CHECK(flash.sawDry && !flash.sawLive && !dryFlag);
    flash.Watch();
    CHECK(store.SaveSettings(settings, true));
    CHECK(flash.sawDry && !flash.sawLive && !dryFlag);
    flash.Watch();
    CHECK(store.SaveConfiguration(record, sizeof(record), true));
    CHECK(flash.sawDry && !flash.sawLive && !dryFlag);

    flash.Watch();
    CHECK(store.SaveSettings(settings, false));
    CHECK(!flash.sawDry && flash.sawLive && !dryFlag);

    // Already set by the caller: it stays set
    dryFlag = true;
    CHECK(store.SaveSounds({MakeSound("delay", 3)}, true));
    CHECK(dryFlag);
    dryFlag = false;

    // A failed write puts it back too
    flash.failProgram = true;
    CHECK(!store.SaveSettings(settings, true));
    CHECK(!dryFlag);
    flash.failProgram = false;

    // A list that does not encode is not written, and the flag is not touched
    std::vector<config::Sound> tooMany(config::kMaxSounds + 1, MakeSound("delay", 0));
    flash.Watch();
    CHECK(!store.SaveSounds(tooMany, true));
    CHECK(!flash.sawDry && !flash.sawLive && !dryFlag);

    for (EffectParameter* p : settings) delete p;
}

// A PUT_CAB_IR record: sample i is first + i, of 2^23
std::vector<uint8_t> MakeIr(const char* name, size_t samples, int32_t first, float gain = 1.0f) {
    std::vector<uint8_t> r{config::kCabIrFormat, static_cast<uint8_t>(std::strlen(name))};
    r.insert(r.end(), name, name + std::strlen(name));
    uint8_t g[4];
    std::memcpy(g, &gain, 4);
    r.insert(r.end(), g, g + 4);
    r.push_back(static_cast<uint8_t>(samples & 0xFF));
    r.push_back(static_cast<uint8_t>(samples >> 8));
    for (size_t i = 0; i < samples; i++) {
        const uint32_t v = static_cast<uint32_t>(first + static_cast<int32_t>(i));
        for (int b = 0; b < 3; b++) r.push_back(static_cast<uint8_t>(v >> (8 * b)));
    }
    return r;
}

void TestCabIrRecord() {
    config::CabIr ir;
    std::vector<uint8_t> r = MakeIr("4x12", 3, -1, 2.0f);
    CHECK(config::DecodeCabIr(r.data(), r.size(), ir));
    CHECK(std::strcmp(ir.name, "4x12") == 0 && ir.gain == 2.0f && ir.samples == 3);
    CHECK(config::CabIrSample(ir, 0) == -1.0f / 8388608.0f);
    CHECK(config::CabIrSample(ir, 1) == 0.0f);
    CHECK(config::CabIrSample(ir, 2) == 1.0f / 8388608.0f);
    r = MakeIr("", 1, -8388608);
    CHECK(config::DecodeCabIr(r.data(), r.size(), ir) && config::CabIrSample(ir, 0) == -1.0f);

    // Every cut-off length, and a byte too many
    r = MakeIr("4x12", 3, 1);
    for (size_t len = 0; len < r.size(); len++) CHECK(!config::DecodeCabIr(r.data(), len, ir) && ir.samples == 0);
    r.push_back(0);
    CHECK(!config::DecodeCabIr(r.data(), r.size(), ir));

    auto refused = [&](std::vector<uint8_t> bad) { return !config::DecodeCabIr(bad.data(), bad.size(), ir); };
    CHECK(refused(MakeIr("a", 0, 1)));
    CHECK(refused(MakeIr("a", config::kCabIrMaxSamples + 1, 1)));
    CHECK(!refused(MakeIr("a", config::kCabIrMaxSamples, 1)));
    CHECK(refused(MakeIr("a", 1, 0)));  // Silent
    CHECK(refused(MakeIr("a\n", 1, 1)));
    CHECK(!refused(MakeIr("12345678901234567890123", 1, 1)));
    CHECK(refused(MakeIr("123456789012345678901234", 1, 1)));
    for (float gain : {0.0f, -1.0f, 16.5f, NAN, INFINITY}) CHECK(refused(MakeIr("a", 1, 1, gain)));
    r = MakeIr("a", 1, 1);
    r[0] = 2;
    CHECK(refused(r));

    // CAB_IRS
    config::CabIr slots[2];
    std::strcpy(slots[1].name, "ab");
    slots[1].samples = 0x0102;
    uint8_t buf[12];
    const uint8_t expected[] = {2, 0x00, 0x08, 2, 0, 0, 0, 0x02, 0x01, 2, 'a', 'b'};
    CHECK(config::WriteCabIrs(slots, 2, 2, buf, sizeof(buf)) == sizeof(expected));
    CHECK(std::memcmp(buf, expected, sizeof(expected)) == 0);
    CHECK(config::WriteCabIrs(slots, 2, 2, buf, sizeof(buf) - 1) == 0);
}

void TestCabIrs() {
    WatchedFlash flash;
    PedalStore store(flash);
    bool dry = false;
    store.SetDryFlag(&dry);
    CabIrs irs(store);
    irs.Load();
    for (size_t i = 0; i < CabIrs::kSlots; i++) CHECK(!irs.Has(i));
    size_t count = 1;
    CHECK(irs.Samples(0, count) == nullptr && count == 0);

    // The longest record fits, in the area's first 128 KB, clear of the
    // settings; audio passes dry during the write
    const std::vector<uint8_t> longest = MakeIr("12345678901234567890123", config::kCabIrMaxSamples, 1000, 0.5f);
    CHECK(longest.size() == config::kCabIrMaxBytes);
    flash.flag = &dry;
    flash.Watch();
    for (size_t i = 0; i < CabIrs::kSlots; i++) {
        CHECK(irs.Put(i, longest.data(), longest.size(), true));
        CHECK(irs.Put(i, longest.data(), longest.size(), true));  // The other copy
    }
    CHECK(flash.lowest == 0x780000 && flash.highest <= 0x7A0000);
    CHECK(flash.sawDry && !flash.sawLive && !dry);
    const float* samples = irs.Samples(7, count);
    CHECK(samples && count == config::kCabIrMaxSamples);
    CHECK(samples[0] == 500.0f / 8388608.0f && samples[2047] == 1523.5f / 8388608.0f);

    // Replacing one changes its version only, and is there after a restart
    const uint16_t version = irs.Version(2), other = irs.Version(3);
    const std::vector<uint8_t> second = MakeIr("Second", 5, 7);
    CHECK(irs.Put(2, second.data(), second.size(), true));
    CHECK(irs.Version(2) != version && irs.Version(3) == other);
    CabIrs again(store);
    again.Load();
    CHECK(again.Has(2) && std::strcmp(again.Slots()[2].name, "Second") == 0 && again.Slots()[2].samples == 5);

    // The power cut anywhere in an upload: the slot keeps what it had
    for (long budget : {0L, 10L, 2000L, 4096L, 6000L}) {
        flash.programBudget = budget;
        CHECK(!irs.Put(2, longest.data(), longest.size(), true));
        flash.programBudget = -1;
        CabIrs after(store);
        after.Load();
        CHECK(after.Has(2) && std::strcmp(after.Slots()[2].name, "Second") == 0);
        CHECK(std::strcmp(irs.Slots()[2].name, "Second") == 0);
        samples = after.Samples(2, count);
        CHECK(samples && count == 5 && samples[0] == 7.0f / 8388608.0f);
    }

    // A record it does not read, and slots that are not there
    CHECK(!irs.Put(2, second.data(), second.size() - 1, true) && irs.Has(2));
    CHECK(!irs.Put(CabIrs::kSlots, second.data(), second.size(), true));
    CHECK(!irs.Delete(CabIrs::kSlots, true) && !irs.Has(CabIrs::kSlots));

    // Deleting: the older copy does not come back; an empty slot writes nothing
    CHECK(irs.Delete(2, true) && !irs.Has(2) && irs.Has(1) && irs.Has(3));
    again.Load();
    CHECK(!again.Has(2) && again.Has(1) && again.Has(3));
    const int erases = flash.erases;
    CHECK(irs.Delete(2, true) && flash.erases == erases);

    // Restore defaults leaves them alone
    CHECK(store.DeleteSounds() && store.DeleteConfiguration());
    again.Load();
    CHECK(again.Has(0) && again.Has(7));
}

} // namespace

int main() {
    TestLayout();
    TestConfiguration();
    TestUploadMarker();
    TestSounds();
    TestRestoreDefaults();
    TestSettings();
    TestDryFlag();
    TestCabIrRecord();
    TestCabIrs();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
