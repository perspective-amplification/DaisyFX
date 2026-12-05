// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "version.h"

// The Makefile rebuilds this file on every build so the git description is
// current, and passes it as a quoted string.
#ifndef FIRMWARE_GIT_DESCRIBE
#define FIRMWARE_GIT_DESCRIBE "unknown"
#endif

#define PERSPECTIVE_FIRMWARE_RELEASE "0.1.0"

namespace perspective {

const char* const kFirmwareName    = "DaisyFX";
const char* const kFirmwareVersion = PERSPECTIVE_FIRMWARE_RELEASE "+" FIRMWARE_GIT_DESCRIBE;

} // namespace perspective
