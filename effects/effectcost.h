// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_EFFECTCOST_H
#define PERSPECTIVE_EFFECTCOST_H

#include <cstdint>

namespace perspective {

// What an effect instance costs: heap and external RAM claimed while it was
// built and initialised, and the longest block it took to process
// (EffectBuilder, pedal/effectbuilder.h)
struct EffectCost {
    uint32_t heapBytes     = 0;
    uint32_t externalBytes = 0;
    uint32_t defaultTicks  = 0;  // Longest block at its default values
    uint32_t maxTicks      = 0;  // Longest block with every parameter at its maximum
    // The same, processing one channel, as inside a split block (protocol
    // version 20). Measured for effect types only; 0 for a chain
    uint32_t monoDefaultTicks = 0;
    uint32_t monoMaxTicks     = 0;
    bool     measured      = false;  // The ticks were measured
};

} // namespace perspective

#endif // PERSPECTIVE_EFFECTCOST_H
