// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_CONFIG_CONFIG_H
#define PERSPECTIVE_CORE_CONFIG_CONFIG_H

// The configuration record (docs/design/configurations.md): the chains a
// pedal builds at startup, in order, and its list of sounds. A chain entry
// is either a single effect, by type key, or a chain record
// (core/chain/chain.h). One binary format for the built-in default, uploads
// and flash.
//
// This file knows nothing about effects: Decode() checks that a record is
// well formed, and the startup code checks it against the effects it builds.
// Foreground only.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace perspective {
namespace config {

// Bump when a change would let an older configuration decode but behave
// wrongly, so the check refuses it (roadmap phase 7)
constexpr uint8_t kFormat = 1;

constexpr size_t kKeyLen    = 16;   // NUL-terminated, as an effect's type key
constexpr size_t kNameLen   = 24;   // NUL-terminated
constexpr size_t kMaxChains = 48;
constexpr size_t kMaxSounds = 64;
constexpr size_t kMaxValues = 64;   // Per sound, as a preset's

enum class ChainKind : uint8_t {
    Effect = 0,  // A single effect, by type key
    Chain  = 1,  // A chain record
};

struct ChainEntry {
    ChainKind kind = ChainKind::Effect;
    char key[kKeyLen] = {};          // The effect's type key, or the chain record's key
    const uint8_t* record = nullptr; // Chain: the chain record, inside the configuration's buffer
    size_t recordSize = 0;
};

// Sound flags
constexpr uint8_t kSoundUseTempo = 0x01;  // Apply its saved tempo when selected

struct SoundValue {
    uint8_t node = 0;
    uint8_t id = 0;
    float value = 0.0f;
};

// A chain with the values to apply to it: a preset record with flags
struct Sound {
    char chain[kKeyLen] = {};
    char name[kNameLen] = {};        // Empty: the chain's name
    uint8_t flags = 0;
    uint16_t schemaVersion = 0;      // The chain's, when the values were saved; 0 with no values
    std::vector<SoundValue> values;  // Only those that differ from the defaults need be here
};

struct Configuration {
    char name[kNameLen] = {};
    std::vector<ChainEntry> chains;
    std::vector<Sound> sounds;

    // The chain with this key, or -1
    int FindChain(const char* key) const;
};

enum class Error : uint8_t {
    None = 0,
    Truncated,       // The record ends early or has bytes left over
    BadFormat,       // Unknown format number or chain kind
    BadString,       // Too long, or characters a key or name may not have
    TooMany,         // A count above its limit
    DuplicateKey,    // Two chains with one key
    BadChain,        // A chain record that does not decode, or whose key differs from its entry's
    BadReference,    // A sound naming a chain the configuration does not have
    BadValue,        // A value that is not finite, or a repeated (node, ID)
};

const char* ErrorName(Error error);

// Checks the record and fills configuration, whose chain entries point into
// buf: keep buf for as long as they are used. On failure, configuration is
// incomplete.
Error Decode(const uint8_t* buf, size_t len, Configuration& configuration);

// Writes the record. Returns its length, or 0 if it does not fit in cap.
size_t Encode(const Configuration& configuration, uint8_t* buf, size_t cap);

// The sound list as the pedal stores it, apart from the chains, so a save on
// the pedal writes only the sounds: a format byte, then the sounds as in a
// configuration record. Decode does not check that the chains exist: a
// sound whose chain is missing is kept and shown as invalid.
constexpr uint8_t kSoundListFormat = 1;

// The longest a sound list can be: every sound with every value and a full name
constexpr size_t kMaxSoundListBytes = 2 + kMaxSounds * (kKeyLen + kNameLen + 4 + 6 * kMaxValues);

Error DecodeSoundList(const uint8_t* buf, size_t len, std::vector<Sound>& sounds);
size_t EncodeSoundList(const std::vector<Sound>& sounds, uint8_t* buf, size_t cap);

} // namespace config
} // namespace perspective

#endif // PERSPECTIVE_CORE_CONFIG_CONFIG_H
