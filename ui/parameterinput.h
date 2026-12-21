// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_UI_PARAMETERINPUT_H
#define PERSPECTIVE_UI_PARAMETERINPUT_H

// How the panel's knobs take over a parameter, shared by play and the
// settings menu.

#include "../parameters/effectparameter.h"

namespace perspective {

// Pickup counts a knob as at the stored value within this fraction of the
// range; otherwise it must pass through it. Enum and integer values must match.
constexpr float kPickupTolerance = 0.005f;

inline float PickupTolerance(const EffectParameter* param) {
    ParameterKind kind = param->GetKind();
    if (kind == ParameterKind::ENUM || kind == ParameterKind::INTEGER) return 0.5f;
    return kPickupTolerance * (param->GetMax() - param->GetMin());
}

} // namespace perspective

#endif // PERSPECTIVE_UI_PARAMETERINPUT_H
