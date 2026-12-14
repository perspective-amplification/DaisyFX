// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_CONFIG_UPLOADMARKER_H
#define PERSPECTIVE_CORE_CONFIG_UPLOADMARKER_H

// The upload marker (protocol version 18; docs/design/configurations.md):
// PUT_CONFIGURATION leaves it after storing a configuration, before the
// restart that builds it, naming the slot copy it wrote by its sequence
// number. The first startup takes it (reads and clears it), and leaves a
// chain out at the refuse level only when it builds the copy the marker
// names; every other startup uses the keep level.
//
// It is three words in memory that survives a reset but not a power cycle
// (pedal/uploadmarkerram.h): a magic number, the sequence number and its
// complement, so what that memory holds at power-up is not taken for a
// marker. Pure, so the host tests can run it.

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace config {

constexpr size_t   kUploadMarkerWords = 3;
constexpr uint32_t kUploadMarkerMagic = 0x444C5055;  // "UPLD"

inline void LeaveUploadMarker(volatile uint32_t* words, uint32_t sequence) {
    words[1] = sequence;
    words[2] = ~sequence;
    words[0] = kUploadMarkerMagic;  // Last: until it is written, no marker
}

// Reads the marker and clears it, so only the first startup sees it. False
// if there is none
inline bool TakeUploadMarker(volatile uint32_t* words, uint32_t& sequence) {
    const uint32_t magic = words[0];
    const uint32_t value = words[1];
    const uint32_t check = words[2];
    words[0] = 0;
    words[1] = 0;
    words[2] = 0;
    sequence = value;
    return magic == kUploadMarkerMagic && check == ~value;
}

// Whether building a stored copy is the first startup after its upload:
// the marker is there and names it. The built-in configuration is never
// uploaded, so it is never the first.
constexpr bool FirstBuildAfterUpload(bool marked, uint32_t markedSequence, uint32_t copySequence) {
    return marked && markedSequence == copySequence;
}

} // namespace config
} // namespace perspective

#endif // PERSPECTIVE_CORE_CONFIG_UPLOADMARKER_H
