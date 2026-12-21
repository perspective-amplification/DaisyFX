// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_UI_SETTINGSMENU_H
#define PERSPECTIVE_UI_SETTINGSMENU_H

// The settings menu's state (protocol version 19), worked as a sound's
// parameters are: encoder 1 selects a setting and its push starts or ends
// editing, encoder 2 edits the selected one, and the knobs set the settings
// on them, with pickup. Pure, so the host tests cover it; PedalSettings draws
// it and applies the values.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../controls.h"
#include "../parameters/effectparameter.h"
#include "knobpickup.h"
#include "parameterinput.h"
#include "rowview.h"

namespace perspective {

class SettingsMenu {
public:
    explicit SettingsMenu(const std::vector<EffectParameter*>& settings) : rows_{settings} {}

    // The first setting selected, the view at the top, every knob waiting
    void Open() {
        editing_ = false;
        firstRow_ = 0;
        knobsMoved_ = 0;
        pickups_.ArmAll();
        selected_ = rowview::FirstInRowOrder(&rows_);
        Follow();
    }

    // Encoder 1: the next (steps > 0) or previous setting, wrapping, the view
    // following. False if nothing moved: the selection is locked while editing
    bool Turn(int steps) {
        if (editing_ || steps == 0) return false;
        int next = rowview::AdjacentInRowOrder(&rows_, selected_, steps > 0 ? 1 : -1);
        if (next < 0) return false;
        selected_ = next;
        Follow();
        return true;
    }

    void SetEditing(bool editing) { editing_ = editing && Selected(); }
    bool Editing() const { return editing_; }

    // Encoder 2: changes the selected setting while editing, a value by its
    // step size (in its own units). True if its value changed. The knob on it
    // then waits to be picked up
    bool Adjust(int steps) {
        EffectParameter* p = Selected();
        if (!editing_ || !p || steps == 0) return false;
        const float before = p->GetValue();
        if (p->GetKind() == ParameterKind::VALUE) {
            p->SetValue(before + static_cast<float>(steps) * p->GetStepSize());
        } else if (steps > 0) {
            p->Increment(steps);
        } else {
            p->Decrement(-steps);
        }
        if (p->GetValue() == before) return false;
        pickups_.Arm(p);
        return true;
    }

    // A knob moved to position (0-1). Returns the setting it changed, or
    // nullptr: none on it, waiting to be picked up, or the same value
    EffectParameter* Knob(int knob, float position) {
        if (knob < 0 || knob >= NUM_PANEL_KNOBS) return nullptr;
        knobsMoved_ |= static_cast<uint8_t>(1u << knob);
        for (EffectParameter* p : rows_.settings) {
            if (!OnKnob(p) || p->GetIndex() != knob) continue;
            const float before = p->GetValue();
            if (!pickups_.Offer(p, p->ValueForKnob(position), before, PickupTolerance(p))) return nullptr;
            p->SetNormalizedValueWithCurve(position);
            return p->GetValue() != before ? p : nullptr;
        }
        return nullptr;
    }

    // The app set this setting: its knob waits to be picked up
    void NoteSet(const EffectParameter* p) { pickups_.Arm(p); }

    EffectParameter* Selected() const {
        return selected_ >= 0 ? rows_.GetParameter(static_cast<size_t>(selected_)) : nullptr;
    }
    // The setting shown on a row, or nullptr
    EffectParameter* AtRow(int row) const {
        for (size_t i = 0; i < rows_.GetParameterCount(); i++) {
            if (rowview::RowOf(&rows_, i) == row) return rows_.GetParameter(i);
        }
        return nullptr;
    }
    int FirstRow() const { return firstRow_; }
    int RowsUsed() const { return rowview::RowsUsed(&rows_); }

    // A bit for each knob with a setting that waits to be picked up
    uint8_t KnobsWaiting() const {
        uint8_t bits = 0;
        for (const EffectParameter* p : rows_.settings) {
            if (OnKnob(p) && p->GetIndex() >= 0 && p->GetIndex() < NUM_PANEL_KNOBS && pickups_.Waiting(p)) {
                bits |= static_cast<uint8_t>(1u << p->GetIndex());
            }
        }
        return bits;
    }
    // A bit for each knob moved since Open(): it is no longer where the
    // effect's parameter on it was left
    uint8_t KnobsMoved() const { return knobsMoved_; }

private:
    // The settings as rowview reads an effect's parameters. Settings on one
    // row are one item, the first of them (the expression pedal's heel and toe)
    struct Rows {
        const std::vector<EffectParameter*>& settings;
        size_t GetParameterCount() const { return settings.size(); }
        EffectParameter* GetParameter(size_t i) const {
            if (i >= settings.size()) return nullptr;
            for (size_t k = 0; k < i; k++) {
                if (settings[k]->GetDisplayIndex() == settings[i]->GetDisplayIndex()) return nullptr;
            }
            return settings[i];
        }
    };

    static bool OnKnob(const EffectParameter* p) { return p->GetControlBinding() == ControlBinding::POTENTIOMETER; }

    void Follow() {
        if (selected_ < 0) return;
        firstRow_ = rowview::FirstRowToShow(firstRow_, rowview::RowOf(&rows_, static_cast<size_t>(selected_)),
                                            NUM_DISPLAY_ROWS);
    }

    Rows        rows_;
    KnobPickups pickups_;
    int         selected_ = -1;
    bool        editing_ = false;
    int         firstRow_ = 0;
    uint8_t     knobsMoved_ = 0;
};

} // namespace perspective

#endif // PERSPECTIVE_UI_SETTINGSMENU_H
