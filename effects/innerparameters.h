// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_INNERPARAMETERS_H
#define PERSPECTIVE_INNERPARAMETERS_H

// A chain's inner parameters: those of the effects inside it, node 1 and
// later, numbered in pre-order as the control protocol numbers them
// (core/describe). One is editable if the chain marked it so when it built
// (EffectParameter::IsInnerEditable()): not internal (a block's settings)
// and not set by the chain. Editable ones are saved in sounds and set by
// the control app.

#include <cstddef>
#include <cstdint>

#include "effect.h"
#include "../parameters/effectparameter.h"

namespace perspective {

inline bool IsEditableInner(const EffectParameter* p) { return p && p->IsInnerEditable() && !p->IsInternal(); }

namespace detail {
// Nodes past the protocol's 32 are not numbered, as in core/describe
constexpr size_t kMaxInnerNodes = 32;

template <typename Fn>
void VisitNodes(Effect* effect, size_t& next, Fn& fn) {
    if (!effect || next >= kMaxInnerNodes) return;
    uint8_t node = static_cast<uint8_t>(next++);
    fn(node, effect);
    for (size_t i = 0; i < effect->GetChildCount(); i++) VisitNodes(effect->GetChild(i), next, fn);
}
}  // namespace detail

// Calls fn(node, parameter) for each editable inner parameter, in node
// order, then in each node's parameter order
template <typename Fn>
void ForEachInnerParameter(Effect* effect, Fn fn) {
    size_t next = 0;
    auto visit = [&](uint8_t node, Effect* e) {
        if (node == 0) return;
        for (size_t i = 0; i < e->GetParameterCount(); i++) {
            EffectParameter* p = e->GetParameter(i);
            if (IsEditableInner(p)) fn(node, p);
        }
    };
    detail::VisitNodes(effect, next, visit);
}

// The parameter with this ID on this node (1 and later), whether editable
// or not; nullptr if there is none
inline EffectParameter* FindInnerParameter(Effect* effect, uint8_t node, uint8_t id) {
    EffectParameter* found = nullptr;
    size_t next = 0;
    auto visit = [&](uint8_t n, Effect* e) {
        if (n == node && n != 0) found = e->FindParameterById(id);
    };
    detail::VisitNodes(effect, next, visit);
    return found;
}

}  // namespace perspective

#endif  // PERSPECTIVE_INNERPARAMETERS_H
