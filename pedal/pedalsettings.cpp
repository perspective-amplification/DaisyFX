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
    // Every setting can be selected and edited with the encoders, by its step
    // size, in its own units; the names of those on a knob say which.
    // Tuning reference (matches TunerEffect)
    tuningReference_ = new ValueParameter("Tuner Ref", 420.0f, 460.0f, 440.0f, 2);
    tuningReference_->SetStepSize(0.5f);
    settings_.push_back(tuningReference_);

    // Metronome volume (log taper)
    metronomeLevel_ = new ValueParameter("K1 Met Vol", 0.0f, 1.0f, 0.7f, 0);
    metronomeLevel_->BindPotentiometer(KNOB_1_IDX, PotCurve::LOG);
    metronomeLevel_->SetStepSize(0.01f);
    settings_.push_back(metronomeLevel_);

    // Metronome mode (knob 2)
    static const char* kMetronomeModes[] = {"Bass", "Snare", "High", "Click"};
    metronomeMode_ = new EnumParameter("K2 Met Mode", kMetronomeModes, 4, 0, 1);
    metronomeMode_->BindPotentiometer(KNOB_2_IDX);
    settings_.push_back(metronomeMode_);

    // Bypass type
    static const char* kBypassTypeLabels[] = {"Pass", "True"};
    bypassType_ = new EnumParameter("Bypass Type", kBypassTypeLabels, 2, 0, 3);
    settings_.push_back(bypassType_);

#if defined(PERSPECTIVE_PLATFORM_AMP)
    // Cab sim controls. The cab is permanently in circuit on channel 2, so
    // these are global settings rather than per-effect parameters. Low cut and
    // cone resonance are left at the cab's own defaults; these three are the
    // ones worth reaching for when matching a desk or a power amp.
    cabRolloff_ = new ValueParameter("K3 Cab Roll", 2500.0f, 7000.0f, 4200.0f, 4);
    cabRolloff_->BindPotentiometer(KNOB_3_IDX, PotCurve::LOG);
    cabRolloff_->SetStepSize(50.0f);
    settings_.push_back(cabRolloff_);

    cabPresence_ = new ValueParameter("K4 Cab Pres", -6.0f, 9.0f, 4.0f, 5);
    cabPresence_->BindPotentiometer(KNOB_4_IDX, PotCurve::LIN);
    cabPresence_->SetStepSize(0.5f);
    settings_.push_back(cabPresence_);

    cabLevel_ = new ValueParameter("K5 Cab Vol", -12.0f, 12.0f, 0.0f, 6);
    cabLevel_->BindPotentiometer(KNOB_5_IDX, PotCurve::LIN);
    cabLevel_->SetStepSize(0.5f);
    settings_.push_back(cabLevel_);
#endif

    // Stable IDs, saved with the values (settings::kId...): the menu's
    // settings above are their positions. Never renumber one; a new setting
    // takes the next.
    for (size_t i = 0; i < settings_.size(); i++) settings_[i]->SetId(static_cast<uint8_t>(i));

#if defined(PERSPECTIVE_PLATFORM_AMP)
    // The filters or a stored impulse response (pedal/cabirs.h), on the row
    // after the cab's knobs. An empty slot plays the filters
    static const char* kCabLabels[] = {"Filter", "IR 1", "IR 2", "IR 3", "IR 4", "IR 5", "IR 6", "IR 7", "IR 8"};
    static_assert(sizeof(kCabLabels) / sizeof(kCabLabels[0]) == PedalStore::kCabIrSlots + 1, "one for each slot");
    cabSource_ = new EnumParameter("Cab", kCabLabels, static_cast<int>(PedalStore::kCabIrSlots) + 1, 0,
                                   static_cast<int>(settings_.size()));
    cabSource_->SetId(settings::kIdCabSource);
    settings_.push_back(cabSource_);
#endif

    // Start on the first sound or the last one used
    static const char* kStartOnLabels[] = {"First", "Last"};
    startOn_ = new EnumParameter("Start On", kStartOnLabels, 2, 0, static_cast<int>(settings_.size()));
    startOn_->SetId(settings::kIdStartOn);
    settings_.push_back(startOn_);

    // The sound to start on: kept with the settings, not shown or set
    lastSound_ = new IntegerParameter("Last Sound", 0, static_cast<int>(config::kMaxSounds) - 1, 0, -1);
    lastSound_->SetInternal(true);
    lastSound_->SetId(settings::kIdLastSound);
    settings_.push_back(lastSound_);

    // Expression pedal calibration: set by a sweep in the menu or by the app.
    // Heel and toe share one row, the next, which shows the range
    const int expRow = startOn_->GetDisplayIndex() + 1;
    expHeel_ = new ValueParameter("Exp Heel", 0.0f, 1.0f, settings::kDefaultExpHeel, expRow);
    expHeel_->SetId(settings::kIdExpHeel);
    settings_.push_back(expHeel_);
    expToe_ = new ValueParameter("Exp Toe", 0.0f, 1.0f, settings::kDefaultExpToe, expRow);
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
uint8_t PedalSettings::CabSource() const { return static_cast<uint8_t>(cabSource_->GetValue()); }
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
    menu_.Open();
    menuOpen_ = true;
    Hardware::DisplayHold hold(hardware_);
    hardware_.ClearDisplay();
    ShowTitle("Settings");
    ShowRows();
}

void PedalSettings::CloseMenu(size_t currentSound) {
    calibrating_ = false;  // A sweep not ended keeps the previous calibration
    menu_.SetEditing(false);
    menuOpen_ = false;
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
        write_.Cancel();  // Written now, with anything the app set
    }
    trackedSound_ = currentSound;
    return changed;
}

bool PedalSettings::OnEncoder(int index, int steps) {
    if (calibrating_ || steps == 0) return false;  // The sweep has the pedal
    if (index == ENCODER_1_IDX) {
        if (menu_.Turn(steps)) {
            ShowTitle("Settings");  // Clears a note about a sweep
            ShowRows();
        }
        return false;
    }
    if (index != ENCODER_2_IDX || !menu_.Adjust(steps)) return false;
    ShowRow(menu_.Selected());
    changed_ = true;
    return true;
}

bool PedalSettings::OnKnob(int index, float value) {
    EffectParameter* setting = menu_.Knob(index, value);
    if (!setting) return false;
    ShowRow(setting);
    changed_ = true;
    return true;
}

void PedalSettings::OnButton(int index) {
    if (index != ENCODER_1_BUTTON_IDX) return;
    if (menu_.Selected() == expHeel_) {
        ToggleCalibration();
        return;
    }
    menu_.SetEditing(!menu_.Editing());
    ShowRow(menu_.Selected());
}

void PedalSettings::ShowRow(EffectParameter* setting) {
    if (!setting) return;
    if (setting == expToe_) setting = expHeel_;  // One row for both
    const int row = setting->GetDisplayIndex() - menu_.FirstRow();
    if (row < 0 || row >= NUM_DISPLAY_ROWS) return;  // Outside the view

    const char* name = setting->GetName();
    char value[16];
    if (setting == expHeel_) {
        name = "Exp Pedal";
        const float low = calibrating_ ? sweep_.Low() : expHeel_->GetValue();
        const float high = calibrating_ ? sweep_.High() : expToe_->GetValue();
        std::snprintf(value, sizeof(value), "%d-%d%%", static_cast<int>(low * 100.0f + 0.5f),
                      static_cast<int>(high * 100.0f + 0.5f));
    } else {
        setting->GetValueAsString(value, sizeof(value));
    }
    if (setting != menu_.Selected()) {
        hardware_.SetParameterDisplay(row + 1, name, value);
    } else if (menu_.Editing()) {
        hardware_.SetParameterDisplayEditing(row + 1, name, value);
    } else {
        hardware_.SetParameterDisplayHighlighted(row + 1, name, value);
    }
}

void PedalSettings::ShowRows() {
    Hardware::DisplayHold hold(hardware_);
    for (int i = 0; i < NUM_DISPLAY_ROWS; i++) {
        EffectParameter* setting = menu_.AtRow(menu_.FirstRow() + i);
        if (setting) {
            ShowRow(setting);
        } else {
            hardware_.SetParameterDisplay(i + 1, "", "");
        }
    }
    rowview::ScrollBar bar = rowview::ScrollBarFor(menu_.FirstRow(), NUM_DISPLAY_ROWS, menu_.RowsUsed(),
                                                   Hardware::kScrollTrackHeight, Hardware::kScrollThumbMin);
    hardware_.SetScrollBar(bar.shown, bar.top, bar.height);
}

void PedalSettings::ShowTitle(const char* title) {
    hardware_.SetParameterDisplay(0, title, "");
}

void PedalSettings::ToggleCalibration() {
    if (!calibrating_) {
        calibrating_ = true;
        sweep_.Reset();
        lastSweepDisplayMs_ = 0;
        menu_.SetEditing(true);
        ShowTitle("Sweep pedal");
        ShowRow(expHeel_);
        return;
    }
    calibrating_ = false;
    menu_.SetEditing(false);
    float heel = 0.0f;
    float toe = 1.0f;
    if (!sweep_.Result(heel, toe)) {
        logging::Warn("Settings: expression sweep %.2f-%.2f too short; calibration kept",
                      static_cast<double>(sweep_.Low()), static_cast<double>(sweep_.High()));
        ShowTitle("Sweep too short");
        ShowRow(expHeel_);
        return;
    }
    expHeel_->SetValue(heel);
    expToe_->SetValue(toe);
    ApplyExpressionCalibration();
    changed_ = true;
    logging::Info("Settings: expression pedal %.2f-%.2f", static_cast<double>(heel), static_cast<double>(toe));
    ShowTitle("Settings");
    ShowRow(expHeel_);
}

void PedalSettings::ServiceCalibration(uint32_t now) {
    if (!calibrating_) return;
    Knob* exp = hardware_.GetKnob(KNOB_EXP_IDX);
    if (!exp) return;
    sweep_.Add(exp->RawValue());  // Smoothed, before calibration
    if (now - lastSweepDisplayMs_ < 100) return;
    lastSweepDisplayMs_ = now;
    ShowRow(expHeel_);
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

void PedalSettings::WriteHeld(size_t currentSound) {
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
    if (menuOpen_) {
        menu_.NoteSet(setting);
        ShowRow(setting);
    }
    // Written once the app has stopped changing settings, at a quiet moment,
    // or on leaving the menu
    write_.Want(now + kAppSettingsDelayMs);
    return true;
}

} // namespace perspective
