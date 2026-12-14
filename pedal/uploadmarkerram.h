// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_UPLOADMARKERRAM_H
#define PERSPECTIVE_PEDAL_UPLOADMARKERRAM_H

// Where the upload marker (core/config/uploadmarker.h) lives: the last 12
// bytes of the STM32H750's 4 KB backup SRAM (0x38800000). It keeps its
// contents through a reset, NVIC_SystemReset() included, while the pedal
// has power, which is why libDaisy keeps the bootloader's boot_info at the
// start of it (its .backup_sram section, 12 bytes); the marker is at the
// other end, outside that section, so it never moves boot_info. libDaisy's
// MPU setup makes the region uncached and unbuffered, so a write reaches it
// before the reset. The backup regulator is not enabled, so after a power
// cycle it holds whatever it powers up with, which the marker's check word
// rejects. Unverified on hardware: that it survives the reset through the
// Daisy bootloader, and that power-up leaves no marker.

#include <cstdint>

namespace perspective {

// The marker's words, with access to the backup SRAM enabled (as the Daisy
// bootloader v6 leaves it; libDaisy's System::InitBackupSram())
volatile uint32_t* UploadMarkerWords();

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_UPLOADMARKERRAM_H
