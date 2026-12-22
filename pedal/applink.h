// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_APPLINK_H
#define PERSPECTIVE_PEDAL_APPLINK_H

// The control app's messages (docs/protocol.md): describing effects and
// chains, setting parameters, the sound list, the configuration, limits
// and costs, the settings, and the notifications a subscribed app is sent.
// Runs in the foreground from ServiceLink(), like the UI, so it reads
// effects and parameters directly. What only the pedal itself can do
// (select a sound, bypass, apply an edit) goes through PedalControl.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../core/describe/description.h"
#include "../core/link/link.h"

namespace perspective {

class Effect;
class EffectBuilder;
class EffectParameter;
class Hardware;
class CabIrs;
class PedalSettings;
class PedalStore;
class SoundList;

// What the control app needs from the pedal: Perspective implements it
class PedalControl {
public:
    virtual ~PedalControl() = default;

    // The mode as STATE reports it: 0 playing, 2 the tuner, 3 settings
    virtual uint8_t ModeCode() const = 0;
    bool Playing() const { return ModeCode() == 0; }
    bool InTuner() const { return ModeCode() == 2; }
    virtual bool Bypassed() const = 0;
    virtual bool MetronomeOn() const = 0;
    virtual bool VolumeMode() const = 0;
    // The effect playing, or nullptr for a sound that cannot be played
    virtual Effect* CurrentEffect() const = 0;
    virtual size_t CurrentEffectIndex() const = 0;
    // STATE (protocol version 13): the display row E1 has selected, or 255
    // for none (no current effect, tuner, the sound menu); whether E2 is
    // editing it; and the knobs waiting to be picked up, a bit each. In the
    // settings menu, these and FirstRow() are the menu's (version 19)
    virtual uint8_t SelectedRow() const = 0;
    virtual bool EditingSelected() const = 0;
    virtual uint8_t KnobsWaiting() const = 0;
    // The row at the top of the display's view, 0 with no current effect
    // (protocol version 17)
    virtual uint8_t FirstRow() const = 0;

    virtual void SelectSound(size_t index) = 0;
    virtual void SetBypass(bool bypassed) = 0;
    // The functions (protocol version 21): whether an expression pedal is
    // plugged in, what the tuner reads, and turning one on or off, as its
    // footswitch hold does. Called only when describe::FunctionAllowed()
    virtual bool ExpressionPedalIn() const = 0;
    virtual describe::TunerReading ReadTuner() const = 0;
    // What the cab plays (protocol version 23): 0 the filters, or on the
    // stereo build nothing, else the impulse response's slot, from 1
    virtual uint8_t CabPlaying() const = 0;
    virtual void SetFunction(describe::Function function, bool on) = 0;
    // Applies the settings to the tuner, metronome, relay and cab sim
    virtual void ApplySettings() = 0;
    // A parameter of the current effect set by the app. A top-level one is
    // shown and its knob picks it up; an inner one only runs Update()
    virtual void OnAppEdit(EffectParameter* param, bool inner) = 0;
    // Passes audio through dry (a configuration is being stored, then the
    // pedal restarts), or stops
    virtual void HoldDry(bool dry) = 0;
};

class AppLink : public link::MessageHandler {
public:
    AppLink(Hardware& hardware, PedalControl& pedal, PedalStore& store, EffectBuilder& builder,
            SoundList& sounds, PedalSettings& settings, CabIrs& cabIrs);

    bool HandleMessage(link::Link& link, link::MessageType type, uint8_t seq, const uint8_t* payload,
                       size_t len) override;

    // Sends a subscribed app what changed since the last call, at most every
    // kSyncIntervalMs: SETTINGS, STATE, TUNER and VALUES_CHANGED
    void Service();

    // After PUT_CONFIGURATION or RESTORE_DEFAULTS: restart once the reply has gone
    bool RestartPending() const { return restartPending_; }
    bool RestartDue(uint32_t now) const { return restartPending_ && now - restartRequestedMs_ >= kRestartDelayMs; }

private:
    static constexpr size_t kStateSize = describe::kStateSize;
    describe::State ReadState() const;
    void WriteState(uint8_t* out) const;
    // Sends TUNER while the tuner is open, if the reading changed
    void ServiceTuner(link::Link& link, uint32_t now);
    // Replies STATE, which also counts as notifying the change
    void ReplyState(link::Link& link, uint8_t seq);
    bool HandleSetParameter(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    // Protocol version 6: the sound list
    void HandleGetSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandlePutSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandleSaveSound(link::Link& link, uint8_t seq, size_t len);
    // Protocol version 7: the configuration
    void HandleGetConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandlePutConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    // Protocol version 22: back to the built-in configuration and its sounds
    void HandleRestoreDefaults(link::Link& link, uint8_t seq, size_t len);
    // Protocol version 23: the cab impulse responses
    void HandleGetCabIrs(link::Link& link, uint8_t seq, size_t len);
    void HandlePutCabIr(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandleDeleteCabIr(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    // Protocol version 8: limits and costs
    void HandleGetLimits(link::Link& link, uint8_t seq, size_t len);
    void HandleGetCosts(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    // Protocol version 11: settings
    void HandleGetSettings(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandleDescribeType(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    void HandleSetSetting(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len);
    // False if it was not sent
    bool SendSettings(link::Link& link, uint8_t seq);

    Hardware& hardware_;
    PedalControl& pedal_;
    PedalStore& store_;
    EffectBuilder& builder_;
    SoundList& soundList_;
    PedalSettings& settings_;
    CabIrs& cabIrs_;
    const std::vector<Effect*>& effects_;

    static constexpr uint32_t kSyncIntervalMs = 33;
    bool subscribed_ = false;
    uint32_t lastSyncMs_ = 0;
    uint8_t lastState_[kStateSize] = {};
    static constexpr uint32_t kTunerIntervalMs = 100;
    uint8_t lastTuner_[describe::kTunerSize] = {};
    bool tunerSent_ = false;  // Since the tuner opened
    uint32_t lastTunerMs_ = 0;
    describe::ValueTracker valueTracker_;

    uint16_t soundReadVersion_ = 0;   // The version encoded for GET_SOUNDS; 0 for none
    size_t soundReadSize_ = 0;
    uint16_t configReadVersion_ = 0;  // The sound list version GET_CONFIGURATION encoded; 0 for none
    size_t configReadSize_ = 0;

    bool restartPending_ = false;
    uint32_t restartRequestedMs_ = 0;
    static constexpr uint32_t kRestartDelayMs = 500;
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_APPLINK_H
