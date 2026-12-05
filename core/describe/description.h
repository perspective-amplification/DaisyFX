// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_DESCRIBE_DESCRIPTION_H
#define PERSPECTIVE_CORE_DESCRIBE_DESCRIPTION_H

// Serialises effects for the control protocol: the list of selectable
// effects, an effect's description tree and its current values. The byte
// layouts are specified in docs/protocol.md; keep the two in step.
//
// Each function writes one reply payload into buf, starting at a record or
// entry index so the app can page through data larger than one message. It
// writes as many whole records as fit and returns the payload length, or 0
// if the request is out of range or a single record cannot fit.
//
// Nodes are the effect and its children in pre-order: node 0 is the effect
// itself, then each child and its own children in turn. Parameter records
// follow the same order, a node's parameters after its node record.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../../effects/effect.h"

namespace perspective {
namespace describe {

// Record tags in an effect description
constexpr uint8_t kRecordNode      = 1;
constexpr uint8_t kRecordParameter = 2;

// Node routing
constexpr uint8_t kRoutingNone     = 0;   // Primitive effect, no children
constexpr uint8_t kRoutingSeries   = 1;
constexpr uint8_t kRoutingParallel = 2;

// Parameter flags
constexpr uint8_t kParamDerived  = 0x01;  // Set by the parent compound; edits are overwritten
constexpr uint8_t kParamPrimary  = 0x02;  // Primary instance of its macro role
constexpr uint8_t kParamWrap     = 0x04;  // Enum wraps at the ends
constexpr uint8_t kParamReversed = 0x08;  // Encoder direction reversed

constexpr uint8_t kNoIndex = 0xFF;

// EFFECT_LIST payload: selectable effects from start.
size_t WriteEffectList(const std::vector<Effect*>& effects, uint8_t start,
                       uint8_t* buf, size_t cap);

// EFFECT_DESCRIPTION payload: records of one effect from start.
size_t WriteDescription(Effect* effect, uint8_t effectIndex, uint16_t start,
                        uint8_t* buf, size_t cap);

// VALUES payload: current parameter values of one effect from start, in
// parameter record order.
size_t WriteValues(Effect* effect, uint8_t effectIndex, uint16_t start,
                   uint8_t* buf, size_t cap);

} // namespace describe
} // namespace perspective

#endif // PERSPECTIVE_CORE_DESCRIBE_DESCRIPTION_H
