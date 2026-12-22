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

// CPU, in per mille of a block: a chain at or over the warning is logged.
// On the first startup after PUT_CONFIGURATION stored the configuration, one
// at or over the refusal is left out; on any other startup only one at or
// over keep (protocol version 18), and one between the two is kept with a
// warning (EffectBuilder::ApplyCpuLimits(), CheckChainCpu()). A chain's
// measurement varies by a point or two between startups: keep stops that
// making a configuration once accepted unusable. Kept after the measurement
// check's step 7 (2026-12-21): on stereo a chain at 92% played cleanly.
//
// The amp build keeps room for its cab's impulse response, which runs beside
// whatever chain is playing (protocol version 23): 128 us of a 1000 us block
// for the longest, measured 2026-12-22 (roadmap).
#if defined(PERSPECTIVE_PLATFORM_AMP)
constexpr uint16_t kCabPerMille = 130;
#else
constexpr uint16_t kCabPerMille = 0;
#endif
constexpr uint16_t kWarnPerMille = 700 - kCabPerMille;
#if defined(PERSPECTIVE_CPU_LIMIT_TEST)
// The measurement check's test build (make CPU_LIMIT_TEST=1, step 7): chains
// up to 96% are built, to find where the block runs out. Never released:
// its version ends in -cputest, which the release tool refuses.
constexpr uint16_t kRefusePerMille = 960;
constexpr uint16_t kKeepPerMille = 960;
#else
constexpr uint16_t kRefusePerMille = 850 - kCabPerMille;
constexpr uint16_t kKeepPerMille = 920 - kCabPerMille;
#endif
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
    uint16_t keepPerMille = kKeepPerMille;  // Protocol version 18
};

// A LIMITS reply. 0 if cap is too small.
size_t WriteLimits(const Limits& limits, uint8_t* buf, size_t cap);

// What the CPU limits make of a built chain at startup
enum class CpuCheck : uint8_t {
    Ok,
    Warn,            // At or over warn
    KeptOverRefuse,  // At or over refuse, under keep, on a startup that keeps
    LeftOut,         // At or over the level that applies
};

// The level a chain is left out at: refuse on the first startup after an
// upload, keep on any other
constexpr uint16_t LeaveOutPerMille(bool firstAfterUpload) {
    return firstAfterUpload ? kRefusePerMille : kKeepPerMille;
}

// perMille is the larger of the chain's two figures (COSTS table 1)
constexpr CpuCheck CheckChainCpu(uint16_t perMille, bool firstAfterUpload) {
    if (perMille >= LeaveOutPerMille(firstAfterUpload)) return CpuCheck::LeftOut;
    if (perMille >= kRefusePerMille) return CpuCheck::KeptOverRefuse;
    if (perMille >= kWarnPerMille) return CpuCheck::Warn;
    return CpuCheck::Ok;
}

enum class Table : uint8_t { EffectTypes = 0, Chains = 1 };

struct CostEntry {
    const char* key = nullptr;  // EffectTypes only
    uint8_t limit = kNoLimit;   // EffectTypes only
    uint8_t used = 0;           // EffectTypes only
    uint32_t heapBytes = 0;
    uint32_t externalBytes = 0;
    uint16_t defaultPerMille = kUnknown;
    uint16_t maxPerMille = kUnknown;
    uint16_t monoDefaultPerMille = kUnknown;  // EffectTypes only (protocol version 20)
    uint16_t monoMaxPerMille = kUnknown;      // EffectTypes only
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
