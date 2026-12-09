// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "qspiflash.h"

#include <cstring>

namespace perspective {
namespace storage {

using Mode = daisy::QSPIHandle::Config::Mode;

bool QspiFlash::Read(uint32_t offset, void* dst, size_t len) {
    std::memcpy(dst, qspi_.GetData(offset), len);
    return true;
}

bool QspiFlash::EraseSector(uint32_t offset) {
    if (!SetMode(Mode::INDIRECT_POLLING)) return false;
    bool ok = qspi_.EraseSector(offset) == daisy::QSPIHandle::Result::OK;
    ok = SetMode(Mode::MEMORY_MAPPED) && ok;
    InvalidateCache(offset, kSectorSize);
    return ok;
}

bool QspiFlash::Program(uint32_t offset, const void* src, size_t len) {
    if (!SetMode(Mode::INDIRECT_POLLING)) return false;
    // Write() does not modify the buffer; its parameter is just not const
    bool ok = qspi_.Write(offset, static_cast<uint32_t>(len),
                          static_cast<uint8_t*>(const_cast<void*>(src))) == daisy::QSPIHandle::Result::OK;
    ok = SetMode(Mode::MEMORY_MAPPED) && ok;
    InvalidateCache(offset, len);
    return ok;
}

bool QspiFlash::SetMode(Mode mode) {
    qspi_.DeInit();
    config_.mode = mode;
    return qspi_.Init(config_) == daisy::QSPIHandle::Result::OK;
}

void QspiFlash::InvalidateCache(uint32_t offset, size_t len) {
    // The cache works in 32-byte lines
    uintptr_t start = reinterpret_cast<uintptr_t>(qspi_.GetData(offset)) & ~uintptr_t{31};
    uintptr_t end = reinterpret_cast<uintptr_t>(qspi_.GetData(offset)) + len;
    SCB_InvalidateDCache_by_Addr(reinterpret_cast<uint32_t*>(start), static_cast<int32_t>(end - start));
}

} // namespace storage
} // namespace perspective
