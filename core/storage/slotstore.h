// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_STORAGE_SLOTSTORE_H
#define PERSPECTIVE_CORE_STORAGE_SLOTSTORE_H

// Numbered slots of up to MaxPayload() bytes each in flash, kept so that a
// power cut during a save loses at most that save.
//
// Each slot has two copies, A and B, each of one sector or, for a larger
// record (the sound list), several. A save erases the copy that is not the
// newest valid one and writes the record there with the next sequence number,
// then reads it back. A load uses the valid copy with the highest sequence
// number. A copy is valid when its header and CRC check out, so a copy cut
// short by a power cut is ignored and the other copy is used.
//
// Record layout, little-endian, at the start of a copy:
//   magic u32 ("SLOT"), format u16, slot u8, flags u8, sequence u32,
//   length u16, reserved u16 (0), crc u32 over the 16 bytes before it and
//   the payload, then the payload.
// Flag bit 0 marks a deleted slot (no payload).
//
// Foreground only. A save erases the sectors the record needs, which takes
// tens of milliseconds each.

#include <cstddef>
#include <cstdint>

#include "flash.h"

namespace perspective {
namespace storage {

class SlotStore {
public:
    static constexpr uint32_t kMagic      = 0x544F4C53;  // "SLOT"
    static constexpr uint16_t kFormat     = 1;
    static constexpr size_t   kHeaderSize = 20;
    // The payload a one-sector copy holds
    static constexpr size_t   kMaxPayload = Flash::kSectorSize - kHeaderSize;

    enum class Status {
        Missing,  // No valid copy: never written, or both copies damaged
        Deleted,  // The newest copy marks the slot deleted
        Present,  // The newest copy holds a payload
    };

    // base must be sector-aligned; the store uses 2 * slotCount *
    // sectorsPerCopy sectors.
    SlotStore(Flash& flash, uint32_t base, size_t slotCount, size_t sectorsPerCopy = 1)
        : flash_(flash), base_(base), slotCount_(slotCount), sectorsPerCopy_(sectorsPerCopy) {}

    size_t GetSlotCount() const { return slotCount_; }
    static constexpr size_t RegionSize(size_t slotCount, size_t sectorsPerCopy = 1) {
        return 2 * slotCount * sectorsPerCopy * Flash::kSectorSize;
    }
    // The longest payload a slot holds (the length field is 16 bits)
    size_t MaxPayload() const { return PayloadFor(sectorsPerCopy_); }
    // The payload a copy of this many sectors holds: the room Load() needs
    static constexpr size_t PayloadFor(size_t sectorsPerCopy) {
        size_t n = sectorsPerCopy * Flash::kSectorSize - kHeaderSize;
        return n < 0xFFFF ? n : 0xFFFF;
    }

    // Reads the newest valid copy. For Present, copies the payload into out
    // (which must hold MaxPayload() bytes) and sets len. sequence, if given,
    // is set to the copy's sequence number.
    Status Load(size_t slot, uint8_t* out, size_t& len, uint32_t* sequence = nullptr);

    // Reads the other copy, the one saved before the newest, if it is valid:
    // what Load() returned before the last save. Missing if there is none.
    Status LoadPrevious(size_t slot, uint8_t* out, size_t& len, uint32_t* sequence = nullptr);

    // Returns true once the record is written and read back intact.
    // sequence, if given, is set to the sequence number it was written with.
    bool Save(size_t slot, const uint8_t* payload, size_t len, uint32_t* sequence = nullptr);
    bool Delete(size_t slot);

private:
    struct Copy {
        bool     valid    = false;
        bool     deleted  = false;
        uint32_t sequence = 0;
        uint16_t length   = 0;
    };

    uint32_t SectorOffset(size_t slot, int copy) const {
        return base_ + static_cast<uint32_t>((2 * slot + copy) * sectorsPerCopy_ * Flash::kSectorSize);
    }
    Copy Check(size_t slot, int copy);
    // Index (0 or 1) of the newest valid copy, or -1
    int Newest(size_t slot, Copy copies[2]);
    bool Write(size_t slot, uint8_t flags, const uint8_t* payload, size_t len, uint32_t* sequence = nullptr);

    Flash&   flash_;
    uint32_t base_;
    size_t   slotCount_;
    size_t   sectorsPerCopy_;
};

} // namespace storage
} // namespace perspective

#endif // PERSPECTIVE_CORE_STORAGE_SLOTSTORE_H
