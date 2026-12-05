// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "version.h"

#include "core/link/protocol.h"
#include "platform.h"

// The Makefile rebuilds this file on every build so the git description is
// current, and passes it as a quoted string.
#ifndef FIRMWARE_GIT_DESCRIBE
#define FIRMWARE_GIT_DESCRIBE "unknown"
#endif

static_assert(sizeof(FIRMWARE_GIT_DESCRIBE) <= 64, "Version string too long for FirmwareIdentity");

namespace perspective {

#if defined(PERSPECTIVE_PLATFORM_AMP)
constexpr link::Platform kPlatform = link::Platform::Amp;
#else
constexpr link::Platform kPlatform = link::Platform::Stereo;
#endif

// "used" keeps the record even if nothing else referred to it; the magic
// appears nowhere else in the binary, so the app can find it by searching.
__attribute__((used)) const FirmwareIdentity kFirmwareIdentity = {
    {'P', 'A', 'F', 'W', 'I', 'D', '0', '1'},
    static_cast<uint8_t>(kPlatform),
    {0, 0, 0},
    "DaisyFX",
    FIRMWARE_GIT_DESCRIBE,
};

const char* const kFirmwareName    = kFirmwareIdentity.name;
const char* const kFirmwareVersion = kFirmwareIdentity.version;

} // namespace perspective
