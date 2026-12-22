// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "cabir.h"

#include <cmath>
#include <cstring>

namespace perspective {
namespace config {

bool DecodeCabIr(const uint8_t* record, size_t len, CabIr& ir) {
    ir = CabIr{};
    if (!record || len < 2 || record[0] != kCabIrFormat) return false;
    const size_t nameLen = record[1];
    if (nameLen >= kCabIrNameLen || len < 2 + nameLen + 6) return false;
    const uint8_t* name = record + 2;
    for (size_t i = 0; i < nameLen; i++) {
        if (name[i] < 0x20 || name[i] == 0x7F) return false;
    }
    const uint8_t* rest = name + nameLen;
    float gain;
    std::memcpy(&gain, rest, sizeof(gain));  // Little-endian, as the target and the host are
    const size_t samples = static_cast<size_t>(rest[4] | (rest[5] << 8));
    const uint8_t* data = rest + 6;
    if (!std::isfinite(gain) || gain <= 0.0f || gain > kCabIrMaxGain) return false;
    if (samples == 0 || samples > kCabIrMaxSamples || len != 2 + nameLen + 6 + 3 * samples) return false;
    bool silent = true;
    for (size_t i = 0; silent && i < 3 * samples; i++) silent = data[i] == 0;
    if (silent) return false;

    std::memcpy(ir.name, name, nameLen);
    ir.gain = gain;
    ir.samples = static_cast<uint16_t>(samples);
    ir.data = data;
    return true;
}

float CabIrSample(const CabIr& ir, size_t i) {
    const uint8_t* p = ir.data + 3 * i;
    const int32_t value = static_cast<int32_t>(static_cast<uint32_t>(p[0]) << 8 | static_cast<uint32_t>(p[1]) << 16
                                               | static_cast<uint32_t>(p[2]) << 24);
    return static_cast<float>(value) / 2147483648.0f;
}

size_t WriteCabIrs(const CabIr* slots, uint8_t slotCount, uint8_t playing, uint8_t* buf, size_t cap) {
    if (cap < 4) return 0;
    size_t pos = 0;
    buf[pos++] = slotCount;
    buf[pos++] = static_cast<uint8_t>(kCabIrMaxSamples & 0xFF);
    buf[pos++] = static_cast<uint8_t>(kCabIrMaxSamples >> 8);
    buf[pos++] = playing;
    for (size_t i = 0; i < slotCount; i++) {
        const size_t nameLen = std::strlen(slots[i].name);
        if (cap - pos < 3 + nameLen) return 0;
        buf[pos++] = static_cast<uint8_t>(slots[i].samples & 0xFF);
        buf[pos++] = static_cast<uint8_t>(slots[i].samples >> 8);
        buf[pos++] = static_cast<uint8_t>(nameLen);
        std::memcpy(buf + pos, slots[i].name, nameLen);
        pos += nameLen;
    }
    return pos;
}

} // namespace config
} // namespace perspective
