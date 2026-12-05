// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_VERSION_H
#define PERSPECTIVE_VERSION_H

namespace perspective {

// Identifies this firmware project to the control app.
extern const char* const kFirmwareName;

// Release version plus build identifier, for example
// "0.1.0+pre-usb-control-3-g1a2b3c4-dirty". The release part is set in
// version.cpp; the build part comes from `git describe` in the Makefile.
extern const char* const kFirmwareVersion;

} // namespace perspective

#endif // PERSPECTIVE_VERSION_H
