// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_STORAGE_CRC32_H
#define PERSPECTIVE_CORE_STORAGE_CRC32_H

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace storage {

// CRC-32 (IEEE 802.3, as in zip and PNG): reflected polynomial 0xEDB88320,
// initial value and final XOR 0xFFFFFFFF. Check value for "123456789" is
// 0xCBF43926. To continue a CRC over more data, pass the previous result.
uint32_t Crc32(const void* data, size_t len, uint32_t crc = 0);

} // namespace storage
} // namespace perspective

#endif // PERSPECTIVE_CORE_STORAGE_CRC32_H
