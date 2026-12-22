// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_EFFECTPARAMETER_H
#define PERSPECTIVE_EFFECTPARAMETER_H

#include "daisy_seed.h"
#include <cstddef>
#include <cstdint>

using namespace daisy;

namespace perspective {

// Local clamp function to avoid std::clamp (C++17)
template<typename T>
inline constexpr const T& clamp(const T& v, const T& lo, const T& hi) {
    return (v < lo) ? lo : (hi < v) ? hi : v;
}

// What a parameter's value means and how it is stepped/displayed.
enum class ParameterKind {
    VALUE,      // Continuous float within [min, max]
    ENUM,       // Named discrete option, stored as an index [0, count)
    TIME,       // Millisecond duration, optionally edited/displayed as tempo (BPM)
    INTEGER     // Whole number within [min, max]
};

// Which physical control, if any, drives a parameter, set independently of
// its ParameterKind via BindPotentiometer/BindEncoder/BindButton. An effect's
// parameters are on a knob or on none (protocol version 13): encoder and
// button bindings are for the pedal's settings (pedal/pedalsettings.cpp).
enum class ControlBinding {
    NONE,
    POTENTIOMETER,
    ENCODER,
    BUTTON
};

enum class DisplayType {
    DEFAULT,
    SCALED
};

enum class PotCurve {
    LIN,
    LOG,
    LOG_A,
    REVERSE_LOG,
    W_TAPER,
    SQUARED,
    CUBED
};

// The characters a value has room for on the pedal's display. A longer option
// needs a short name, with the full one as its label for the control app
// (EnumParameter::SetOptionLabels()).
constexpr int kMaxValueChars = 6;

// Applies a potentiometer taper to a normalized (0..1) value.
float ApplyPotCurve(PotCurve curve, float normalizedValue);

// Semantic macro role for parameters that are statically mapped to the
// dedicated macro potentiometers (Mix/Depth/Rate/Feedback), plus Subdivision
// which stays encoder- or pot-controlled but is grouped with the other macros.
// Effects with two instances of the same macro (e.g. dual delay lines) tag
// the first instance as primary (macro-pot controllable) and the second as
// non-primary (encoder select/edit only).
enum class MacroRole {
    NONE,
    MIX,
    DEPTH,
    RATE,
    FEEDBACK,
    SUBDIVISION
};

// Base class for effect parameters.
//
// A parameter's ParameterKind (Value/Enum/Time/Integer) defines what its
// value means and how it is stepped and displayed. Independently, a
// ControlBinding defines which physical control - if any - drives it, set
// when the effect builds its parameter list: a knob (BindPotentiometer) or
// none for an effect's parameters, and also an encoder or an encoder's push
// for the pedal's settings. Any kind can be on a knob.
//
// NB: The displayIndex is used to determine the display order (0-based).
// displayIndex -1 = hidden (not displayed), -2 = auto-assign (default).
class EffectParameter {
public:
    EffectParameter(const char* name, float minValue, float maxValue, float defaultValue, int displayIndex = -2);
    virtual ~EffectParameter();

    // Getters
    float GetValue() const;
    float GetNormalizedValue() const;
    virtual const char* GetName() const;
    // The name without a leading physical control label such as "K1 ", "E2 "
    // or "EP ", for the control app; the display keeps GetName().
    const char* GetPlainName() const;
    float GetDefault() const;
    // A chain's starting value for an inner parameter replaces its default
    // in that chain (ChainEffect). Foreground, before the chain plays.
    void SetDefault(float value) { defaultValue_ = value; }

    // Stable identifier, unique within the owning effect. Set by
    // Effect::AddParameter(); presets and the control protocol use it
    // instead of the parameter's position.
    uint8_t GetId() const;
    void SetId(uint8_t id);
    float GetMin() const;
    float GetMax() const;
    int GetDisplayIndex() const;
    virtual ParameterKind GetKind() const = 0;
    virtual void GetValueAsString(char* buffer, size_t bufferSize) const;
    DisplayType GetDisplayType() const;

    // Display type configuration
    void SetDisplayType(DisplayType type);
    void SetScaleFactor(float scaleFactor);
    void SetRange(float minValue, float maxValue);

    // Setters
    virtual void SetValue(float value);
    void SetNormalizedValue(float normalizedValue);  // Set value from 0.0 to 1.0
    void SetDisplayIndex(int displayIndex);

    // Macro role tagging (used to statically map the first instance of a
    // Mix/Depth/Rate/Feedback parameter to its dedicated macro potentiometer)
    void SetMacroRole(MacroRole role, bool isPrimary = true);
    MacroRole GetMacroRole() const;
    bool IsMacroPrimary() const;

    // An internal parameter is part of how an effect is built, for example a
    // block's dry level in a chain: it is not saved in presets, not reset by
    // them, and the control app cannot set it.
    void SetInternal(bool internal);
    bool IsInternal() const;

    // An inner parameter belongs to an effect inside a chain. The chain marks
    // it editable when it builds, unless it sets it itself (a fixed value, a
    // mapping or tap tempo): then sounds save it and the control app sets it
    // (effects/innerparameters.h). Not editable by default, as a compound
    // sets its children's parameters.
    void SetInnerEditable(bool editable) { innerEditable_ = editable; }
    bool IsInnerEditable() const { return innerEditable_; }

    // ---- Control binding ----
    // Exactly one of these applies per parameter. Effects only bind knobs:
    // in play, E1 selects a parameter on the display and E2 edits it, with
    // the step size and reversal SetStepSize()/SetReversed() give, and E2's
    // push works a selected time parameter's mode toggle. Several parameters
    // may share a knob. BindEncoder() and BindButton() (a button event index,
    // such as ENCODER_2_BUTTON_IDX) are for settings only.
    void BindPotentiometer(int index, PotCurve curve = PotCurve::LIN);
    void BindEncoder(int index, float stepSize = 0.01f, bool reversed = false);
    void BindButton(int index);
    ControlBinding GetControlBinding() const;
    int GetIndex() const;  // Physical control index for the current binding, or -1 if unbound

    PotCurve GetCurve() const;
    void SetCurve(PotCurve curve);
    float GetStepSize() const;
    void SetStepSize(float stepSize);
    bool IsReversed() const;
    void SetReversed(bool reversed);

    // ---- Uniform control-driven interface ----
    // Called by the UI layer when a bound potentiometer moves. Default
    // applies the bound curve across [min, max]; kinds whose value isn't a
    // plain curved float (Enum) override this to quantize to an option.
    virtual void SetNormalizedValueWithCurve(float normalizedValue);

    // The value SetNormalizedValueWithCurve() would set for this pot
    // position, without setting it. Used for knob pickup.
    virtual float ValueForKnob(float normalizedValue) const;

    // Called by the UI layer for relative encoder motion, and for the
    // generic "edit selected parameter" path regardless of binding.
    virtual void Increment(int steps = 1);
    virtual void Decrement(int steps = 1);

    // Called when a bound button is pressed (a setting), or E2's push for a
    // time parameter's mode toggle. Default is a no-op; Enum overrides this
    // to cycle to the next option.
    virtual void OnButtonPress();

protected:
    char* name_;
    uint8_t id_;
    float defaultValue_;
    float minValue_;
    float maxValue_;
    float currentValue_;
    int displayIndex_;
    DisplayType displayType_;
    float scaleFactor_;
    MacroRole macroRole_;
    bool macroPrimary_;
    bool internal_ = false;
    bool innerEditable_ = false;

    ControlBinding controlBinding_;
    int controlIndex_;
    PotCurve curve_;
    float stepSize_;
    bool reversed_;

private:
    uint32_t lastTurnTime_;
    float accelerationMultiplier_;

    static constexpr uint32_t ACCELERATION_THRESHOLD_MS = 300; // Time window for continuous turning
    static constexpr float MAX_ACCELERATION = 50.0f; // Maximum speed multiplier
    static constexpr float ACCELERATION_INCREMENT = 2.0f; // How much to increase multiplier per turn

    // Shared acceleration bookkeeping for the default (continuous) Increment/Decrement.
    float NextAcceleratedStep();
};

} // namespace perspective

#endif // PERSPECTIVE_EFFECTPARAMETER_H
