// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_TESTS_HOST_FAKEFLASH_H
#define PERSPECTIVE_TESTS_HOST_FAKEFLASH_H

// A fake NOR flash for the host tests

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/storage/flash.h"

// NOR flash: erase sets bytes to 0xFF, programming can only clear bits.
// Programming can be made to stop after a number of bytes (a power cut) or
// to fail outright.
class FakeFlash : public perspective::storage::Flash {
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

#endif // PERSPECTIVE_TESTS_HOST_FAKEFLASH_H
