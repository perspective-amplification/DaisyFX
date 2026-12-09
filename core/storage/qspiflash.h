// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_STORAGE_QSPIFLASH_H
#define PERSPECTIVE_CORE_STORAGE_QSPIFLASH_H

// The Daisy Seed's QSPI flash as storage::Flash.
//
// The QSPI peripheral normally runs memory-mapped, so reads are plain memory
// reads. Erasing and programming switch it to indirect-polling mode and back.
// That is safe because the firmware runs from SRAM (APP_TYPE=BOOT_SRAM), not
// from QSPI. The memory-mapped region is cacheable, so the data cache is
// invalidated over what was changed.

#include "daisy_seed.h"
#include "flash.h"

namespace perspective {
namespace storage {

class QspiFlash : public Flash {
public:
    QspiFlash(daisy::QSPIHandle& qspi, daisy::QSPIHandle::Config& config)
        : qspi_(qspi), config_(config) {}

    bool Read(uint32_t offset, void* dst, size_t len) override;
    bool EraseSector(uint32_t offset) override;
    bool Program(uint32_t offset, const void* src, size_t len) override;

private:
    bool SetMode(daisy::QSPIHandle::Config::Mode mode);
    void InvalidateCache(uint32_t offset, size_t len);

    daisy::QSPIHandle&         qspi_;
    daisy::QSPIHandle::Config& config_;
};

} // namespace storage
} // namespace perspective

#endif // PERSPECTIVE_CORE_STORAGE_QSPIFLASH_H
