// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_PEDALSETTINGS_H
#define PERSPECTIVE_PEDAL_PEDALSETTINGS_H

// The pedal's settings (docs/design/presets-and-storage.md#global-settings):
// the values, each with a stable ID (globalsettings.h), the settings menu's
// controls and display, the expression pedal's calibration, and when they
// are written to flash. Applying them to the rest of the pedal (the tuner,
// the metronome, the bypass relay, the cab sim) is Perspective's, through
// the accessors here.
//
// Writes the player did not ask for wait for a quiet moment: the sound to
// start on, once the pedal has stayed on another sound for five seconds,
// and a change from the app, two seconds after the last one.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../platform.h"
#include "../globalsettings.h"
#include "../ui/settingsmenu.h"

namespace perspective {

class EffectParameter;
class Hardware;
class PedalStore;

class PedalSettings {
public:
    PedalSettings(Hardware& hardware, PedalStore& store);
    ~PedalSettings();

    // Every setting, in the order the record and the app list them
    const std::vector<EffectParameter*>& List() const { return settings_; }
    // The setting with this ID, or nullptr
    EffectParameter* Find(uint8_t id) const { return settings::Find(settings_, id); }

    float TuningReference() const;
    float MetronomeLevel() const;
    int MetronomeMode() const;
    bool TrueBypass() const;
    // Shows the bypass type the pedal is using (on entering the menu)
    void SetTrueBypass(bool trueBypass);
#if defined(PERSPECTIVE_PLATFORM_AMP)
    float CabRolloff() const;
    float CabPresence() const;
    float CabLevel() const;
    // What the cab plays through: 0 the filters, else an IR slot, from 1
    uint8_t CabSource() const;
#endif
    // Start on the last sound used, rather than the first
    bool StartOnLast() const;
    size_t LastSound() const;

    // Reads the stored settings, or keeps the defaults
    void Load();
    // Writes them now; dry passes audio through dry during the write
    bool Write(bool dry);

    // Sets the expression input's range from heel and toe, or the defaults
    // if they are not a usable pair
    void ApplyExpressionCalibration();

    // The settings menu (ui/settingsmenu.h), shown and worked as a sound's
    // parameters are: E1 selects a setting, its push starts and ends editing
    // (for the expression pedal, a sweep), E2 edits, and knobs set theirs
    // with pickup. OnEncoder() and OnKnob() say whether a setting changed,
    // for the caller to apply. Leaving it: CloseMenu() ends a sweep and notes the
    // sound playing, then, once the settings are applied, SaveMenuChanges()
    // writes them if any changed, and says whether they did
    void OpenMenu();
    void CloseMenu(size_t currentSound);
    bool SaveMenuChanges(size_t currentSound);
    bool OnEncoder(int index, int steps);
    bool OnKnob(int index, float value);
    void OnButton(int index);
    // STATE while the menu is open: the selected row, whether it is being
    // edited or swept, the view's first row and the knobs waiting
    uint8_t SelectedRow() const {
        EffectParameter* p = menu_.Selected();
        return p ? static_cast<uint8_t>(p->GetDisplayIndex()) : 0xFF;
    }
    bool Editing() const { return menu_.Editing(); }
    uint8_t FirstRow() const { return static_cast<uint8_t>(menu_.FirstRow()); }
    uint8_t KnobsWaiting() const { return menu_.KnobsWaiting(); }
    // Whether the knob was turned since the menu opened
    bool KnobMoved(int knob) const {
        return knob >= 0 && knob < NUM_PANEL_KNOBS && (menu_.KnobsMoved() & (1u << knob)) != 0;
    }
    // A sweep is running: heel and toe are the pedal's to set
    bool Sweeping() const { return calibrating_; }
    // Follows a sweep, while the menu is open
    void ServiceCalibration(uint32_t now);

    // Settings written at a quiet moment. Call often with the loudest
    // sample since the last call; playing is false in the menu and the tuner
    void ServiceWrite(uint32_t now, float peak, bool playing, size_t currentSound);
    // Writes a held change now, without passing audio dry itself: on entering
    // the tuner (which mutes the output), and before RESTORE_DEFAULTS restarts
    void WriteHeld(size_t currentSound);
    // The sound the pedal started on, so it is not written again
    void NoteStartSound(size_t sound) { trackedSound_ = sound; }

    // Sets a setting from the app: rounded for an enum or integer, clamped,
    // and stored a couple of seconds later, or on leaving the menu, which
    // shows it if open. False if refused: heel and toe too close. The caller checks the ID and that the value is finite
    bool SetFromApp(EffectParameter* setting, float value, uint32_t now);

    // Whether the settings changed on the pedal since the app was last told
    bool Changed() const { return changed_; }
    void ClearChanged() { changed_ = false; }

private:
    // Draws a setting's row, if it is in the view; ShowRows() all of them
    void ShowRow(EffectParameter* setting);
    void ShowRows();
    void ShowTitle(const char* title);
    void ToggleCalibration();

    static constexpr uint32_t kLastSoundDelayMs = 5000;
    static constexpr uint32_t kAppSettingsDelayMs = 2000;

    Hardware& hardware_;
    PedalStore& store_;
    std::vector<EffectParameter*> settings_;
    SettingsMenu menu_{settings_};   // After settings_, which it reads
    bool menuOpen_ = false;
    std::vector<float> atMenuOpen_;  // Values on opening the menu, to see if any changed

    EffectParameter* tuningReference_ = nullptr;
    EffectParameter* metronomeLevel_ = nullptr;
    EffectParameter* metronomeMode_ = nullptr;
    EffectParameter* bypassType_ = nullptr;
#if defined(PERSPECTIVE_PLATFORM_AMP)
    EffectParameter* cabRolloff_ = nullptr;
    EffectParameter* cabPresence_ = nullptr;
    EffectParameter* cabLevel_ = nullptr;
    EffectParameter* cabSource_ = nullptr;
#endif
    EffectParameter* startOn_ = nullptr;
    EffectParameter* lastSound_ = nullptr;
    EffectParameter* expHeel_ = nullptr;
    EffectParameter* expToe_ = nullptr;

    // Expression pedal calibration in the menu (encoder 1's push on its row)
    bool calibrating_ = false;
    settings::ExpSweep sweep_;
    uint32_t lastSweepDisplayMs_ = 0;

    settings::QuietWrite write_;
    size_t trackedSound_ = SIZE_MAX;  // The sound a pending last-sound write is for
    bool changed_ = false;            // Tell a subscribed app
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_PEDALSETTINGS_H
