// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_VERSION_H
#define PERSPECTIVE_VERSION_H

#include <cstdint>

namespace perspective {

// Identifies this firmware project to the control app.
extern const char* const kFirmwareName;

// The git description of the build, for example "v0.2.0" for a tagged
// release or "v0.2.0-3-g1a2b3c4-dirty" for a development build. Release
// versions come only from git tags of the form vMAJOR.MINOR.PATCH.
extern const char* const kFirmwareVersion;

// Firmware identity record, stored in the binary so the control app can check
// a file before flashing it. The layout is fixed; see docs/firmware-update.md.
struct FirmwareIdentity {
    char    magic[8];     // "PAFWID01", not NUL-terminated
    uint8_t platform;     // link::Platform
    uint8_t reserved[3];
    char    name[20];     // NUL-padded
    char    version[64];  // NUL-padded
};
static_assert(sizeof(FirmwareIdentity) == 96, "FirmwareIdentity layout is fixed");

extern const FirmwareIdentity kFirmwareIdentity;

} // namespace perspective

#endif // PERSPECTIVE_VERSION_H
