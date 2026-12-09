// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_STORAGE_FLASH_H
#define PERSPECTIVE_CORE_STORAGE_FLASH_H

// NOR flash as storage code sees it, so the storage logic can be tested on a
// PC against a fake. Offsets are from the start of the flash device.
// Foreground only: never use from the audio callback.

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace storage {

class Flash {
public:
    static constexpr size_t kSectorSize = 4096;

    virtual ~Flash() = default;

    // Copies len bytes at offset into dst. Reads after Program() or
    // EraseSector() return the new contents.
    virtual bool Read(uint32_t offset, void* dst, size_t len) = 0;

    // Sets the kSectorSize-aligned sector at offset to 0xFF.
    virtual bool EraseSector(uint32_t offset) = 0;

    // Programs len bytes at offset, which must be erased.
    virtual bool Program(uint32_t offset, const void* src, size_t len) = 0;
};

} // namespace storage
} // namespace perspective

#endif // PERSPECTIVE_CORE_STORAGE_FLASH_H
