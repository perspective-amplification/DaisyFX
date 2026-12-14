// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "uploadmarkerram.h"

#include "daisy_seed.h"

#include "../core/config/uploadmarker.h"

namespace perspective {

namespace {

constexpr uintptr_t kBackupSramBase  = 0x38800000;
constexpr uintptr_t kBackupSramBytes = 4096;
constexpr uintptr_t kMarkerAddress   = kBackupSramBase + kBackupSramBytes - config::kUploadMarkerWords * sizeof(uint32_t);

} // namespace

volatile uint32_t* UploadMarkerWords() {
    daisy::System::InitBackupSram();
    return reinterpret_cast<volatile uint32_t*>(kMarkerAddress);
}

} // namespace perspective
