// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_CHAIN_CHAIN_H
#define PERSPECTIVE_CORE_CHAIN_CHAIN_H

// The chain record (docs/design/chains.md): a tree of series, parallel
// and split blocks over primitive effects, with fixed values, the chain's own
// controls, mappings from controls to parameters and starting values for
// inner parameters. One binary format for
// factory chains, uploads and flash.
//
// This file knows nothing about effects: Decode() checks that a record is
// well formed, ChainEffect checks it against the effects it builds.
// Foreground only.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace perspective {
namespace chain {

constexpr uint8_t kFormat      = 2;    // Written when a chain has starting values
constexpr uint8_t kFormatPlain = 1;    // Written when it has none; read as well
constexpr size_t  kKeyLen      = 16;   // NUL-terminated, as an effect's type key
constexpr size_t  kNameLen     = 24;   // NUL-terminated
constexpr size_t  kOptionLen   = 16;   // Enum option as shown on the pedal
constexpr size_t  kMaxNodes    = 32;
constexpr size_t  kMaxDepth    = 6;    // Node 0 is at depth 0
constexpr size_t  kMaxControls = 32;
constexpr size_t  kMaxFixed    = 128;
constexpr size_t  kMaxMappings = 64;
constexpr size_t  kMaxStarts   = 64;
constexpr size_t  kMaxOptions  = 16;
constexpr uint8_t kNone        = 255;
constexpr uint8_t kMaxControlId = 127; // Block parameters use IDs from 128

// Split (protocol version 20): two children, the left channel through the first
// and the right through the second. A side may be a series block with no
// children, which is dry
enum class NodeKind : uint8_t { Effect = 0, Series = 1, Parallel = 2, Split = 3 };

struct Node {
    NodeKind kind = NodeKind::Series;
    uint8_t  parent = kNone;
    char     key[kKeyLen] = {};    // Effect nodes: the primitive's type key
};

// A value the chain sets on an inner parameter: a fixed value, set once and
// the chain's own, or a starting value (format 2), which becomes the
// parameter's default in this chain and stays editable by sounds and the app
struct Fixed {
    uint8_t node = 0;
    uint8_t id = 0;
    float   value = 0.0f;
};

// Control flags
constexpr uint8_t kControlPrimary  = 0x01;  // Primary for its macro role
constexpr uint8_t kControlWrap     = 0x02;  // Enum wraps
constexpr uint8_t kControlReversed = 0x04;  // E2 edits it the other way
constexpr uint8_t kControlScaled   = 0x08;  // Display value x scale

// Display row: below NUM_PARAMETER_ROWS (controls.h, 32; protocol version 17),
// or one of these
constexpr uint8_t kRowHidden = 255;
// The row after the highest one in use so far, in record order, as
// AddParameter() assigns; hidden if that reaches the row limit
constexpr uint8_t kRowAuto   = 254;

struct Option {
    char display[kOptionLen] = {};  // As shown on the pedal (may be font glyphs)
    char label[kNameLen] = {};      // Plain text for the app; empty if the same
};

struct Control {
    uint8_t id = 0;
    uint8_t kind = 0;        // 0 value, 1 enum, 2 time (ms), 3 integer
    uint8_t flags = 0;
    uint8_t binding = 0;     // 0 none, 1 knob (protocol version 13: no others)
    uint8_t control = kNone; // Knob index, below NUM_PANEL_KNOBS; kNone with no knob
    uint8_t curve = 0;       // Knob taper (PotCurve)
    uint8_t macroRole = 0;   // 0 none, 1 mix, 2 depth, 3 rate, 4 feedback, 5 subdivision
    uint8_t displayRow = kRowAuto;
    float min = 0.0f;
    float max = 1.0f;
    float def = 0.0f;
    float step = 0.01f;      // How far one click of E2 moves it when editing
    float scale = 1.0f;      // Display scale, with kControlScaled
    char name[kNameLen] = {};      // Display name, for example "K1 Mix"
    char altName[kNameLen] = {};   // Time: name in tempo mode; empty for none
    uint8_t modeToggle = kNone;    // Time: enum control selecting tempo mode
    uint8_t tempoLink = kNone;     // Time: value control holding the tempo in BPM
    uint8_t optionCount = 0;       // Enum only
    Option options[kMaxOptions];
};

enum class MappingKind : uint8_t {
    Linear = 0,      // offset + scale x value
    Reciprocal = 1,  // offset + scale / value (for example ms to BPM); skipped at 0
};

struct Mapping {
    uint8_t control = 0;
    uint8_t node = 0;
    uint8_t id = 0;
    MappingKind kind = MappingKind::Linear;
    float scale = 1.0f;
    float offset = 0.0f;
    uint8_t condControl = kNone;  // Applies only while this enum control...
    uint8_t condOption = 0;       // ...has this option
};

struct Spec {
    char key[kKeyLen] = {};
    char name[kNameLen] = {};
    uint16_t schemaVersion = 1;
    uint8_t flags = 0;
    uint8_t tempoControl = kNone;  // Control tap tempo writes, in BPM
    uint8_t envelopeNode = kNone;  // Node the LED's envelope follows
    uint8_t pulseNode = kNone;     // Node the LED's tempo pulse follows
    std::vector<Node> nodes;       // Pre-order; node 0 is a block
    std::vector<Fixed> fixed;
    std::vector<Control> controls;
    std::vector<Mapping> mappings;
    std::vector<Fixed> starts;     // Starting values: nodes 1 and later only

    const Control* FindControl(uint8_t id) const;
};

enum class Error : uint8_t {
    None = 0,
    Truncated,       // The record ends early or has bytes left over
    BadFormat,       // Unknown format number
    BadString,       // Too long, or characters a key or name may not have
    BadTree,         // Not a pre-order tree with a block at node 0, or too deep
    TooMany,         // A count above its limit
    BadControl,      // Duplicate or out-of-range ID, bad kind, range or links
    BadReference,    // A node, control or option that does not exist
};

const char* ErrorName(Error error);

// Checks the record and fills spec. On failure, spec is incomplete.
Error Decode(const uint8_t* buf, size_t len, Spec& spec);

// Checks a spec as Decode() would, for one built in code.
Error Validate(const Spec& spec);

// Writes the record. Returns its length, or 0 if it does not fit in cap.
size_t Encode(const Spec& spec, uint8_t* buf, size_t cap);

// Depth of each node (node 0 at 0), for a valid spec
size_t NodeDepth(const Spec& spec, size_t node);

} // namespace chain
} // namespace perspective

#endif // PERSPECTIVE_CORE_CHAIN_CHAIN_H
