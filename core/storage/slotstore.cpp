// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "slotstore.h"

#include "crc32.h"

namespace perspective {
namespace storage {

namespace {

constexpr uint8_t kFlagDeleted = 0x01;
constexpr size_t  kCrcOffset   = 16;

uint32_t GetU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t GetU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

void PutU32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

void PutU16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

} // namespace

SlotStore::Copy SlotStore::Check(size_t slot, int copy) {
    Copy result;
    uint8_t header[kHeaderSize];
    uint32_t offset = SectorOffset(slot, copy);
    if (!flash_.Read(offset, header, sizeof(header))) return result;

    uint16_t length = GetU16(header + 12);
    uint8_t  flags  = header[7];
    if (GetU32(header) != kMagic || GetU16(header + 4) != kFormat || header[6] != slot ||
        length > MaxPayload() || GetU16(header + 14) != 0 ||
        ((flags & kFlagDeleted) && length != 0)) {
        return result;
    }

    // CRC over the header (without its CRC field) and the payload, read in chunks
    uint32_t crc = Crc32(header, kCrcOffset);
    uint8_t chunk[128];
    for (size_t done = 0; done < length;) {
        size_t n = length - done < sizeof(chunk) ? length - done : sizeof(chunk);
        if (!flash_.Read(offset + static_cast<uint32_t>(kHeaderSize + done), chunk, n)) return result;
        crc = Crc32(chunk, n, crc);
        done += n;
    }
    if (crc != GetU32(header + kCrcOffset)) return result;

    result.valid = true;
    result.deleted = (flags & kFlagDeleted) != 0;
    result.sequence = GetU32(header + 8);
    result.length = length;
    return result;
}

int SlotStore::Newest(size_t slot, Copy copies[2]) {
    copies[0] = Check(slot, 0);
    copies[1] = Check(slot, 1);
    if (copies[0].valid && copies[1].valid) return copies[1].sequence > copies[0].sequence ? 1 : 0;
    if (copies[0].valid) return 0;
    if (copies[1].valid) return 1;
    return -1;
}

SlotStore::Status SlotStore::Load(size_t slot, uint8_t* out, size_t& len, uint32_t* sequence) {
    len = 0;
    if (slot >= slotCount_) return Status::Missing;
    Copy copies[2];
    int newest = Newest(slot, copies);
    if (newest < 0) return Status::Missing;
    if (copies[newest].deleted) return Status::Deleted;
    if (!flash_.Read(SectorOffset(slot, newest) + kHeaderSize, out, copies[newest].length)) {
        return Status::Missing;
    }
    len = copies[newest].length;
    if (sequence) *sequence = copies[newest].sequence;
    return Status::Present;
}

SlotStore::Status SlotStore::LoadPrevious(size_t slot, uint8_t* out, size_t& len, uint32_t* sequence) {
    len = 0;
    if (slot >= slotCount_) return Status::Missing;
    Copy copies[2];
    int newest = Newest(slot, copies);
    if (newest < 0) return Status::Missing;
    int previous = newest == 0 ? 1 : 0;
    if (!copies[previous].valid) return Status::Missing;
    if (copies[previous].deleted) return Status::Deleted;
    if (!flash_.Read(SectorOffset(slot, previous) + kHeaderSize, out, copies[previous].length)) {
        return Status::Missing;
    }
    len = copies[previous].length;
    if (sequence) *sequence = copies[previous].sequence;
    return Status::Present;
}

bool SlotStore::Save(size_t slot, const uint8_t* payload, size_t len, uint32_t* sequence) {
    if (len == 0 || len > MaxPayload()) return false;
    return Write(slot, 0, payload, len, sequence);
}

bool SlotStore::Delete(size_t slot) {
    return Write(slot, kFlagDeleted, nullptr, 0);
}

bool SlotStore::Write(size_t slot, uint8_t flags, const uint8_t* payload, size_t len, uint32_t* writtenSequence) {
    if (slot >= slotCount_) return false;
    Copy copies[2];
    int newest = Newest(slot, copies);
    int target = newest == 0 ? 1 : 0;
    uint32_t sequence = newest < 0 ? 1 : copies[newest].sequence + 1;

    uint8_t header[kHeaderSize];
    PutU32(header, kMagic);
    PutU16(header + 4, kFormat);
    header[6] = static_cast<uint8_t>(slot);
    header[7] = flags;
    PutU32(header + 8, sequence);
    PutU16(header + 12, static_cast<uint16_t>(len));
    PutU16(header + 14, 0);
    uint32_t crc = Crc32(header, kCrcOffset);
    if (len > 0) crc = Crc32(payload, len, crc);
    PutU32(header + kCrcOffset, crc);

    // Only the sectors the record needs
    uint32_t offset = SectorOffset(slot, target);
    size_t sectors = (kHeaderSize + len + Flash::kSectorSize - 1) / Flash::kSectorSize;
    for (size_t i = 0; i < sectors; ++i) {
        if (!flash_.EraseSector(offset + static_cast<uint32_t>(i * Flash::kSectorSize))) return false;
    }
    if (len > 0 && !flash_.Program(offset + kHeaderSize, payload, len)) return false;
    // The header last: until it is written, this copy is not valid
    if (!flash_.Program(offset, header, kHeaderSize)) return false;

    // Read back
    Copy written = Check(slot, target);
    if (!written.valid || written.sequence != sequence || written.length != len) return false;
    if (len > 0) {
        uint8_t chunk[128];
        for (size_t done = 0; done < len;) {
            size_t n = len - done < sizeof(chunk) ? len - done : sizeof(chunk);
            if (!flash_.Read(offset + static_cast<uint32_t>(kHeaderSize + done), chunk, n)) return false;
            for (size_t i = 0; i < n; ++i) {
                if (chunk[i] != payload[done + i]) return false;
            }
            done += n;
        }
    }
    if (writtenSequence) *writtenSequence = sequence;
    return true;
}

} // namespace storage
} // namespace perspective
