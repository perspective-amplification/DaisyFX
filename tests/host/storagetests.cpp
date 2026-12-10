// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for storage: CRC-32, the two-copy slot store, with copies of one
// sector or several (against a fake NOR flash that can fail or cut a write
// short), and the preset record
// and its checks. tests/host/stubs stands in for libDaisy. Build and run on
// a PC, for example:
//   g++ -std=c++20 -I. -Itests/host/stubs tests/host/storagetests.cpp core/storage/crc32.cpp core/storage/slotstore.cpp preset.cpp effects/effect.cpp effects/compoundeffect.cpp parameters/*.cpp core/link/cobs.cpp core/link/crc16.cpp core/link/link.cpp core/link/log.cpp -o storagetests && ./storagetests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\storagetests.cpp core\storage\crc32.cpp core\storage\slotstore.cpp preset.cpp effects\effect.cpp effects\compoundeffect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:storagetests.exe && storagetests.exe

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include "core/storage/crc32.h"
#include "core/storage/slotstore.h"
#include "effects/effect.h"
#include "parameters/enumparameter.h"
#include "parameters/integerparameter.h"
#include "parameters/valueparameter.h"
#include "preset.h"

using namespace perspective;
using storage::Flash;
using storage::SlotStore;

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

// NOR flash: erase sets bytes to 0xFF, programming can only clear bits.
// Programming can be made to stop after a number of bytes (a power cut) or
// to fail outright.
class FakeFlash : public Flash {
public:
    explicit FakeFlash(size_t size) : mem(size, 0xFF) {}

    bool Read(uint32_t offset, void* dst, size_t len) override {
        if (offset + len > mem.size()) return false;
        std::memcpy(dst, mem.data() + offset, len);
        return true;
    }
    bool EraseSector(uint32_t offset) override {
        if (offset % kSectorSize != 0 || offset + kSectorSize > mem.size()) return false;
        erases++;
        std::memset(mem.data() + offset, 0xFF, kSectorSize);
        return true;
    }
    bool Program(uint32_t offset, const void* src, size_t len) override {
        if (failProgram) return false;
        if (offset + len > mem.size()) return false;
        const auto* p = static_cast<const uint8_t*>(src);
        for (size_t i = 0; i < len; ++i) {
            if (programBudget == 0) return false;  // Power cut: the rest is never written
            if (programBudget > 0) programBudget--;
            mem[offset + i] &= p[i];
        }
        return true;
    }

    std::vector<uint8_t> mem;
    int  erases        = 0;
    long programBudget = -1;  // Bytes left before a power cut; -1 for no limit
    bool failProgram   = false;
};

std::vector<uint8_t> Bytes(const char* text) {
    return std::vector<uint8_t>(text, text + std::strlen(text));
}

std::vector<uint8_t> LoadSlot(SlotStore& store, size_t slot, SlotStore::Status& status) {
    std::vector<uint8_t> buf(SlotStore::kMaxPayload);
    size_t len = 0;
    status = store.Load(slot, buf.data(), len);
    buf.resize(len);
    return buf;
}

void TestCrc32() {
    CHECK(storage::Crc32("123456789", 9) == 0xCBF43926u);
    CHECK(storage::Crc32("", 0) == 0);
    // Continuing over a second piece gives the CRC of the whole
    uint32_t partial = storage::Crc32("1234", 4);
    CHECK(storage::Crc32("56789", 5, partial) == 0xCBF43926u);
}

void TestSlotStore() {
    constexpr uint32_t kBase = 2 * Flash::kSectorSize;  // Not at offset 0
    FakeFlash flash(kBase + SlotStore::RegionSize(4) + Flash::kSectorSize);
    SlotStore store(flash, kBase, 4);
    SlotStore::Status status;

    // Nothing written yet
    for (size_t slot = 0; slot < 4; ++slot) {
        LoadSlot(store, slot, status);
        CHECK(status == SlotStore::Status::Missing);
    }

    // Save and load
    auto first = Bytes("first preset");
    CHECK(store.Save(1, first.data(), first.size()));
    CHECK(LoadSlot(store, 1, status) == first && status == SlotStore::Status::Present);
    LoadSlot(store, 0, status);
    CHECK(status == SlotStore::Status::Missing);  // Neighbours untouched
    LoadSlot(store, 2, status);
    CHECK(status == SlotStore::Status::Missing);

    // Saves alternate between the copies, one erase each
    int erases = flash.erases;
    auto second = Bytes("second");
    CHECK(store.Save(1, second.data(), second.size()));
    CHECK(flash.erases == erases + 1);
    CHECK(LoadSlot(store, 1, status) == second);
    auto third = Bytes("third version");
    CHECK(store.Save(1, third.data(), third.size()));
    CHECK(LoadSlot(store, 1, status) == third);

    // A power cut part way through a save keeps the previous record
    auto fourth = Bytes("fourth, never finished");
    flash.programBudget = 5;
    CHECK(!store.Save(1, fourth.data(), fourth.size()));
    flash.programBudget = -1;
    CHECK(LoadSlot(store, 1, status) == third && status == SlotStore::Status::Present);
    // Cut after the payload, before the header
    flash.programBudget = static_cast<long>(fourth.size());
    CHECK(!store.Save(1, fourth.data(), fourth.size()));
    flash.programBudget = -1;
    CHECK(LoadSlot(store, 1, status) == third);
    // The next save works normally
    CHECK(store.Save(1, fourth.data(), fourth.size()));
    CHECK(LoadSlot(store, 1, status) == fourth);

    // A failed write reports failure
    flash.failProgram = true;
    CHECK(!store.Save(1, first.data(), first.size()));
    flash.failProgram = false;
    CHECK(LoadSlot(store, 1, status) == fourth);

    // Damage to the newest copy falls back to the older one
    auto older = Bytes("older");
    auto newer = Bytes("newer");
    CHECK(store.Save(2, older.data(), older.size()));
    CHECK(store.Save(2, newer.data(), newer.size()));
    // Slot 2's copies are sectors 4 and 5 of the region; the newer is in copy B
    uint32_t copyB = kBase + 5 * Flash::kSectorSize;
    flash.mem[copyB + SlotStore::kHeaderSize] ^= 0x01;  // Flip a payload bit
    CHECK(LoadSlot(store, 2, status) == older);
    // And the next save goes over the damaged copy
    CHECK(store.Save(2, newer.data(), newer.size()));
    CHECK(LoadSlot(store, 2, status) == newer);

    // Delete
    CHECK(store.Delete(2));
    LoadSlot(store, 2, status);
    CHECK(status == SlotStore::Status::Deleted);
    CHECK(store.Save(2, older.data(), older.size()));
    CHECK(LoadSlot(store, 2, status) == older && status == SlotStore::Status::Present);

    // Records belong to their slot: a copy moved to another slot is ignored
    std::memcpy(flash.mem.data() + kBase + 6 * Flash::kSectorSize,
                flash.mem.data() + kBase + 4 * Flash::kSectorSize, Flash::kSectorSize);
    std::memcpy(flash.mem.data() + kBase + 7 * Flash::kSectorSize,
                flash.mem.data() + kBase + 5 * Flash::kSectorSize, Flash::kSectorSize);
    LoadSlot(store, 3, status);
    CHECK(status == SlotStore::Status::Missing);

    // Limits
    std::vector<uint8_t> big(SlotStore::kMaxPayload, 0x5A);
    CHECK(store.Save(0, big.data(), big.size()));
    CHECK(LoadSlot(store, 0, status) == big);
    big.push_back(0);
    CHECK(!store.Save(0, big.data(), big.size()));
    CHECK(!store.Save(0, big.data(), 0));
    CHECK(!store.Save(4, first.data(), first.size()));  // No such slot
    LoadSlot(store, 4, status);
    CHECK(status == SlotStore::Status::Missing);

    // Nothing outside the region was written
    bool outsideClean = true;
    for (size_t i = 0; i < kBase; ++i) outsideClean = outsideClean && flash.mem[i] == 0xFF;
    for (size_t i = kBase + SlotStore::RegionSize(4); i < flash.mem.size(); ++i) {
        outsideClean = outsideClean && flash.mem[i] == 0xFF;
    }
    CHECK(outsideClean);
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

PresetData MakePreset() {
    PresetData p{};
    const uint8_t ids[] = {0, 3, 5};
    const float values[] = {0.25f, 2.0f, 7.0f};
    PresetBank bank;
    bank.Save(0, "probe", 2, "My Probe", ids, values, 3);
    return bank.Get(0);
}

// A slot of several sectors a copy, as the sound list uses: a record larger
// than a sector, and only the sectors a record needs are erased
void TestMultiSectorSlot() {
    constexpr uint32_t kBase = 3 * Flash::kSectorSize;
    constexpr size_t kSectors = 8;
    FakeFlash flash(kBase + SlotStore::RegionSize(1, kSectors) + Flash::kSectorSize);
    CHECK(SlotStore::RegionSize(1, kSectors) == 2 * kSectors * Flash::kSectorSize);
    SlotStore store(flash, kBase, 1, kSectors);
    CHECK(store.MaxPayload() == kSectors * Flash::kSectorSize - SlotStore::kHeaderSize);
    CHECK(SlotStore(flash, kBase, 1).MaxPayload() == SlotStore::kMaxPayload);

    std::vector<uint8_t> big(27394);
    for (size_t i = 0; i < big.size(); i++) big[i] = static_cast<uint8_t>(i * 7 + 3);
    std::vector<uint8_t> out(store.MaxPayload());
    size_t len = 0;
    CHECK(store.Load(0, out.data(), len) == SlotStore::Status::Missing);

    flash.erases = 0;
    CHECK(store.Save(0, big.data(), big.size()));
    CHECK(flash.erases == 7);  // 27394 bytes and the header: 7 sectors, not 8
    CHECK(store.Load(0, out.data(), len) == SlotStore::Status::Present);
    CHECK(len == big.size() && std::memcmp(out.data(), big.data(), len) == 0);

    // A short record after it erases one sector; the long one's tail is
    // left behind but the CRC covers only the new length
    std::vector<uint8_t> small = Bytes("short");
    flash.erases = 0;
    CHECK(store.Save(0, small.data(), small.size()));
    CHECK(flash.erases == 1);
    CHECK(store.Load(0, out.data(), len) == SlotStore::Status::Present);
    CHECK(len == small.size() && std::memcmp(out.data(), small.data(), len) == 0);

    // A power cut in the middle of a long write keeps the previous record
    flash.programBudget = 9000;
    CHECK(!store.Save(0, big.data(), big.size()));
    flash.programBudget = -1;
    CHECK(store.Load(0, out.data(), len) == SlotStore::Status::Present);
    CHECK(len == small.size() && std::memcmp(out.data(), small.data(), len) == 0);

    // The copy before the newest: the long record whose save completed
    // before the short one. The cut write above left nothing valid there.
    CHECK(store.LoadPrevious(0, out.data(), len) == SlotStore::Status::Missing);
    CHECK(store.Save(0, big.data(), big.size()));
    CHECK(store.Load(0, out.data(), len) == SlotStore::Status::Present && len == big.size());
    CHECK(store.LoadPrevious(0, out.data(), len) == SlotStore::Status::Present);
    CHECK(len == small.size() && std::memcmp(out.data(), small.data(), len) == 0);
    CHECK(store.LoadPrevious(1, out.data(), len) == SlotStore::Status::Missing);  // No such slot

    // Too long for the slot
    std::vector<uint8_t> huge(store.MaxPayload() + 1);
    CHECK(!store.Save(0, huge.data(), huge.size()));

    // Nothing written outside the region
    bool outside = false;
    for (size_t i = 0; i < flash.mem.size(); i++) {
        if (i == kBase) i += SlotStore::RegionSize(1, kSectors);
        if (i < flash.mem.size() && flash.mem[i] != 0xFF) outside = true;
    }
    CHECK(!outside);
}

void TestPresetRecord() {
    PresetData preset = MakePreset();
    uint8_t buf[kPresetRecordMax];
    size_t len = EncodePreset(preset, buf, sizeof(buf));
    // key 1+5, schema 2, name 1+8, count 1, 3 values of 6
    CHECK(len == 6 + 2 + 9 + 1 + 18);
    CHECK(buf[0] == 5 && std::memcmp(buf + 1, "probe", 5) == 0);
    CHECK(buf[6] == 2 && buf[7] == 0);
    CHECK(buf[8] == 8 && std::memcmp(buf + 9, "My Probe", 8) == 0);
    CHECK(buf[17] == 3);
    CHECK(buf[18] == 0 && buf[19] == 0);   // node 0, ID 0
    CHECK(buf[24] == 0 && buf[25] == 3);   // node 0, ID 3

    PresetData back;
    CHECK(DecodePreset(buf, len, back));
    CHECK(back.occupied && std::strcmp(back.effectKey, "probe") == 0 && back.schemaVersion == 2);
    CHECK(std::strcmp(back.name, "My Probe") == 0 && back.paramCount == 3);
    CHECK(back.params[1].id == 3 && back.params[1].value == 2.0f && back.params[2].value == 7.0f);
    CHECK(EncodePreset(preset, buf, len - 1) == 0);  // Does not fit

    // Malformed records
    PresetData out;
    CHECK(!DecodePreset(buf, len - 1, out));             // Short
    std::vector<uint8_t> longer(buf, buf + len);
    longer.push_back(0);
    CHECK(!DecodePreset(longer.data(), longer.size(), out));  // Trailing byte
    CHECK(!DecodePreset(buf, 0, out));
    uint8_t bad[kPresetRecordMax];
    std::memcpy(bad, buf, len);
    bad[2] = 'R';                                        // Upper case in the key
    CHECK(!DecodePreset(bad, len, out));
    std::memcpy(bad, buf, len);
    bad[10] = 0x07;                                      // Control character in the name
    CHECK(!DecodePreset(bad, len, out));
    std::memcpy(bad, buf, len);
    bad[0] = 0;                                          // Empty key
    CHECK(!DecodePreset(bad, len, out));
    std::memcpy(bad, buf, len);
    bad[17] = 4;                                         // Count beyond the data
    CHECK(!DecodePreset(bad, len, out));
    std::memcpy(bad, buf, len);
    bad[8] = PRESET_NAME_LEN;                            // Name too long
    CHECK(!DecodePreset(bad, len, out));

    // The largest record fits the protocol and the store
    PresetData full = preset;
    full.paramCount = PRESET_MAX_PARAMS;
    std::memset(full.effectKey, 'k', PRESET_KEY_LEN - 1);
    std::memset(full.name, 'n', PRESET_NAME_LEN - 1);
    CHECK(EncodePreset(full, buf, sizeof(buf)) == kPresetRecordMax);
    CHECK(kPresetRecordMax + 2 <= 508);
    CHECK(kPresetRecordMax <= SlotStore::kMaxPayload);
}

void TestPresetCheck() {
    Probe probe;
    probe.Init(48000.0f);
    std::vector<Effect*> effects = {&probe};
    PresetData preset = MakePreset();
    int index = -1;
    CHECK(CheckPreset(preset, effects, &index) == PresetCheck::Ok && index == 0);

    PresetData p = preset;
    std::strcpy(p.effectKey, "other");
    CHECK(CheckPreset(p, effects) == PresetCheck::UnknownEffect);
    p = preset;
    p.schemaVersion = 1;
    CHECK(CheckPreset(p, effects) == PresetCheck::SchemaMismatch);

    auto withValue = [&](size_t i, uint8_t node, uint8_t id, float value) {
        PresetData q = preset;
        q.params[i] = {node, id, value};
        return CheckPreset(q, effects);
    };
    CHECK(withValue(0, 0, 0, 1.0f) == PresetCheck::Ok);
    CHECK(withValue(0, 0, 0, 1.5f) == PresetCheck::BadValue);   // Above the range
    CHECK(withValue(0, 0, 0, -0.1f) == PresetCheck::BadValue);  // Below
    CHECK(withValue(0, 0, 0, std::numeric_limits<float>::quiet_NaN()) == PresetCheck::BadValue);
    CHECK(withValue(0, 0, 0, std::numeric_limits<float>::infinity()) == PresetCheck::BadValue);
    CHECK(withValue(1, 0, 3, 1.5f) == PresetCheck::BadValue);   // Enum not whole
    CHECK(withValue(2, 0, 5, 3.5f) == PresetCheck::BadValue);   // Integer not whole
    CHECK(withValue(2, 0, 9, 1.0f) == PresetCheck::BadValue);   // No such ID
    CHECK(withValue(2, 0, 0, 0.5f) == PresetCheck::BadValue);   // ID repeated
    CHECK(withValue(2, 1, 5, 4.0f) == PresetCheck::BadValue);   // Not node 0
    // Loading checks only the effect and schema
    PresetData q = preset;
    q.params[0].value = 99.0f;
    CHECK(CheckPreset(q, effects, nullptr, false) == PresetCheck::Ok);

    // Applying: node 0 values by ID, defaults for the rest
    probe.GetParameter(0)->SetValue(0.9f);
    PresetData partial = preset;
    partial.paramCount = 1;
    ApplyPresetValues(partial, &probe);
    CHECK(probe.GetParameter(0)->GetValue() == 0.25f);
    CHECK(probe.GetParameter(1)->GetValue() == 0.0f);  // Default
    CHECK(probe.GetParameter(2)->GetValue() == 4.0f);  // Default
    PresetData child = preset;
    child.params[0].node = 1;
    ApplyPresetValues(child, &probe);
    CHECK(probe.GetParameter(0)->GetValue() == 0.5f);  // Child value ignored
}

void TestBankSet() {
    PresetBank bank;
    PresetData preset = MakePreset();
    bank.Set(5, preset);
    CHECK(bank.IsOccupied(5) && std::strcmp(bank.Get(5).name, "My Probe") == 0);
    bank.Set(PRESET_COUNT, preset);  // Ignored
    bank.ClearSlot(5);
    CHECK(!bank.IsOccupied(5));
}

} // namespace

int main() {
    TestCrc32();
    TestSlotStore();
    TestMultiSectorSlot();
    TestPresetRecord();
    TestPresetCheck();
    TestBankSet();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
