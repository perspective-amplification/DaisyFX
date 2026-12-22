// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_CONFIG_CABIR_H
#define PERSPECTIVE_CORE_CONFIG_CABIR_H

// A cabinet impulse response (IR) as PUT_CAB_IR sends it and the pedal stores
// it (docs/protocol.md, "Cab impulse responses"): format u8, name (string with
// u8 length), gain f32, sample count u16, then the samples as signed 24-bit
// little-endian numbers, at the pedal's 48 kHz. Pure, so the host tests run it.

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace config {

constexpr uint8_t kCabIrFormat     = 1;
constexpr size_t  kCabIrMaxSamples = 2048;
constexpr size_t  kCabIrNameLen    = 24;     // With its terminator
constexpr float   kCabIrMaxGain    = 16.0f;
constexpr size_t  kCabIrMaxBytes   = 1 + 1 + (kCabIrNameLen - 1) + 4 + 2 + 3 * kCabIrMaxSamples;

struct CabIr {
    char name[kCabIrNameLen] = {};
    float gain = 1.0f;
    uint16_t samples = 0;           // 1 to kCabIrMaxSamples; 0 for no IR
    const uint8_t* data = nullptr;  // Into the record: 3 bytes a sample
};

// False, with ir empty, for a record this firmware does not read: another
// format, a length that does not match, a name with a control character, no
// samples or too many, all of them 0, or a gain not above 0 or over the
// maximum.
bool DecodeCabIr(const uint8_t* record, size_t len, CabIr& ir);

// Sample i of a decoded IR, from -1 to 1, the gain not applied
float CabIrSample(const CabIr& ir, size_t i);

// A CAB_IRS reply: what each slot holds (samples 0 for an empty one) and which
// is playing (0 the filters, else the slot from 1). 0 if cap is too small.
size_t WriteCabIrs(const CabIr* slots, uint8_t slotCount, uint8_t playing, uint8_t* buf, size_t cap);

} // namespace config
} // namespace perspective

#endif // PERSPECTIVE_CORE_CONFIG_CABIR_H
