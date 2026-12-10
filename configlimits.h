// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CONFIGLIMITS_H
#define PERSPECTIVE_CONFIGLIMITS_H

// Protocol version 8 (docs/protocol.md#limits): what a configuration can
// hold and what its parts cost, so the control app can warn while editing.
// The pedal still decides: PUT_CONFIGURATION and startup check for
// themselves. Pure encoding, so the host tests can run it.

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace limits {

// CPU, in per mille of a block: a chain at or over the warning is logged,
// one at or over the refusal is left out (EffectBuilder::ApplyCpuLimits()).
// Starting values, to be tuned on hardware.
constexpr uint16_t kWarnPerMille = 700;
constexpr uint16_t kRefusePerMille = 850;
// A cost not measured
constexpr uint16_t kUnknown = 0xFFFF;
// An effect type with no buffer pool: as many as the heap allows
constexpr uint8_t kNoLimit = 0xFF;

struct Limits {
    uint16_t blockUs = 0;
    uint16_t warnPerMille = kWarnPerMille;
    uint16_t refusePerMille = kRefusePerMille;
    uint32_t heapFree = 0;
    uint32_t heapReserve = 0;
    uint8_t maxChains = 0;
    uint8_t maxSounds = 0;
    uint8_t maxValues = 0;
    uint8_t maxNodes = 0;
    uint8_t maxMappings = 0;
    uint16_t maxConfigBytes = 0;
};

// A LIMITS reply. 0 if cap is too small.
size_t WriteLimits(const Limits& limits, uint8_t* buf, size_t cap);

enum class Table : uint8_t { EffectTypes = 0, Chains = 1 };

struct CostEntry {
    const char* key = nullptr;  // EffectTypes only
    uint8_t limit = kNoLimit;   // EffectTypes only
    uint8_t used = 0;           // EffectTypes only
    uint32_t heapBytes = 0;
    uint32_t externalBytes = 0;
    uint16_t defaultPerMille = kUnknown;
    uint16_t maxPerMille = kUnknown;
};

// ticks of a block's ticks, in per mille, at most kUnknown - 1
uint16_t PerMille(uint32_t ticks, float blockTicks);

// A COSTS reply: table, total, start, count, then as many entries from
// start as fit. 0 if start is past total or nothing fits.
size_t WriteCostsPage(Table table, const CostEntry* entries, size_t total, size_t start,
                      uint8_t* buf, size_t cap);

}  // namespace limits
}  // namespace perspective

#endif  // PERSPECTIVE_CONFIGLIMITS_H
