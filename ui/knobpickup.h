// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_UI_KNOBPICKUP_H
#define PERSPECTIVE_UI_KNOBPICKUP_H

// Soft take-over for a knob whose parameter value was set some other way (an
// effect or preset change, or the control app). Once armed, the knob is
// ignored until the value it would set reaches the stored value or passes
// through it, so the parameter never jumps.
//
// Values are in the parameter's own units (EffectParameter::ValueForKnob()),
// so pot curves and enum steps need no special handling.

#include <cmath>

namespace perspective {

class KnobPickup {
public:
    // Ignore the knob until it reaches or passes the stored value
    void Arm() {
        caught_ = false;
        havePrevious_ = false;
    }

    bool IsCaught() const { return caught_; }

    // Called when the knob moves. knobValue is the value its position would
    // set; current is the stored value. Within tolerance counts as reached.
    // Returns true if the knob now controls the parameter.
    bool Offer(float knobValue, float current, float tolerance) {
        if (caught_) return true;
        float offset = knobValue - current;
        bool reached = std::fabs(offset) <= tolerance;
        bool crossed = havePrevious_ && (previous_ - current) * offset < 0.0f;
        if (reached || crossed) caught_ = true;
        previous_ = knobValue;
        havePrevious_ = true;
        return caught_;
    }

private:
    bool  caught_       = true;
    bool  havePrevious_ = false;
    float previous_     = 0.0f;
};

} // namespace perspective

#endif // PERSPECTIVE_UI_KNOBPICKUP_H
