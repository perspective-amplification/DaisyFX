// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_COBS_H
#define PERSPECTIVE_CORE_LINK_COBS_H

// Consistent Overhead Byte Stuffing. Encoded data contains no 0x00 bytes, so
// 0x00 can delimit frames. Neither function writes the delimiter.

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace link {

constexpr size_t kCobsError = static_cast<size_t>(-1);

// Encodes len bytes from in to out and returns the encoded length. out must
// hold at least CobsMaxEncodedSize(len) bytes (see protocol.h).
size_t CobsEncode(const uint8_t* in, size_t len, uint8_t* out);

// Decodes len bytes from in (without the delimiter) to out. Returns the
// decoded length, or kCobsError if the input is malformed or the result
// would exceed outCapacity.
size_t CobsDecode(const uint8_t* in, size_t len, uint8_t* out, size_t outCapacity);

} // namespace link
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_COBS_H
