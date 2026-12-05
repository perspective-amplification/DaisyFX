// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_CRC16_H
#define PERSPECTIVE_CORE_LINK_CRC16_H

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace link {

// CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final XOR.
// Check value for "123456789" is 0x29B1.
uint16_t Crc16(const uint8_t* data, size_t len, uint16_t crc = 0xFFFF);

} // namespace link
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_CRC16_H
