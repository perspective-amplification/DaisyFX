// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "pedalsettings.h"

#include <cmath>
#include <cstdio>

#include "../controls.h"
#include "../hardware.h"
#include "../core/link/log.h"
#include "../parameters/enumparameter.h"
#include "../parameters/integerparameter.h"
#include "../parameters/valueparameter.h"
#include "pedalstore.h"

namespace perspective {

PedalSettings::PedalSettings(Hardware& hardware, PedalStore& store) : hardware_(hardware), store_(store) {
    // Tuning reference (matches TunerEffect)
    tuningReference_ = new ValueParameter("E1 Tuner Ref", 420.0f, 460.0f, 440.0f, 2);
    tuningReference_->BindEncoder(ENCODER_1_IDX, 0.5f);
    settings_.push_back(tuningReference_);

    // Metronome volume (log taper)
    metronomeLevel_ = new ValueParameter("K1 Met Vol", 0.0f, 1.0f, 0.7f, 0);
    metronomeLevel_->BindPotentiometer(KNOB_1_IDX, PotCurve::LOG);
    settings_.push_back(metronomeLevel_);

    // Metronome mode (knob 2)
    static const char* kMetronomeModes[] = {"Bass", "Snare", "High", "Click"};
    metronomeMode_ = new EnumParameter("K2 Met Mode", kMetronomeModes, 4, 0, 1);
    metronomeMode_->BindPotentiometer(KNOB_2_IDX);
    settings_.push_back(metronomeMode_);

    // Bypass type (encoder 2)
    static const char* kBypassTypeLabels[] = {"Pass", "True"};
    bypassType_ = new EnumParameter("E2 Bypass", kBypassTypeLabels, 2, 0, 3);
    bypassType_->BindEncoder(ENCODER_2_IDX);
    settings_.push_back(bypassType_);

#if defined(PERSPECTIVE_PLATFORM_AMP)
    // Cab sim controls. The cab is permanently in circuit on channel 2, so
    // these are global settings rather than per-effect parameters. Low cut and
    // cone resonance are left at the cab's own defaults; these three are the
    // ones worth reaching for when matching a desk or a power amp.
    cabRolloff_ = new ValueParameter("K3 Cab Roll", 2500.0f, 7000.0f, 4200.0f, 4);
    cabRolloff_->BindPotentiometer(KNOB_3_IDX, PotCurve::LOG);
    settings_.push_back(cabRolloff_);

    cabPresence_ = new ValueParameter("K4 Cab Pres", -6.0f, 9.0f, 4.0f, 5);
    cabPresence_->BindPotentiometer(KNOB_4_IDX, PotCurve::LIN);
    settings_.push_back(cabPresence_);

    cabLevel_ = new ValueParameter("K5 Cab Vol", -12.0f, 12.0f, 0.0f, 6);
    cabLevel_->BindPotentiometer(KNOB_5_IDX, PotCurve::LIN);
    settings_.push_back(cabLevel_);
#endif

    // Stable IDs, saved with the values (settings::kId...): the menu's
    // settings above are their positions. Never renumber one; a new setting
    // takes the next.
    for (size_t i = 0; i < settings_.size(); i++) settings_[i]->SetId(static_cast<uint8_t>(i));

    // Start on the first sound or the last one used (encoder 2's push). The
    // binding holds the button event index; SETTINGS reports it as encoder
    // 1's push (core/describe)
    static const char* kStartOnLabels[] = {"First", "Last"};
    startOn_ = new EnumParameter("E2 Btn Start", kStartOnLabels, 2, 0, static_cast<int>(settings_.size()));
    startOn_->BindButton(ENCODER_2_BUTTON_IDX);
    startOn_->SetId(settings::kIdStartOn);
    settings_.push_back(startOn_);

    // The sound to start on: kept with the settings, not shown or set
    lastSound_ = new IntegerParameter("Last Sound", 0, static_cast<int>(config::kMaxSounds) - 1, 0, -1);
    lastSound_->SetInternal(true);
    lastSound_->SetId(settings::kIdLastSound);
    settings_.push_back(lastSound_);

    // Expression pedal calibration: set by a sweep in the menu or by the app
    expHeel_ = new ValueParameter("Exp Heel", 0.0f, 1.0f, settings::kDefaultExpHeel, -1);
    expHeel_->SetId(settings::kIdExpHeel);
    settings_.push_back(expHeel_);
    expToe_ = new ValueParameter("Exp Toe", 0.0f, 1.0f, settings::kDefaultExpToe, -1);
    expToe_->SetId(settings::kIdExpToe);
    settings_.push_back(expToe_);
}

PedalSettings::~PedalSettings() {
    for (EffectParameter* setting : settings_) delete setting;
}

float PedalSettings::TuningReference() const { return tuningReference_->GetValue(); }
float PedalSettings::MetronomeLevel() const { return metronomeLevel_->GetValue(); }
int PedalSettings::MetronomeMode() const { return static_cast<EnumParameter*>(metronomeMode_)->GetSelectedIndex(); }
bool PedalSettings::TrueBypass() const { return static_cast<EnumParameter*>(bypassType_)->GetSelectedIndex() == 1; }
void PedalSettings::SetTrueBypass(bool trueBypass) { bypassType_->SetValue(trueBypass ? 1.0f : 0.0f); }
#if defined(PERSPECTIVE_PLATFORM_AMP)
float PedalSettings::CabRolloff() const { return cabRolloff_->GetValue(); }
float PedalSettings::CabPresence() const { return cabPresence_->GetValue(); }
float PedalSettings::CabLevel() const { return cabLevel_->GetValue(); }
#endif
bool PedalSettings::StartOnLast() const { return startOn_->GetValue() >= 0.5f; }
size_t PedalSettings::LastSound() const { return static_cast<size_t>(lastSound_->GetValue()); }

void PedalSettings::Load() {
    switch (store_.LoadSettings(settings_)) {
        case PedalStore::LoadResult::Loaded:
            logging::Info("Settings: loaded");
            break;
        case PedalStore::LoadResult::Unreadable:
            logging::Warn("Settings: the stored record is not one this firmware reads; using the defaults");
            break;
        case PedalStore::LoadResult::Absent:
            break;
    }
}

bool PedalSettings::Write(bool dry) {
    bool saved = store_.SaveSettings(settings_, dry);
    if (saved) {
        logging::Info("Settings: saved");
    } else {
        logging::Error("Settings: saving failed; they apply until the pedal restarts");
    }
    return saved;
}

void PedalSettings::ApplyExpressionCalibration() {
    float heel = expHeel_->GetValue();
    float toe = expToe_->GetValue();
    if (!settings::ExpRangeUsable(heel, toe)) {
        heel = settings::kDefaultExpHeel;
        toe = settings::kDefaultExpToe;
    }
    Knob* exp = hardware_.GetKnob(KNOB_EXP_IDX);
    if (!exp) return;
    exp->SetOffset(heel);
    exp->SetScale(1.0f / (toe - heel));
}

// ---------------------------------------------------------------------------
// The settings menu

void PedalSettings::OpenMenu() {
    atMenuOpen_.clear();
    for (EffectParameter* setting : settings_) atMenuOpen_.push_back(setting->GetValue());
    calibrating_ = false;
    hardware_.ClearDisplay();
    ShowTitle();
    for (EffectParameter* setting : settings_) {
        if (setting->GetDisplayIndex() >= 0) ShowRow(setting);
    }
}

void PedalSettings::CloseMenu(size_t currentSound) {
    calibrating_ = false;  // A sweep not ended keeps the previous calibration
    // Starting on the last sound: from the one playing now
    if (StartOnLast()) lastSound_->SetValue(static_cast<float>(currentSound));
}

bool PedalSettings::SaveMenuChanges(size_t currentSound) {
    bool changed = atMenuOpen_.size() != settings_.size();
    for (size_t i = 0; !changed && i < settings_.size(); i++) {
        changed = settings_[i]->GetValue() != atMenuOpen_[i];
    }
    if (changed) {
        Write(true);
        changed_ = true;  // Tell a subscribed app
        write_.Cancel();  // Written now, with anything the app set
    }
    trackedSound_ = currentSound;
    return changed;
}

void PedalSettings::OnEncoder(int index, int steps) {
    for (EffectParameter* setting : settings_) {
        if (setting->GetIndex() == index && setting->GetControlBinding() == ControlBinding::ENCODER) {
            if (steps > 0) {
                setting->Increment(steps);
            } else if (steps < 0) {
                setting->Decrement(-steps);
            }
            ShowRow(setting);
            break;
        }
    }
}

void PedalSettings::OnKnob(int index, float value) {
    for (EffectParameter* setting : settings_) {
        if (setting->GetIndex() == index && setting->GetControlBinding() == ControlBinding::POTENTIOMETER) {
            setting->SetNormalizedValueWithCurve(value);
            ShowRow(setting);
        }
    }
}

void PedalSettings::OnButton(int index) {
    if (index == ENCODER_2_BUTTON_IDX) {
        startOn_->OnButtonPress();
        ShowRow(startOn_);
    } else if (index == ENCODER_1_BUTTON_IDX) {
        ToggleCalibration();
    }
}

void PedalSettings::ShowRow(EffectParameter* setting) {
    char value[16];
    setting->GetValueAsString(value, sizeof(value));
    hardware_.SetParameterDisplay(setting->GetDisplayIndex() + 1, setting->GetName(), value);
}

void PedalSettings::ShowTitle(const char* note) {
    char text[24];
    if (note) {
        std::snprintf(text, sizeof(text), "%s", note);
    } else {
        std::snprintf(text, sizeof(text), "Exp %d-%d%%", static_cast<int>(expHeel_->GetValue() * 100.0f + 0.5f),
                      static_cast<int>(expToe_->GetValue() * 100.0f + 0.5f));
    }
    hardware_.SetParameterDisplay(0, "Settings", text);
}

void PedalSettings::ToggleCalibration() {
    if (!calibrating_) {
        calibrating_ = true;
        sweep_.Reset();
        lastSweepDisplayMs_ = 0;
        hardware_.SetParameterDisplay(0, "Sweep pedal", "");
        return;
    }
    calibrating_ = false;
    float heel = 0.0f;
    float toe = 1.0f;
    if (!sweep_.Result(heel, toe)) {
        logging::Warn("Settings: expression sweep %.2f-%.2f too short; calibration kept",
                      static_cast<double>(sweep_.Low()), static_cast<double>(sweep_.High()));
        ShowTitle("Sweep too short");
        return;
    }
    expHeel_->SetValue(heel);
    expToe_->SetValue(toe);
    ApplyExpressionCalibration();
    logging::Info("Settings: expression pedal %.2f-%.2f", static_cast<double>(heel), static_cast<double>(toe));
    ShowTitle();
}

void PedalSettings::ServiceCalibration(uint32_t now) {
    if (!calibrating_) return;
    Knob* exp = hardware_.GetKnob(KNOB_EXP_IDX);
    if (!exp) return;
    sweep_.Add(exp->RawValue());  // Smoothed, before calibration
    if (now - lastSweepDisplayMs_ < 100) return;
    lastSweepDisplayMs_ = now;
    char text[16];
    std::snprintf(text, sizeof(text), "%d-%d%%", static_cast<int>(sweep_.Low() * 100.0f + 0.5f),
                  static_cast<int>(sweep_.High() * 100.0f + 0.5f));
    hardware_.SetParameterDisplay(0, "Sweep pedal", text);
}

// ---------------------------------------------------------------------------
// Writes at a quiet moment

void PedalSettings::ServiceWrite(uint32_t now, float peak, bool playing, size_t currentSound) {
    write_.Listen(now, peak);
    if (!playing) return;  // The menu writes on leaving; the tuner on entering
    // Starting on the last sound: write it once the pedal stays on another
    if (StartOnLast() && currentSound != LastSound() && trackedSound_ != currentSound) {
        trackedSound_ = currentSound;
        write_.Want(now + kLastSoundDelayMs);
    }
    if (!write_.Ready(now)) return;
    if (StartOnLast()) lastSound_->SetValue(static_cast<float>(currentSound));
    Write(true);
}

void PedalSettings::WriteBeforeTuner(size_t currentSound) {
    if (!write_.Wanted() && !(StartOnLast() && currentSound != LastSound())) return;
    write_.Cancel();
    if (StartOnLast()) lastSound_->SetValue(static_cast<float>(currentSound));
    trackedSound_ = currentSound;
    Write(false);
}

bool PedalSettings::SetFromApp(EffectParameter* setting, float value, uint32_t now) {
    if (setting->GetKind() == ParameterKind::ENUM || setting->GetKind() == ParameterKind::INTEGER) {
        value = std::round(value);
    }
    if (value < setting->GetMin()) value = setting->GetMin();
    if (value > setting->GetMax()) value = setting->GetMax();
    // Heel and toe must leave a usable sweep between them
    if (setting == expHeel_ || setting == expToe_) {
        float heel = setting == expHeel_ ? value : expHeel_->GetValue();
        float toe = setting == expToe_ ? value : expToe_->GetValue();
        if (!settings::ExpRangeUsable(heel, toe)) return false;
    }
    setting->SetValue(value);
    // Written once the app has stopped changing settings, at a quiet moment
    write_.Want(now + kAppSettingsDelayMs);
    return true;
}

} // namespace perspective
