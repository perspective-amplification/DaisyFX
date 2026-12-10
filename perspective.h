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
#include "effects/cabsimeffect.h"
#endif
#include "ui/knobpickup.h"
#include "core/describe/description.h"
#include "core/storage/qspiflash.h"
#include "core/storage/slotstore.h"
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
class Perspective : public UI, public link::MessageHandler {
public:
    Perspective();
    ~Perspective() override;

    int GetMetronomeMode() const { return metronomeMode_; }

    void Init() override;
    void Exec() override;

    bool HandleMessage(link::Link& link, link::MessageType type, uint8_t seq,
                       const uint8_t* payload, size_t len) override;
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
    // The settings menu's values: applied to the tuner, metronome, bypass
    // relay and cab sim; read from flash at startup; written on leaving the
    // menu if any changed
    void ApplySettings();
    void LoadSettings();
    // Writes the settings if they changed in the menu; true if they changed
    bool SaveSettings();
    // Writes the settings record now. dry passes the audio through dry
    // during the write, as a sound save does
    bool WriteSettings(bool dry);
    // Expression pedal heel and toe, from the settings, on the input
    void ApplyExpressionCalibration();
    // Starts a sweep, or ends it and keeps the result if usable
    void ToggleCalibration();
    void ServiceCalibration();
    // The settings menu's title row: "Settings" and the expression range,
    // or a note in place of the range
    void ShowSettingsTitle(const char* note = nullptr);
    // A deferred settings write: the last sound, changes from the app
    void ServiceSettingsWrite();
    bool StartOnLast() const;

    // Sounds (docs/design/sounds.md)
    // Loads the stored list, or makes one from the configuration's sounds
    // and stores it
    void LoadSounds();
    // Selects a sound: its chain if that differs from the current one, then
    // its values, the tempo carrying over unless it is marked to use its own
    void SelectSound(size_t index);
    // Makes an effect current, passing audio through dry while it switches
    void SwitchToEffect(size_t index);
    // Redraws the title, the parameter rows, the menu row and the status
    void ShowSound();
    void ShowSoundTitle();
    // After an edit: whether the values now differ from the saved sound
    void NoteSoundEdited();
    // After any change to sounds_: GET_SOUNDS readers see a new list version
    void NoteSoundListChanged() { soundListVersion_++; }
    bool SaveSoundsToFlash();
    void OpenSoundMenu();
    // Leaves the menu; cancel puts a sound being moved back where it was
    void CloseSoundMenu(bool cancel);
    void TurnSoundMenu(int steps);
    void PushSoundMenu();
    void ShowSoundMenuRow();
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
#endif

    // Parameter select/edit (Encoder 2 = select + click to toggle edit, Encoder 1 = set value while editing)
    void SelectAdjacentParameter(int direction);
    void ToggleParameterEditMode();
    void AdjustSelectedParameter(int steps);
    void RefreshParameterDisplays();
    void ResetParameterSelection();
    // Finds the TimeParameter (if any) in currentEffect_ whose mode toggle is
    // exactly this parameter, so button presses only fire while that time
    // parameter is selected.
    EffectParameter* FindTimeParameterForModeToggle(EffectParameter* toggle) const;

    // Knob soft take-over: after a value is set another way, each knob
    // controls its parameter only once it reaches or passes that value
    void ArmKnobPickup();
    void ArmKnobPickupFor(const EffectParameter* param);

    // Control app: state, change notifications and edits
    static constexpr size_t kStateSize = 5;
    void WriteState(uint8_t* out) const;
    void ServiceAppSync();
    bool HandleSetParameter(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void ReplyState(link::Link& link, uint8_t seq);
    // Protocol version 6: the sound list
    void HandleGetSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandlePutSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandleSaveSound(link::Link& link, uint8_t seq, size_t len);
    // Protocol version 7: the configuration
    void HandleGetConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    // Protocol version 8: limits and costs
    void HandleGetLimits(link::Link& link, uint8_t seq, size_t len);
    void HandleGetCosts(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    // Settings in the control app (protocol version 11)
    void HandleGetSettings(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandleSetSetting(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void SendSettings(link::Link& link, uint8_t seq);
    void HandlePutConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);

    // Timing of Update() and the audio callback, logged at debug level
    void ResetTiming();
    // Logs how long a switch passed audio through dry, from its start tick
    void LogSwitchTiming(const char* what, uint32_t startTick);
    // Times each effect on blocks of silence at startup, before audio starts
    void MeasureEffectCosts();
    // Times one effect: the longest block at its values, then with every
    // parameter at its maximum, leaving its values as they were
    void MeasureCost(Effect* effect, EffectCost& cost);
    // Builds one of each primitive in turn, before the configuration, and
    // measures what it costs (protocol version 8: GET_COSTS)
    void MeasurePrimitiveCosts();
    // A block's length in timer ticks; 0 before the sample rate is known
    float BlockTicks();
    // Drops an effect that would take too much of a block; warns of one near it
    void ApplyCpuLimits();
    // Logs sounds the built effects cannot apply
    void CheckSounds();
    // Decodes a configuration record, which must outlive the effects, and
    // builds it into effects_. Strict: refuses one that does not fit
    // (ConfigurationFits()) and, if any chain is left out for heap or CPU,
    // deletes what it built; false either way. Otherwise builds what it can.
    bool BuildConfiguration(const uint8_t* record, size_t size, const char* what, bool strict);
    // Deletes every effect, releasing its buffers
    void ClearEffects();
    // Logs what each effect costs, a line at a time, once the log level is Debug
    void LogEffectCosts();

    Hardware hardware;
    Effect* currentEffect_ = nullptr;
    std::vector<Effect*> effects_;
    size_t currentEffectIndex_ = 0;

    // Settings parameters (unified model)
    std::vector<EffectParameter*> settingsParameters_;
    std::vector<float> settingsAtEntry_;  // Values on entering the menu, to see if any changed
    // Indices for settings parameters
    static constexpr int kSettingsParamTuningReference = 0;
    static constexpr int kSettingsParamMetronomeLevel = 1;
    static constexpr int kSettingsParamMetronomeMode = 2;
    static constexpr int kSettingsParamBypassType = 3;
#if defined(PERSPECTIVE_PLATFORM_AMP)
    // The cab sim is a platform fixture on channel 2 rather than a chain
    // effect, so its controls live in settings alongside the other globals.
    static constexpr int kSettingsParamCabRolloff = 4;
    static constexpr int kSettingsParamCabPresence = 5;
    static constexpr int kSettingsParamCabLevel = 6;
#endif

    // Settings that are not the menu's index (settings::kId...)
    EffectParameter* startOnParam_ = nullptr;
    EffectParameter* lastSoundParam_ = nullptr;
    EffectParameter* expHeelParam_ = nullptr;
    EffectParameter* expToeParam_ = nullptr;
    // Expression pedal calibration in the settings menu (encoder 2's push)
    bool calibrating_ = false;
    settings::ExpSweep expSweep_;
    uint32_t lastCalibrationDisplayMs_ = 0;
    // Settings written when nobody would hear it (globalsettings.h): the
    // sound to start on, and changes from the app
    settings::QuietWrite settingsWrite_;
    size_t trackedSound_ = SIZE_MAX;   // The sound a pending last-sound write is for
    volatile float audioPeak_ = 0.0f;  // Loudest sample since the foreground last read it
    bool settingsChanged_ = false;     // Send SETTINGS to a subscribed app
    static constexpr uint32_t kLastSoundDelayMs = 5000;
    static constexpr uint32_t kAppSettingsDelayMs = 2000;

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
    // through the cab sim, so one output can feed a real amp and the other a
    // desk or interface. Not part of effects_ — it is always in circuit.
    CabSimEffect* cabSimEffect_ = nullptr;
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
    std::vector<config::Sound> sounds_;
    size_t currentSound_ = 0;
    bool soundEdited_ = false;       // Values differ from the saved sound: the title shows *
    bool pendingSoundSave_ = false;  // Write the list from Exec()
    float lastTempoBpm_ = 0.0f;      // The tempo that carries over; 0 until one is known
    uint16_t soundListVersion_ = 1;  // Changes with the list, so a paged read can tell
    uint16_t soundReadVersion_ = 0;  // The version encoded for GET_SOUNDS; 0 for none
    size_t soundReadSize_ = 0;

    // The sound menu: holding switch 1 opens it, encoder 2 turns and pushes
    enum class SoundMenuItem { SAVE, SAVE_AS_NEW, NEW_SOUND, MOVE, REVERT, DELETE, COUNT };
    enum class SoundMenuStep { CHOOSE, PICK_CHAIN, MOVING, CONFIRM_DELETE };
    bool soundMenuOpen_ = false;
    int soundMenuItem_ = 0;
    SoundMenuStep soundMenuStep_ = SoundMenuStep::CHOOSE;
    size_t soundMenuChain_ = 0;      // PICK_CHAIN: the chain shown
    size_t soundMoveFrom_ = 0;       // MOVING: where the sound was
    const char* soundMenuNote_ = nullptr;  // Shown once in place of the item, for example "List full"

    // Storage (docs/design/presets-and-storage.md), in the reserved top
    // 512 KiB of QSPI. Fixed addresses: stored data is found there. The
    // sound list is one slot of up to 8 sectors a copy; above it,
    // 0x7DF000-0x7FFFFF held presets before sounds and is left as it is.
    static constexpr size_t kSoundStoreSectors = 8;
    static constexpr uint32_t kSoundStoreOffset = 0x7CF000;
    static_assert(kSoundStoreOffset + storage::SlotStore::RegionSize(1, kSoundStoreSectors) == 0x7DF000,
                  "the sound list ends where the old presets began");
    storage::QspiFlash flash_{hardware.qspi, hardware.qspi_config};
    storage::SlotStore soundStore_{flash_, kSoundStoreOffset, 1, kSoundStoreSectors};
    // The configuration: one slot of up to 16 sectors a copy below the sound
    // list. The copy not in use keeps the previous configuration.
    static constexpr size_t kConfigStoreSectors = 16;
    static constexpr uint32_t kConfigStoreOffset =
        kSoundStoreOffset - storage::SlotStore::RegionSize(1, kConfigStoreSectors);
    storage::SlotStore configStore_{flash_, kConfigStoreOffset, 1, kConfigStoreSectors};
    // The settings menu's values: one slot of one sector a copy, at the top
    // of the area kept for global settings, below the configuration
    static constexpr uint32_t kSettingsStoreOffset =
        kConfigStoreOffset - storage::SlotStore::RegionSize(1, 1);
    storage::SlotStore settingsStore_{flash_, kSettingsStoreOffset, 1, 1};

    // Parameter select/edit state (PLAY mode)
    int selectedParamIndex_ = -1;   // Index into currentEffect_'s parameters_ vector, -1 = none
    bool paramEditMode_ = false;    // true while the selected parameter is being edited via Encoder 1

    // Soft take-over for knobs 1-6; the expression pedal always applies directly
    static constexpr int kPickupKnobs = KNOB_EXP_IDX;
    KnobPickup knobPickup_[kPickupKnobs];

    // Control app synchronisation (ServiceAppSync)
    static constexpr uint32_t kSyncIntervalMs = 33;
    bool subscribed_ = false;
    uint32_t lastSyncMs_ = 0;
    uint8_t lastState_[kStateSize] = {};
    describe::ValueTracker valueTracker_;

    // Display rows an effect asks to redraw during Update() are drawn after
    // it returns, so Update() itself does no display work
    static constexpr size_t kMaxDeferredRows = 8;
    bool inEffectUpdate_ = false;
    EffectParameter* deferredRows_[kMaxDeferredRows] = {};
    size_t deferredRowCount_ = 0;

    // Timing, in System::GetTick() ticks: the counter is 32 bits, so tick
    // differences survive wrapping (GetUs() values do not).
    // callbackMaxTicks_ and blockSize_ are written by the audio callback
    // (aligned 32-bit stores) and read by the foreground.
    uint32_t ticksPerUs_ = 1;
    uint32_t updateMaxTicks_ = 0;
    volatile uint32_t callbackMaxTicks_ = 0;
    volatile uint32_t blockSize_ = 0;

    // The configuration the effects were built from: the stored one, or the
    // built-in default (configs/default.json). Its chain entries point into
    // that record.
    config::Configuration configuration_;

    // Which configuration is running, as GET_CONFIGURATION reports it
    enum class ConfigSource : uint8_t {
        BuiltIn = 0,                // None is stored
        Stored = 1,
        BuiltInAfterRefusal = 2,    // The stored copies could not be built
        PreviousAfterRefusal = 3,   // The newest stored copy could not be built
    };
    ConfigSource configSource_ = ConfigSource::BuiltIn;
    uint16_t configReadVersion_ = 0;  // The sound list version GET_CONFIGURATION encoded; 0 for none
    size_t configReadSize_ = 0;
    // After PUT_CONFIGURATION: restart once the reply has gone
    bool restartPending_ = false;
    uint32_t restartRequestedMs_ = 0;
    static constexpr uint32_t kRestartDelayMs = 500;

    // What each effect in effects_ costs, in the same order, measured at startup
    std::vector<EffectCost> effectCosts_;
    // What one of each primitive costs, in PrimitiveKey() order, and how
    // many the running configuration uses
    std::vector<EffectCost> primitiveCosts_;
    std::vector<uint8_t> primitiveUses_;
    size_t costLogLine_ = 0;  // Next line LogEffectCosts() writes; 0 is the summary
    uint32_t costLogLastMs_ = 0;
};

} // namespace perspective

#endif // PERSPECTIVE_PERSPECTIVE_H