// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "pedalstore.h"

#include "daisy_seed.h"  // DSY_SDRAM_BSS

#include "../globalsettings.h"

namespace perspective {

namespace {

// Room for the longest sound list, in external RAM: it is only a staging
// buffer for flash. Loading needs room for the whole slot, which is more
// than the longest list.
uint8_t DSY_SDRAM_BSS g_soundListBuffer[PedalStore::kSoundSectors * storage::Flash::kSectorSize];
static_assert(sizeof(g_soundListBuffer) >= config::kMaxSoundListBytes, "room for the list");
static_assert(sizeof(g_soundListBuffer) >= storage::SlotStore::PayloadFor(PedalStore::kSoundSectors),
              "room to load the slot");
static_assert(PedalStore::kMaxConfigBytes >= storage::SlotStore::PayloadFor(PedalStore::kConfigSectors),
              "room to load the configuration slot");

// The settings record: a sector, not on the stack
uint8_t g_settingsBuffer[storage::SlotStore::kMaxPayload];

PedalStore::LoadResult FromStatus(storage::SlotStore::Status status) {
    // Missing covers both copies damaged; Deleted is RESTORE_DEFAULTS
    return status == storage::SlotStore::Status::Present ? PedalStore::LoadResult::Loaded
                                                         : PedalStore::LoadResult::Absent;
}

} // namespace

PedalStore::PedalStore(storage::Flash& flash)
    : soundStore_(flash, kSoundOffset, 1, kSoundSectors),
      configStore_(flash, kConfigOffset, 1, kConfigSectors),
      settingsStore_(flash, kSettingsOffset, 1, 1),
      cabIrStore_(flash, kCabIrOffset, kCabIrSlots, kCabIrSectors) {}

PedalStore::LoadResult PedalStore::LoadConfiguration(uint8_t* out, size_t& len, uint32_t* sequence) {
    len = 0;
    return FromStatus(configStore_.Load(0, out, len, sequence));
}

PedalStore::LoadResult PedalStore::LoadPreviousConfiguration(uint8_t* out, size_t& len, uint32_t* sequence) {
    len = 0;
    // The copy beside a deletion is what was deleted, not one to go back to
    if (configStore_.Load(0, out, len) == storage::SlotStore::Status::Deleted) {
        len = 0;
        return LoadResult::Absent;
    }
    return FromStatus(configStore_.LoadPrevious(0, out, len, sequence));
}

bool PedalStore::DeleteConfiguration() { return configStore_.Delete(0); }

bool PedalStore::DeleteSounds() { return soundStore_.Delete(0); }

bool PedalStore::SaveConfiguration(const uint8_t* record, size_t len, bool dry, uint32_t* sequence) {
    DryWrite write(dryFlag_, dry);
    return configStore_.Save(0, record, len, sequence);
}

PedalStore::LoadResult PedalStore::LoadSounds(std::vector<config::Sound>& sounds, config::Error& error) {
    error = config::Error::None;
    size_t len = 0;
    LoadResult result = FromStatus(soundStore_.Load(0, g_soundListBuffer, len));
    if (result != LoadResult::Loaded) return result;
    error = config::DecodeSoundList(g_soundListBuffer, len, sounds);
    return error == config::Error::None && !sounds.empty() ? LoadResult::Loaded : LoadResult::Unreadable;
}

bool PedalStore::SaveSounds(const std::vector<config::Sound>& sounds, bool dry) {
    size_t len = config::EncodeSoundList(sounds, g_soundListBuffer, sizeof(g_soundListBuffer));
    if (len == 0) return false;
    DryWrite write(dryFlag_, dry);
    return soundStore_.Save(0, g_soundListBuffer, len);
}

PedalStore::LoadResult PedalStore::LoadSettings(const std::vector<EffectParameter*>& settings) {
    size_t len = 0;
    LoadResult result = FromStatus(settingsStore_.Load(0, g_settingsBuffer, len));
    if (result != LoadResult::Loaded) return result;
    return settings::Apply(g_settingsBuffer, len, settings) ? LoadResult::Loaded : LoadResult::Unreadable;
}

bool PedalStore::SaveSettings(const std::vector<EffectParameter*>& settings, bool dry) {
    size_t len = settings::Encode(settings, g_settingsBuffer, sizeof(g_settingsBuffer));
    if (len == 0) return false;
    DryWrite write(dryFlag_, dry);
    return settingsStore_.Save(0, g_settingsBuffer, len);
}

PedalStore::LoadResult PedalStore::LoadCabIr(size_t slot, uint8_t* out, size_t& len) {
    return FromStatus(cabIrStore_.Load(slot, out, len));
}

bool PedalStore::SaveCabIr(size_t slot, const uint8_t* record, size_t len, bool dry) {
    DryWrite write(dryFlag_, dry);
    return cabIrStore_.Save(slot, record, len);
}

bool PedalStore::DeleteCabIr(size_t slot, bool dry) {
    DryWrite write(dryFlag_, dry);
    return cabIrStore_.Delete(slot);
}

} // namespace perspective
