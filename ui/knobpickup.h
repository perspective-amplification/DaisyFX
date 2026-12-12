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
#include <cstddef>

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

// A pickup for each parameter on a knob, so two parameters sharing a knob
// are each taken over only once the knob reaches their own value (protocol
// version 13). Parameters are keyed by address. ArmAll() forgets every
// pickup, and a parameter not seen since is armed: an effect or sound change
// arms them all. Foreground only.
class KnobPickups {
public:
    static constexpr size_t kCapacity = 32;

    void ArmAll() { count_ = 0; }

    void Arm(const void* param) {
        if (Entry* e = Find(param)) e->pickup.Arm();
    }

    // Whether the knob ignores this parameter until it reaches its value. A
    // parameter not seen since ArmAll() is armed; past kCapacity, none is.
    bool Waiting(const void* param) const {
        for (size_t i = 0; i < count_; i++) {
            if (entries_[i].param == param) return !entries_[i].pickup.IsCaught();
        }
        return count_ < kCapacity;
    }

    // As KnobPickup::Offer(), for this parameter. With more parameters on
    // knobs than kCapacity, the extra ones apply without a pickup.
    bool Offer(const void* param, float knobValue, float current, float tolerance) {
        Entry* e = Find(param);
        return e ? e->pickup.Offer(knobValue, current, tolerance) : true;
    }

private:
    struct Entry {
        const void* param = nullptr;
        KnobPickup  pickup;
    };

    // The parameter's entry, added armed if new; nullptr when full
    Entry* Find(const void* param) {
        for (size_t i = 0; i < count_; i++) {
            if (entries_[i].param == param) return &entries_[i];
        }
        if (count_ >= kCapacity) return nullptr;
        Entry& e = entries_[count_++];
        e.param = param;
        e.pickup = KnobPickup();
        e.pickup.Arm();
        return &e;
    }

    Entry  entries_[kCapacity];
    size_t count_ = 0;
};

} // namespace perspective

#endif // PERSPECTIVE_UI_KNOBPICKUP_H
