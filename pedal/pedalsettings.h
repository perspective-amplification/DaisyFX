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

    // The settings menu. Leaving it: CloseMenu() ends a sweep and notes the
    // sound playing, then, once the settings are applied, SaveMenuChanges()
    // writes them if any changed, and says whether they did
    void OpenMenu();
    void CloseMenu(size_t currentSound);
    bool SaveMenuChanges(size_t currentSound);
    void OnEncoder(int index, int steps);
    void OnKnob(int index, float value);
    // Encoder 1's push sets Start On; encoder 2's starts and ends a sweep
    void OnButton(int index);
    // Follows a sweep, while the menu is open
    void ServiceCalibration(uint32_t now);

    // Settings written at a quiet moment. Call often with the loudest
    // sample since the last call; playing is false in the menu and the tuner
    void ServiceWrite(uint32_t now, float peak, bool playing, size_t currentSound);
    // Writes a held change now, without passing audio dry, on entering the
    // tuner (which mutes the output)
    void WriteBeforeTuner(size_t currentSound);
    // The sound the pedal started on, so it is not written again
    void NoteStartSound(size_t sound) { trackedSound_ = sound; }

    // Sets a setting from the app: rounded for an enum or integer, clamped,
    // and stored a couple of seconds later. False if refused: heel and toe
    // too close. The caller checks the ID and that the value is finite
    bool SetFromApp(EffectParameter* setting, float value, uint32_t now);

    // Whether the settings changed on the pedal since the app was last told
    bool TakeChanged() {
        bool changed = changed_;
        changed_ = false;
        return changed;
    }
    void ClearChanged() { changed_ = false; }

private:
    void ShowRow(EffectParameter* setting);
    // The menu's title row: "Settings" and the expression range, or a note
    void ShowTitle(const char* note = nullptr);
    void ToggleCalibration();

    static constexpr uint32_t kLastSoundDelayMs = 5000;
    static constexpr uint32_t kAppSettingsDelayMs = 2000;

    Hardware& hardware_;
    PedalStore& store_;
    std::vector<EffectParameter*> settings_;
    std::vector<float> atMenuOpen_;  // Values on opening the menu, to see if any changed

    EffectParameter* tuningReference_ = nullptr;
    EffectParameter* metronomeLevel_ = nullptr;
    EffectParameter* metronomeMode_ = nullptr;
    EffectParameter* bypassType_ = nullptr;
#if defined(PERSPECTIVE_PLATFORM_AMP)
    EffectParameter* cabRolloff_ = nullptr;
    EffectParameter* cabPresence_ = nullptr;
    EffectParameter* cabLevel_ = nullptr;
#endif
    EffectParameter* startOn_ = nullptr;
    EffectParameter* lastSound_ = nullptr;
    EffectParameter* expHeel_ = nullptr;
    EffectParameter* expToe_ = nullptr;

    // Expression pedal calibration in the menu (encoder 1's push)
    bool calibrating_ = false;
    settings::ExpSweep sweep_;
    uint32_t lastSweepDisplayMs_ = 0;

    settings::QuietWrite write_;
    size_t trackedSound_ = SIZE_MAX;  // The sound a pending last-sound write is for
    bool changed_ = false;            // Tell a subscribed app
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_PEDALSETTINGS_H
