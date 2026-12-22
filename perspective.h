// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner

#ifndef PERSPECTIVE_PERSPECTIVE_H
#define PERSPECTIVE_PERSPECTIVE_H

#include "platform.h"
#include "hardware.h"
#include "controls.h"
#include "parameters/effectparameter.h"
#include "ui/ui.h"
#include "effects/tunereffect.h"
#if defined(PERSPECTIVE_PLATFORM_AMP)
#include "effects/cab.h"
#include "effects/cabsimeffect.h"
#endif
#include "ui/knobpickup.h"
#include "core/describe/description.h"
#include "core/storage/qspiflash.h"
#include "pedal/pedalstore.h"
#include "pedal/cabirs.h"
#include "pedal/pedalsettings.h"
#include "pedal/effectbuilder.h"
#include "pedal/soundlist.h"
#include "pedal/applink.h"
#include "pedal/runtiming.h"
#include "effects/effectcost.h"
#include "core/config/config.h"
#include "globalsettings.h"

#include <cstdint>
#include <vector>

namespace perspective {

class Effect;  // Forward declaration

enum class BypassType {
    TRUE_BYPASS,    // Hardware bypass via relay (drive pin low)
    PASSTHROUGH     // Pass audio through unprocessed
};

// PLAY steps through the sounds (docs/design/sounds.md); the sound menu is
// part of it
enum class PerspectiveMode {
    PLAY,
    TUNER,
    SETTINGS,
};


// Also handles the control app's effect messages (docs/protocol.md).
class Perspective : public UI, public PedalControl {
public:
    Perspective();
    ~Perspective() override;

    int GetMetronomeMode() const { return metronomeMode_; }

    void Init() override;
    void Exec() override;

    void AudioCallbackImpl(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size);

protected:
    void RegisterEventListeners();
    void LoadEffects();
    void ToggleBypass();
    void HandleTapTempo();
    void ToggleMetronome();
    void EnterVolumeMode();
    void ExitVolumeMode();
    void UpdateVolumeLevel();
    bool CanEnterVolumeMode() const;
    void EnterTunerMode();
    void ExitTunerMode();
    void UpdateTunerDisplay();
    void EnterSettingsMode();
    void ExitSettingsMode();
    // The settings (settings_) are applied by ApplySettings() (below) to the
    // tuner, metronome, bypass relay, cab sim and expression input; read
    // from flash at startup
    void LoadSettings();
    // Settings written at a quiet moment: the last sound, changes from the app
    void ServiceSettingsWrite();

    // Sounds (docs/design/sounds.md)
    // SelectSound() (below) selects a sound: its chain if that differs from
    // the current one, then its values, the tempo carrying over unless it is
    // marked to use its own
    // Makes an effect current, passing audio through dry while it switches
    void SwitchToEffect(size_t index);
    // A left effect's retained audio (effects/retainedaudio.h): marked stale
    // when it is left, cleared a piece at a time from Exec() while it is not
    // current, and the rest cleared when it is selected again
    void LeaveEffect(Effect* effect);
    void ClearStaleAudioNow(Effect* effect);
    void ServiceStaleAudio();
    static constexpr size_t kStaleAudioBytesPerPass = 16 * 1024;
    bool staleAudioPending_ = false;
    // Redraws the title, the parameter rows, the menu row and the status
    void ShowSound();
    void OpenSoundMenu();
    // Leaves the menu; cancel puts a sound being moved back where it was
    void CloseSoundMenu(bool cancel);
    void PushSoundMenu();
    void UpdateParameterDisplay(EffectParameter* param, size_t displayIndex);
    void UpdateParameterDisplayHighlighted(EffectParameter* param, size_t displayIndex);
    void UpdateParameterDisplayEditing(EffectParameter* param, size_t displayIndex);
    void UpdateParameterRow(EffectParameter* param, size_t displayIndex);
    // Shows a parameter's row in the style for the current mode and selection
    void ShowParameterRow(EffectParameter* param);
    // Every edit of a current-effect parameter, from a control or the app,
    // ends here: it updates the display and the effect.
    void OnParameterEdited(EffectParameter* param);
    // Calls the current effect's Update(), timing it (see LogTiming())
    void UpdateCurrentEffect();
    void UpdateStatusDisplay();
#if defined(PERSPECTIVE_PLATFORM_AMP)
    void ApplyCabSettings();
    // Changes what the cab plays through when the Cab setting or its slot
    // has changed: fades out, switches, fades in, over a few calls
    void ServiceCab();
#endif

    // Parameter select/edit (Encoder 2 = select + click to toggle edit, Encoder 1 = set value while editing)
    void SelectAdjacentParameter(int direction);
    void ToggleParameterEditMode();
    void AdjustSelectedParameter(int steps);
    void RefreshParameterDisplays();
    // The display layer showing row, or -1 if it is outside the view or its
    // layer is lent to the open sound menu (protocol version 17)
    int LayerForRow(int row) const;
    // Moves the view just far enough to show row; true if it moved
    bool ScrollToRow(int row);
    void ShowScrollBar();
    void ResetParameterSelection();
    // Finds the TimeParameter (if any) in currentEffect_ whose mode toggle is
    // exactly this parameter, so button presses only fire while that time
    // parameter is selected.
    void ToggleSelectedTimeMode();

    // Knob soft take-over: after a value is set another way, each knob
    // controls its parameter only once it reaches or passes that value
    void ArmKnobPickup();
    void ArmKnobPickupFor(const EffectParameter* param);

    // PedalControl: what the control app's messages need from the pedal
    uint8_t ModeCode() const override;
    bool Bypassed() const override { return bypassMode_; }
    bool MetronomeOn() const override { return metronomeEnabled_; }
    bool VolumeMode() const override { return volumeMode_; }
    Effect* CurrentEffect() const override { return currentEffect_; }
    size_t CurrentEffectIndex() const override { return currentEffectIndex_; }
    uint8_t SelectedRow() const override;
    bool EditingSelected() const override;
    uint8_t FirstRow() const override;
    uint8_t KnobsWaiting() const override;
    void SelectSound(size_t index) override;
    void SetBypass(bool bypassed) override;
    bool ExpressionPedalIn() const override;
    describe::TunerReading ReadTuner() const override;
    uint8_t CabPlaying() const override;
    void SetFunction(describe::Function function, bool on) override;
    void ApplySettings() override;
    void OnAppEdit(EffectParameter* param, bool inner) override;
    void HoldDry(bool dry) override { switchingEffect_ = dry; }

    // Timing of Update() and the audio callback, logged at debug level
    void ResetTiming();
    // Logs how long a switch passed audio through dry, from its start tick
    void LogSwitchTiming(const char* what, uint32_t startTick);
    Hardware hardware;
    Effect* currentEffect_ = nullptr;
    size_t currentEffectIndex_ = 0;

    // Storage (docs/design/presets-and-storage.md): the configuration, the
    // sound list and the settings at fixed addresses in QSPI. Writes pass
    // audio dry through switchingEffect_ when asked to.
    storage::QspiFlash flash_{hardware.qspi, hardware.qspi_config};
    PedalStore store_{flash_};
    CabIrs cabIrs_{store_};
    // The settings, their menu and when they are written
    PedalSettings settings_{hardware, store_};
    volatile float audioPeak_ = 0.0f;  // Loudest sample since the foreground last read it
    // The configuration's effects and what they cost; the builder owns them
    EffectBuilder builder_{hardware, store_};
    std::vector<Effect*>& effects_ = builder_.Effects();
    // The sound list, which sound plays, the sound menu
    SoundList soundList_{hardware, store_, builder_.Effects()};
    // The control app's messages and notifications
    AppLink appLink_{hardware, *this, store_, builder_, soundList_, settings_, cabIrs_};

    // Metronome mode (0 = Bass, 1 = Snare, 2 = High, 3 = Click)
    int metronomeMode_ = 0;

    bool bypassMode_ = false;
    BypassType bypassType_ = BypassType::PASSTHROUGH;
    bool volumeMode_ = false;       // Expression pedal controls overall volume
    float volumeLevel_ = 1.0f;      // Current volume (0-1), written by Exec, read by audio ISR
    bool switchingEffect_ = false;
    PerspectiveMode mode_ = PerspectiveMode::PLAY;
    TunerEffect* tunerEffect_ = nullptr;
#if defined(PERSPECTIVE_PLATFORM_AMP)
    // Channel 1 carries the mono FX chain; channel 2 carries that same signal
    // through the cab, so one output can feed a real amp and the other a
    // desk or interface. Not part of effects_ — it is always in circuit.
    CabSimEffect* cabSimEffect_ = nullptr;  // Its filters
    Cab cab_;                               // They or an impulse response
    // What cab_ was last switched to: 0 the filters, else a slot from 1, and
    // that slot's version
    bool cabStarted_ = false;
    uint8_t cabSource_ = 0;
    uint16_t cabVersion_ = 0;
#endif
    bool tunerSw1ReleasedOnce_ = false;  // true once sw1 has been released after hold-to-enter
    uint32_t lastTunerDisplayTime_ = 0;  // timestamp of last tuner display update
    bool metronomeEnabled_ = false;  // Global metronome state
    float metronomeLevel_ = 0.7f;    // Global metronome volume (0.0 - 1.0)

    // Tap tempo state
    uint32_t lastTapTime_ = 0;
    uint32_t tapInterval_ = 0;
    static constexpr uint32_t TAP_TIMEOUT_MS = 2000;  // Reset if no tap within 2 seconds

    // The sound list (docs/design/sounds.md)
    float lastTempoBpm_ = 0.0f;      // The tempo that carries over; 0 until one is known


    // Parameter select/edit state (PLAY mode)
    int selectedParamIndex_ = -1;   // Index into currentEffect_'s parameters_ vector, -1 = none
    bool paramEditMode_ = false;    // true while the selected parameter is being edited via Encoder 1
    int firstRow_ = 0;              // The row at the top of the display's view (protocol version 17)

    // Soft take-over for each parameter on knobs 1-6; the expression pedal
    // always applies directly
    KnobPickups knobPickups_;


    // Display rows an effect asks to redraw during Update() are drawn after
    // it returns, so Update() itself does no display work
    static constexpr size_t kMaxDeferredRows = 8;
    bool inEffectUpdate_ = false;
    EffectParameter* deferredRows_[kMaxDeferredRows] = {};
    size_t deferredRowCount_ = 0;

    // Timing, in System::GetTick() ticks: the counter is 32 bits, so tick
    // differences survive wrapping (GetUs() values do not).
    // runTiming_'s callback fields and blockSize_ are written by the audio
    // callback (aligned 32-bit stores) and read by the foreground.
    uint32_t ticksPerUs_ = 1;
    uint32_t updateMaxTicks_ = 0;
    RunTiming runTiming_;
    volatile uint32_t blockSize_ = 0;
    // Logs what the sound just left did in play (measurement check step 7)
    void LogPlayTiming();

};

} // namespace perspective

#endif // PERSPECTIVE_PERSPECTIVE_H