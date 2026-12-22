// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_PEDALSTORE_H
#define PERSPECTIVE_PEDAL_PEDALSTORE_H

// What the pedal keeps in flash (docs/design/presets-and-storage.md): the
// configuration, the sound list and the settings, each one slot of a slot
// store at a fixed address in the reserved top 512 KiB of QSPI. Stored data
// is found by its address, so these never move. Takes any storage::Flash,
// so the host tests can run it against a fake.
//
// A write can pass audio through dry while it takes: give the store the
// flag the audio callback reads (SetDryFlag()) and pass dry = true. The
// flag goes back to what it was afterwards, so a caller that already set
// it keeps it set.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../core/config/config.h"
#include "../core/storage/flash.h"
#include "../core/storage/slotstore.h"

namespace perspective {

class EffectParameter;

class PedalStore {
public:
    // The sound list: one slot of up to 8 sectors a copy. Above it,
    // 0x7DF000-0x7FFFFF held presets before sounds and is left as it is.
    static constexpr size_t kSoundSectors = 8;
    static constexpr uint32_t kSoundOffset = 0x7CF000;
    // The configuration: one slot of up to 16 sectors a copy below the sound
    // list. The copy not in use keeps the previous configuration.
    static constexpr size_t kConfigSectors = 16;
    static constexpr uint32_t kConfigOffset = static_cast<uint32_t>(
        kSoundOffset - storage::SlotStore::RegionSize(1, kConfigSectors));
    // The settings: one slot of one sector a copy, below the configuration
    static constexpr uint32_t kSettingsOffset =
        static_cast<uint32_t>(kConfigOffset - storage::SlotStore::RegionSize(1, 1));
    // The cab impulse responses: 8 slots of 2 sectors a copy, at the start of
    // the reserved area
    static constexpr size_t kCabIrSlots = 8;
    static constexpr size_t kCabIrSectors = 2;
    static constexpr uint32_t kCabIrOffset = 0x780000;
    static constexpr size_t kMaxCabIrBytes = storage::SlotStore::PayloadFor(kCabIrSectors);
    // The reserved area
    static constexpr uint32_t kReservedStart = 0x780000;
    static constexpr uint32_t kOldPresetsStart = 0x7DF000;

    static_assert(kSoundOffset + storage::SlotStore::RegionSize(1, kSoundSectors) == kOldPresetsStart,
                  "the sound list ends where the old presets began");
    static_assert(kSettingsOffset == 0x7AD000 && kConfigOffset == 0x7AF000,
                  "stored data is found at these addresses");
    static_assert(kSettingsOffset >= kReservedStart, "inside the reserved area");
    static_assert(kCabIrOffset >= kReservedStart
                      && kCabIrOffset + storage::SlotStore::RegionSize(kCabIrSlots, kCabIrSectors) <= kSettingsOffset,
                  "the cab IRs are apart from the rest");

    // A configuration record is at most this long: what a configuration
    // copy holds, and what a record's 16-bit lengths allow
    static constexpr size_t kMaxConfigBytes = 0xFFFF;

    enum class LoadResult {
        Absent,      // Nothing stored, or neither copy passes its check
        Loaded,
        Unreadable,  // Stored, but this firmware cannot read what it holds
    };

    explicit PedalStore(storage::Flash& flash);

    // The flag that passes audio through dry during a write with dry = true
    void SetDryFlag(bool* flag) { dryFlag_ = flag; }

    // The configuration record, the newest copy or the one before it, into
    // out (at least kMaxConfigBytes). sequence, if given, is set to the
    // copy's sequence number, which names it (protocol version 18: the
    // upload marker, core/config/uploadmarker.h)
    LoadResult LoadConfiguration(uint8_t* out, size_t& len, uint32_t* sequence = nullptr);
    LoadResult LoadPreviousConfiguration(uint8_t* out, size_t& len, uint32_t* sequence = nullptr);
    // Stores a record in the copy not in use, so the one before stays.
    // sequence, if given, is set to the new copy's sequence number
    bool SaveConfiguration(const uint8_t* record, size_t len, bool dry, uint32_t* sequence = nullptr);
    // Deletes it: Load and LoadPrevious then find none (protocol version 22:
    // RESTORE_DEFAULTS)
    bool DeleteConfiguration();
    // The longest record a copy holds
    size_t MaxConfigurationBytes() const { return configStore_.MaxPayload(); }

    // The sound list. Unreadable also when it decodes to no sounds; error
    // says why it did not decode
    LoadResult LoadSounds(std::vector<config::Sound>& sounds, config::Error& error);
    bool SaveSounds(const std::vector<config::Sound>& sounds, bool dry);
    bool DeleteSounds();

    // The settings, applied onto the given parameters (globalsettings.h)
    LoadResult LoadSettings(const std::vector<EffectParameter*>& settings);
    bool SaveSettings(const std::vector<EffectParameter*>& settings, bool dry);

    // A cab impulse response's record (core/config/cabir.h), into out (at
    // least kMaxCabIrBytes)
    LoadResult LoadCabIr(size_t slot, uint8_t* out, size_t& len);
    bool SaveCabIr(size_t slot, const uint8_t* record, size_t len, bool dry);
    bool DeleteCabIr(size_t slot, bool dry);

private:
    // Sets the dry flag for a write, and puts it back
    class DryWrite {
    public:
        DryWrite(bool* flag, bool dry) : flag_(dry ? flag : nullptr) {
            if (flag_) {
                was_ = *flag_;
                *flag_ = true;
            }
        }
        ~DryWrite() {
            if (flag_) *flag_ = was_;
        }

    private:
        bool* flag_;
        bool was_ = false;
    };

    storage::SlotStore soundStore_;
    storage::SlotStore configStore_;
    storage::SlotStore settingsStore_;
    storage::SlotStore cabIrStore_;
    bool* dryFlag_ = nullptr;
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_PEDALSTORE_H
