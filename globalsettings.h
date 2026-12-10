// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_GLOBALSETTINGS_H
#define PERSPECTIVE_GLOBALSETTINGS_H

// The settings menu's values, kept in flash across restarts
// (docs/design/presets-and-storage.md). The record is a format byte, a
// count, then (ID u8, value f32) pairs, using each setting's stable ID
// (EffectParameter::GetId()), so a setting added later needs no migration
// and a record from the other build loads: an unknown ID is ignored, a
// missing one keeps its default, and a value is clamped to its range.
// Pure, so the host tests can run it.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace perspective {

class EffectParameter;

namespace settings {

constexpr uint8_t kFormat = 1;

// The record for these settings. 0 if cap is too small.
size_t Encode(const std::vector<EffectParameter*>& settings, uint8_t* buf, size_t cap);

// Sets each setting the record has to its value. False, changing nothing,
// if the record is not one this firmware reads.
bool Apply(const uint8_t* buf, size_t len, const std::vector<EffectParameter*>& settings);

}  // namespace settings
}  // namespace perspective

#endif  // PERSPECTIVE_GLOBALSETTINGS_H
