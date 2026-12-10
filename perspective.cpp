// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "perspective.h"
#include "effects/effect.h"
#include "parameters/effectparameter.h"
#include "parameters/valueparameter.h"
#include "parameters/enumparameter.h"
#include "parameters/timeparameter.h"
#include "parameters/integerparameter.h"
#include "effects/effectfactory.h"
#include "effects/defaultconfiguration.h"
#include "effects/tempoeffect.h"
#include "sounds.h"
#include "configlimits.h"
#include "globalsettings.h"
#include "effects/innerparameters.h"
#include "core/chain/chain.h"
#include "core/link/log.h"
#include "core/link/pages.h"
#include "core/describe/description.h"
#include <cmath>
#include <cstring>
#include <malloc.h>

using namespace perspective;

Perspective* g_perspective = nullptr;

// Declared in effects/tempoeffect.h; Bass until Perspective exists
int perspective::CurrentMetronomeMode() {
    return g_perspective ? g_perspective->GetMetronomeMode() : 0;
}

static void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size) {
    if (g_perspective) {
        g_perspective->AudioCallbackImpl(in, out, size);
    }
}



Perspective::Perspective() 
    : currentEffect_(nullptr) {
    g_perspective = this;

    // Create settings parameters (unified model)
    // Tuning reference (matches TunerEffect)
    auto* tuningRef = new ValueParameter("E1 Tuner Ref", 420.0f, 460.0f, 440.0f, 2);
    tuningRef->BindEncoder(ENCODER_1_IDX, 0.5f);
    settingsParameters_.push_back(tuningRef);

    // Metronome volume (log taper)
    auto* metVol = new ValueParameter("K1 Met Vol", 0.0f, 1.0f, 0.7f, 0);
    metVol->BindPotentiometer(KNOB_1_IDX, PotCurve::LOG);
    settingsParameters_.push_back(metVol);

    // Metronome mode (knob 2)
    static const char* kMetronomeModes[] = {"Bass", "Snare", "High", "Click"};
    auto* modeParam = new EnumParameter("K2 Met Mode", kMetronomeModes, 4, 0, 1);
    modeParam->BindPotentiometer(KNOB_2_IDX);
    settingsParameters_.push_back(modeParam);

    // Bypass type (encoder 2)
    static const char* kBypassTypeLabels[] = {"Pass", "True"};
    auto* bypassParam = new EnumParameter("E2 Bypass", kBypassTypeLabels, 2, 0, 3);
    bypassParam->BindEncoder(ENCODER_2_IDX);
    settingsParameters_.push_back(bypassParam);

#if defined(PERSPECTIVE_PLATFORM_AMP)
    // Cab sim controls. The cab is permanently in circuit on channel 2, so
    // these are global settings rather than per-effect parameters. Low cut and
    // cone resonance are left at the cab's own defaults; these three are the
    // ones worth reaching for when matching a desk or a power amp.
    auto* cabRoll = new ValueParameter("K3 Cab Roll", 2500.0f, 7000.0f, 4200.0f, 4);
    cabRoll->BindPotentiometer(KNOB_3_IDX, PotCurve::LOG);
    settingsParameters_.push_back(cabRoll);

    auto* cabPres = new ValueParameter("K4 Cab Pres", -6.0f, 9.0f, 4.0f, 5);
    cabPres->BindPotentiometer(KNOB_4_IDX, PotCurve::LIN);
    settingsParameters_.push_back(cabPres);

    auto* cabVol = new ValueParameter("K5 Cab Vol", -12.0f, 12.0f, 0.0f, 6);
    cabVol->BindPotentiometer(KNOB_5_IDX, PotCurve::LIN);
    settingsParameters_.push_back(cabVol);
#endif

    // Stable IDs, saved with the values (settings::kId...): the menu's
    // settings above are their kSettingsParam indices. Never renumber one; a
    // new setting takes the next.
    for (size_t i = 0; i < settingsParameters_.size(); i++) settingsParameters_[i]->SetId(static_cast<uint8_t>(i));

    // Start on the first sound or the last one used (encoder 1's push)
    static const char* kStartOnLabels[] = {"First", "Last"};
    startOnParam_ = new EnumParameter("E1 Btn Start", kStartOnLabels, 2, 0,
                                      static_cast<int>(settingsParameters_.size()));
    startOnParam_->BindButton(ENCODER_1_BUTTON_IDX);
    startOnParam_->SetId(settings::kIdStartOn);
    settingsParameters_.push_back(startOnParam_);

    // The sound to start on: kept with the settings, not shown or set
    lastSoundParam_ = new IntegerParameter("Last Sound", 0, static_cast<int>(config::kMaxSounds) - 1, 0, -1);
    lastSoundParam_->SetInternal(true);
    lastSoundParam_->SetId(settings::kIdLastSound);
    settingsParameters_.push_back(lastSoundParam_);

    // Expression pedal calibration: set by a sweep in the menu or by the app
    expHeelParam_ = new ValueParameter("Exp Heel", 0.0f, 1.0f, settings::kDefaultExpHeel, -1);
    expHeelParam_->SetId(settings::kIdExpHeel);
    settingsParameters_.push_back(expHeelParam_);
    expToeParam_ = new ValueParameter("Exp Toe", 0.0f, 1.0f, settings::kDefaultExpToe, -1);
    expToeParam_->SetId(settings::kIdExpToe);
    settingsParameters_.push_back(expToeParam_);
}

Perspective::~Perspective() {

}

void Perspective::Init() {
    hardware.Init(GetEventHandler());

    uint32_t tickFreq = System::GetTickFreq();
    ticksPerUs_ = tickFreq >= 1000000 ? tickFreq / 1000000 : 1;

    // Before restarting into the bootloader for a firmware update, stop
    // effect processing so the restart does not cut off a half-updated effect.
    hardware.GetLink().SetBeforeBootloader([](void* context) {
        static_cast<Perspective*>(context)->switchingEffect_ = true;
    }, this);

    LoadEffects(); // Load effects before registering listeners so we can populate effect selection menu

    LoadSounds();
    LoadSettings();  // After the tuner and cab sim are built, before the first sound
    // The first sound, or the last one used if the settings say so and it
    // is still in the list
    size_t first = 0;
    if (StartOnLast()) {
        size_t last = static_cast<size_t>(lastSoundParam_->GetValue());
        if (last < sounds_.size()) first = last;
    }
    trackedSound_ = first;
    SelectSound(first);

    // Effect messages from the control app, handled in Exec() via ServiceLink()
    hardware.GetLink().SetMessageHandler(this);

    // Initialize perspective-specific UI elements
    RegisterEventListeners();

    hardware.StartAudio(AudioCallback);
}

void Perspective::Exec() {
    while(true) {
        if (mode_ == PerspectiveMode::TUNER) {
            // In tuner mode skip control/event processing - only sw1 is polled, for exit.
            // Debounced, so the release after entering cannot bounce into an exit.
            perspective::Switch* sw1 = hardware.GetSwitch(0);
            if (sw1) {
                sw1->Process();
                bool pressed = sw1->IsDown();
                if (!tunerSw1ReleasedOnce_) {
                    if (!pressed) tunerSw1ReleasedOnce_ = true;
                } else if (pressed) {
                    // The press is spent: releasing it does not step to the next sound
                    hardware.ConsumeSwitchPress(0);
                    ExitTunerMode();
                }
            }

            uint32_t now = System::GetNow();
            if (now - lastTunerDisplayTime_ >= 100) {
                lastTunerDisplayTime_ = now;
                UpdateTunerDisplay();
            }
        } else {
            hardware.ProcessControls();
            eventHandler_.ProcessEvents();
        }

        // Write the sound list outside event handling, after a menu action.
        // switchingEffect_ passes audio through dry during the write.
        if (pendingSoundSave_) {
            pendingSoundSave_ = false;
            switchingEffect_ = true;
            SaveSoundsToFlash();
            switchingEffect_ = false;
        }

        if (volumeMode_) {
            UpdateVolumeLevel();
        }
        ServiceCalibration();
        ServiceSettingsWrite();

        // Control link: runs in every mode, including the tuner.
        LogEffectCosts();
        ServiceAppSync();
        hardware.ServiceLink();

        // A new configuration is stored: restart into it once the reply has gone
        if (restartPending_ && System::GetNow() - restartRequestedMs_ >= kRestartDelayMs) {
            NVIC_SystemReset();
        }
    }
}     
// ---------------------------------------------------------------------------
// Control app messages (docs/protocol.md). Runs in the foreground from
// ServiceLink(), like the UI, so it can read effects and parameters directly.

namespace {

// The stored configuration the effects were built from: their chain
// entries point into it, so it lives as long as they do
uint8_t DSY_SDRAM_BSS g_configRecord[0xFFFF];

uint16_t ReadU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint8_t ModeCode(PerspectiveMode mode) {
    switch (mode) {
        case PerspectiveMode::PLAY:     return 0;
        case PerspectiveMode::TUNER:    return 2;
        case PerspectiveMode::SETTINGS: return 3;
    }
    return 0;
}

// Pickup counts a knob as at the stored value within this fraction of the
// range; otherwise it must pass through it. Enum and integer values must match.
constexpr float kPickupTolerance = 0.005f;

float PickupTolerance(const EffectParameter* param) {
    ParameterKind kind = param->GetKind();
    if (kind == ParameterKind::ENUM || kind == ParameterKind::INTEGER) return 0.5f;
    return kPickupTolerance * (param->GetMax() - param->GetMin());
}

} // namespace

void Perspective::WriteState(uint8_t* out) const {
    uint8_t flags = 0;
    if (bypassMode_) flags |= 0x01;
    if (!currentEffect_) flags |= 0x02;  // An invalid sound: audio passes through
    if (metronomeEnabled_) flags |= 0x04;
    if (volumeMode_) flags |= 0x08;
    if (soundEdited_) flags |= 0x10;  // Differs from the saved sound: the title shows *
    out[0] = ModeCode(mode_);
    out[1] = currentEffect_ && currentEffectIndex_ < 0xFF
        ? static_cast<uint8_t>(currentEffectIndex_) : describe::kNoIndex;
    out[2] = static_cast<uint8_t>(currentSound_);
    out[3] = flags;
    out[4] = static_cast<uint8_t>(sounds_.size());
}

// Replies STATE, which also counts as notifying the change
void Perspective::ReplyState(link::Link& link, uint8_t seq) {
    WriteState(lastState_);
    link.Send(link::MessageType::State, seq, lastState_, kStateSize);
}

// Sends the app what changed since the last call, at most every
// kSyncIntervalMs, once it has subscribed: STATE when the mode, effect,
// preset or flags change, and VALUES_CHANGED for parameter values.
void Perspective::ServiceAppSync() {
    link::Link& link = hardware.GetLink();
    if (!link.IsConnected()) {
        subscribed_ = false;
        return;
    }
    if (!subscribed_) return;

    uint32_t now = System::GetNow();
    if (now - lastSyncMs_ < kSyncIntervalMs) return;
    lastSyncMs_ = now;

    // Settings changed on the pedal (the menu, a sweep)
    if (settingsChanged_) {
        settingsChanged_ = false;
        SendSettings(link, 0);
    }

    uint8_t state[kStateSize];
    WriteState(state);
    if (std::memcmp(state, lastState_, kStateSize) != 0
        && link.Send(link::MessageType::State, 0, state, kStateSize)) {
        std::memcpy(lastState_, state, kStateSize);
    }

    // A different effect: the app reads its values after the STATE change
    if (valueTracker_.GetEffect() != currentEffect_) {
        valueTracker_.Reset(currentEffect_);
        return;
    }
    static uint8_t buf[link::kMaxPayload];
    size_t len = valueTracker_.WriteChanges(static_cast<uint8_t>(currentEffectIndex_), buf, sizeof(buf));
    if (len > 0 && link.Send(link::MessageType::ValuesChanged, 0, buf, len)) {
        valueTracker_.Commit();
    }
}

bool Perspective::HandleSetParameter(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::SetParameter);
    if (len != 7 || payload[0] >= effects_.size()) {
        return link.SendError(link::ErrorCode::BadPayload, type, seq);
    }
    // Only the current effect, while the pedal is showing it
    if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_ || !currentEffect_ || payload[0] != currentEffectIndex_) {
        return link.SendError(link::ErrorCode::BadState, type, seq);
    }
    EffectParameter* param = describe::FindParameter(currentEffect_, payload[1], payload[2]);
    float value;
    std::memcpy(&value, payload + 3, sizeof(value));
    if (!param || param->IsInternal() || !std::isfinite(value)) {
        return link.SendError(link::ErrorCode::BadPayload, type, seq);
    }
    // Inside a chain, what the chain sets (a fixed value, a mapping, tap
    // tempo) would overwrite an edit or be overwritten by the chain
    const bool inner = payload[1] != 0;
    if (inner && !IsEditableInner(param)) {
        return link.SendError(link::ErrorCode::NotSupported, type, seq);
    }

    switch (param->GetKind()) {
        case ParameterKind::ENUM:
            static_cast<EnumParameter*>(param)->SetSelectedIndex(static_cast<int>(std::lround(value)));
            break;
        case ParameterKind::INTEGER:
            param->SetValue(std::round(value));
            break;
        default:
            param->SetValue(value);
            break;
    }
    if (inner) {
        // Not on the pedal's display or knobs: its own row and knob binding
        // are the inner effect's, not the chain's
        UpdateCurrentEffect();
        NoteSoundEdited();
    } else {
        OnParameterEdited(param);
        ArmKnobPickupFor(param);
    }
    valueTracker_.Note(param);

    // Reply with the value applied, after clamping and rounding
    uint8_t reply[8];
    float applied = param->GetValue();
    reply[0] = payload[0];
    reply[1] = 1;
    reply[2] = payload[1];
    reply[3] = param->GetId();
    std::memcpy(reply + 4, &applied, sizeof(applied));
    return link.Send(link::MessageType::ValuesChanged, seq, reply, sizeof(reply));
}

bool Perspective::HandleMessage(link::Link& link, link::MessageType type, uint8_t seq,
                                const uint8_t* payload, size_t len) {
    using link::MessageType;
    static uint8_t reply[link::kMaxPayload];
    size_t replyLen = 0;
    MessageType replyType = MessageType::Ack;

    switch (type) {
        case MessageType::GetState: {
            if (len != 0) break;
            WriteState(reply);
            replyLen = kStateSize;
            replyType = MessageType::State;
            break;
        }
        case MessageType::ListEffects:
            if (len != 1) break;
            replyLen = describe::WriteEffectList(effects_, payload[0], reply, sizeof(reply));
            replyType = MessageType::EffectList;
            break;
        case MessageType::DescribeEffect:
        case MessageType::GetValues:
        case MessageType::GetChain: {
            if (len != 3 || payload[0] >= effects_.size()) break;
            Effect* effect = effects_[payload[0]];
            uint16_t start = ReadU16(payload + 1);
            if (type == MessageType::GetChain) {
                if (!describe::IsChain(effect)) {
                    link.SendError(link::ErrorCode::NotSupported, static_cast<uint8_t>(type), seq);
                    return true;
                }
                replyLen = describe::WriteChain(effect, payload[0], start, reply, sizeof(reply));
                replyType = MessageType::Chain;
            } else if (type == MessageType::DescribeEffect) {
                replyLen = describe::WriteDescription(effect, payload[0], start, reply, sizeof(reply));
                replyType = MessageType::EffectDescription;
            } else {
                replyLen = describe::WriteValues(effect, payload[0], start, reply, sizeof(reply));
                replyType = MessageType::Values;
            }
            break;
        }
        case MessageType::SetParameter:
            HandleSetParameter(link, seq, payload, len);
            return true;
        case MessageType::GetSounds:
            HandleGetSounds(link, seq, payload, len);
            return true;
        case MessageType::PutSounds:
            HandlePutSounds(link, seq, payload, len);
            return true;
        case MessageType::SaveSound:
            HandleSaveSound(link, seq, len);
            return true;
        case MessageType::GetConfiguration:
            HandleGetConfiguration(link, seq, payload, len);
            return true;
        case MessageType::GetLimits:
            HandleGetLimits(link, seq, len);
            return true;
        case MessageType::GetCosts:
            HandleGetCosts(link, seq, payload, len);
            return true;
        case MessageType::GetSettings:
            HandleGetSettings(link, seq, payload, len);
            return true;
        case MessageType::SetSetting:
            HandleSetSetting(link, seq, payload, len);
            return true;
        case MessageType::PutConfiguration:
            HandlePutConfiguration(link, seq, payload, len);
            return true;
        case MessageType::SelectSound: {
            if (len != 1 || payload[0] >= sounds_.size()) break;
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            SelectSound(payload[0]);
            ReplyState(link, seq);
            return true;
        }
        case MessageType::SelectEffect: {
            // Kept from before sounds: the first valid sound on that chain
            if (len != 1 || payload[0] >= effects_.size()) break;
            int found = -1;
            for (size_t i = 0; i < sounds_.size() && found < 0; i++) {
                if (FindChainForSound(sounds_[i], effects_) == payload[0] && SoundIsPlayable(sounds_[i], effects_)) {
                    found = static_cast<int>(i);
                }
            }
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_ || found < 0) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            if (currentEffect_ != effects_[payload[0]]) SelectSound(static_cast<size_t>(found));
            ReplyState(link, seq);
            return true;
        }
        case MessageType::SetBypass: {
            if (len != 1 || payload[0] > 1) break;
            if (mode_ != PerspectiveMode::PLAY) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            if ((payload[0] != 0) != bypassMode_) ToggleBypass();
            ReplyState(link, seq);
            return true;
        }
        case MessageType::LoadPreset:
        case MessageType::GetPreset:
        case MessageType::PutPreset:
        case MessageType::DeletePreset:
            // There are no preset slots: sounds replace them
            link.SendError(link::ErrorCode::NotSupported, static_cast<uint8_t>(type), seq);
            return true;
        case MessageType::Subscribe: {
            if (len != 1 || payload[0] > 1) break;
            subscribed_ = payload[0] != 0;
            valueTracker_.Reset(subscribed_ ? currentEffect_ : nullptr);
            ReplyState(link, seq);
            return true;
        }
        default:
            return false;
    }

    if (replyLen == 0) {
        link.SendError(link::ErrorCode::BadPayload, static_cast<uint8_t>(type), seq);
    } else {
        link.Send(replyType, seq, reply, replyLen);
    }
    return true;
}

void Perspective::AudioCallbackImpl(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size) {
    // Timing only: reads a timer, no other work (see ResetTiming())
    const uint32_t callbackStart = System::GetTick();
    float ledPulseBrightness = 0.0f;

#if !defined(PERSPECTIVE_PLATFORM_AMP)
    // If nothing is plugged into the right input, duplicate the left input
    // into it rather than feeding stereo effects a floating/silent channel.
    // in[] is const (it is a DMA buffer), so this is a pointer choice, not a
    // copy — everywhere below that would otherwise read in[1] reads rightIn.
    const float* rightIn = hardware.IsJackRightInInserted() ? in[1] : in[0];
#endif

#if defined(PERSPECTIVE_PLATFORM_AMP)
    // Channel 2 is an independent path, not a branch of channel 1: the
    // analogue power amp simulator's output arrives on input 2 and leaves
    // through the cab sim as a DI feed.
    //
    // It sits outside the mode handling below on purpose. Channel 1 is the FX
    // loop insert, so bypass, tuner and invalid sounds are all about the loop —
    // muting the DI because the player reached for the tuner would cut front
    // of house mid-set.
    if (cabSimEffect_) {
        cabSimEffect_->Process(in[1], out[1], size);
    } else {
        for (size_t i = 0; i < size; i++) out[1][i] = in[1][i];
    }
#endif

    if (switchingEffect_) {
        for (size_t i = 0; i < size; i++) {
            out[0][i] = in[0][i];
#if !defined(PERSPECTIVE_PLATFORM_AMP)
            out[1][i] = rightIn[i];
#endif
        }
    } else if (mode_ == PerspectiveMode::TUNER && tunerEffect_) {
        // Tuner mode: process for pitch detection but mute output.
        // Mono on both platforms — the output is zeroed regardless, and the
        // stereo path would feed the detector channel 0 then channel 1 through
        // the same state, so on a mono guitar rig it saw signal interleaved
        // with silence.
        tunerEffect_->Process(in[0], out[0], size);
        for (size_t i = 0; i < size; i++) {
            out[0][i] = 0.0f;
#if !defined(PERSPECTIVE_PLATFORM_AMP)
            out[1][i] = 0.0f;
#endif
        }
    } else if (currentEffect_ && !bypassMode_) {
        // Hand the dry input down as a sidechain key before processing, so
        // detector-driven effects can follow the guitar rather than their own input.
        currentEffect_->SetKeyInput(in[0], size);
#if defined(PERSPECTIVE_PLATFORM_AMP)
        // Mono FX loop insert; channel 2 was handled above
        currentEffect_->Process(in[0], out[0], size);
#else
        currentEffect_->ProcessStereo(in[0], rightIn, out[0], out[1], size);
#endif
        ledPulseBrightness = currentEffect_->GetTempoPulseBrightness();
        hardware.SetLedBrightness(LED_2_IDX, currentEffect_->GetEnvelopeBrightness());
    } else {
        // Bypass, or an invalid sound (no current effect): pass input through unchanged
        for (size_t i = 0; i < size; i++){
            out[0][i] = in[0][i];
#if !defined(PERSPECTIVE_PLATFORM_AMP)
            out[1][i] = rightIn[i];
#endif
        }
    }

#if !defined(PERSPECTIVE_PLATFORM_AMP)
    // If nothing is plugged into the right output, fold the stereo image
    // down to mono on the left output rather than losing whatever is on the
    // right when it has nowhere to go. Placed after every branch above so it
    // applies uniformly regardless of how out[0]/out[1] were produced.
    if (!hardware.IsJackRightOutInserted()) {
        for (size_t i = 0; i < size; i++) {
            out[0][i] = 0.5f * (out[0][i] + out[1][i]);
        }
    }
#endif

    if (volumeMode_) {
        float vol = volumeLevel_;
        for (size_t i = 0; i < size; i++) {
            out[0][i] *= vol;
#if !defined(PERSPECTIVE_PLATFORM_AMP)
            out[1][i] *= vol;
#endif
        }
    }

    hardware.SetLedBrightness(LED_1_IDX, ledPulseBrightness);

    // The loudest sample in or out, so settings are written only when
    // nobody would hear the write (ServiceSettingsWrite()). The foreground
    // reads and clears it; a block lost to that race only delays a write.
    float peak = audioPeak_;
    for (size_t i = 0; i < size; i++) {
        float a = std::fabs(in[0][i]);
        float b = std::fabs(out[0][i]);
        if (a > peak) peak = a;
        if (b > peak) peak = b;
#if !defined(PERSPECTIVE_PLATFORM_AMP)
        float c = std::fabs(out[1][i]);
        if (c > peak) peak = c;
#endif
    }
    audioPeak_ = peak;

    uint32_t elapsed = System::GetTick() - callbackStart;
    if (elapsed > callbackMaxTicks_) callbackMaxTicks_ = elapsed;
    blockSize_ = static_cast<uint32_t>(size);
}

void Perspective::RegisterEventListeners() {
    // Register event listeners, setup display, etc.
    
    // Generic listener for knob changes - updates effect parameters
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) return;
            if (!currentEffect_) return;
            
            // Find parameter with matching index
            for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
                EffectParameter* param = currentEffect_->GetParameter(i);
                if (param && param->GetIndex() == event.controlIndex) {
                    // Update parameter based on control binding
                    if (param->GetControlBinding() == ControlBinding::POTENTIOMETER) {
                        Knob* knob = static_cast<Knob*>(event.source);
                        float normalizedValue = knob->Value(); // Get processed value from knob

                        // Soft take-over: after the value was set another way (effect or
                        // preset change, or the app), the knob takes control only once it
                        // reaches or passes the stored value, so the value never jumps.
                        if (event.controlIndex >= 0 && event.controlIndex < kPickupKnobs) {
                            KnobPickup& pickup = knobPickup_[event.controlIndex];
                            if (!pickup.Offer(param->ValueForKnob(normalizedValue), param->GetValue(),
                                              PickupTolerance(param))) {
                                break; // Not caught yet - ignore this movement
                            }
                        }

                        param->SetNormalizedValueWithCurve(normalizedValue);
                        OnParameterEdited(param);
                        break;
                    }
                }
            }
        },
        UIEventType::KNOB_CHANGED
    );

    // Play: Encoder 1 rotate = select parameter, Encoder 2 rotate = set value
    // of selected parameter (while editing), or turn through the sound menu
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) return;
            if (!currentEffect_) return;
            if (paramEditMode_) return; // Selection locked while editing
            if (event.value > 0) {
                SelectAdjacentParameter(1);
            } else if (event.value < 0) {
                SelectAdjacentParameter(-1);
            }
        },
        UIEventType::ENCODER_CHANGED,
        ENCODER_1_IDX
    );
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            if (soundMenuOpen_) {
                TurnSoundMenu(event.value);
                return;
            }
            if (!currentEffect_) return;
            if (!paramEditMode_) return; // Rotation only adjusts value while editing
            AdjustSelectedParameter(event.value);
        },
        UIEventType::ENCODER_CHANGED,
        ENCODER_2_IDX
    );

    // Settings mode: handle all settings parameters (knob/encoder)
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::SETTINGS) return;
            for (size_t i = 0; i < settingsParameters_.size(); i++) {
                EffectParameter* param = settingsParameters_[i];
                if (param && param->GetIndex() == event.controlIndex && param->GetControlBinding() == ControlBinding::ENCODER) {
                    if (event.value > 0) {
                        param->Increment(event.value);
                    } else if (event.value < 0) {
                        param->Decrement(-event.value);
                    }
                    UpdateParameterDisplay(param, param->GetDisplayIndex() + 1);
                    break;
                }
            }
        },
        UIEventType::ENCODER_CHANGED
    );
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::SETTINGS) return;
            for (size_t i = 0; i < settingsParameters_.size(); i++) {
                EffectParameter* param = settingsParameters_[i];
                if (param && param->GetIndex() == event.controlIndex && param->GetControlBinding() == ControlBinding::POTENTIOMETER) {
                    Knob* knob = static_cast<Knob*>(event.source);
                    float normalizedValue = knob->Value();
                    param->SetNormalizedValueWithCurve(normalizedValue);
                    UpdateParameterDisplay(param, param->GetDisplayIndex() + 1);
                }
            }
        },
        UIEventType::KNOB_CHANGED
    );
    
    // Settings mode: encoder 1's push sets Start On, encoder 2's starts and
    // ends an expression pedal sweep
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::SETTINGS) return;
            if (event.controlIndex == ENCODER_1_BUTTON_IDX && startOnParam_) {
                startOnParam_->OnButtonPress();
                UpdateParameterDisplay(startOnParam_, startOnParam_->GetDisplayIndex() + 1);
            } else if (event.controlIndex == ENCODER_2_BUTTON_IDX) {
                ToggleCalibration();
            }
        },
        UIEventType::BUTTON_RELEASED
    );

    // Generic listener for button presses - updates toggle parameters
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) return;
            if (!currentEffect_) return;
            
            // Find parameter with matching index
            for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
                EffectParameter* param = currentEffect_->GetParameter(i);
                if (param && param->GetIndex() == event.controlIndex) {
                    // Update parameter based on control binding
                    if (param->GetControlBinding() == ControlBinding::BUTTON) {
                        // A time parameter's mode toggle only fires while that time
                        // parameter is selected in edit mode.
                        EffectParameter* pairedTime = FindTimeParameterForModeToggle(param);
                        if (pairedTime != nullptr) {
                            bool isSelected = selectedParamIndex_ >= 0
                                && currentEffect_->GetParameter(static_cast<size_t>(selectedParamIndex_)) == pairedTime;
                            if (!isSelected) break;
                        }

                        param->OnButtonPress();
                        OnParameterEdited(param);
                        break;
                    }
               }
            }
        },
        UIEventType::BUTTON_RELEASED
    );
    
    // Register listener for Switch_1 being pressed (next sound / exit settings)
    // Note: tuner exit is handled via direct polling in Exec() to bypass event timing issues
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::SETTINGS) {
                ExitSettingsMode();
                return;
            }
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) return;
            if (sounds_.empty()) return;
            SelectSound((currentSound_ + 1) % sounds_.size());  // Wraps to the first
        },
        UIEventType::BUTTON_RELEASED,
        0  // Index 0 = Switch_1
    );

    // Encoder 2 button: confirms in the sound menu, otherwise toggles
    // parameter edit mode
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            if (soundMenuOpen_) {
                PushSoundMenu();
            } else {
                ToggleParameterEditMode();
            }
        },
        UIEventType::BUTTON_RELEASED,
        ENCODER_2_BUTTON_IDX
    );
    
    // Register listener for Switch_1 being held (open the sound menu, or leave
    // it without changing anything)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            if (soundMenuOpen_) {
                CloseSoundMenu(true);
            } else {
                OpenSoundMenu();
            }
        },
        UIEventType::BUTTON_HELD,
        0  // Index 0 = Switch_1
    );

    // Register listener for Switch_1 + Switch_2 held together (enter settings mode)
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) return;
            bool isSwitch1And2 = (event.controlIndex == 0 && event.previousValue == 1)
                              || (event.controlIndex == 1 && event.previousValue == 0);
            if (isSwitch1And2) {
                EnterSettingsMode();
            }
        },
        UIEventType::BUTTONS_HELD_TOGETHER
    );
    
    // Register listener for Switch_2 being pressed (previous sound)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) return;
            if (sounds_.empty()) return;
            SelectSound((currentSound_ + sounds_.size() - 1) % sounds_.size());  // Wraps to the last
        },
        UIEventType::BUTTON_RELEASED,
        1  // Index 1 = Switch_2
    );

    // Register listener for Switch_2 being held (enter tuner mode)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::PLAY && !soundMenuOpen_) {
                EnterTunerMode();
            }
        },
        UIEventType::BUTTON_HELD,
        1  // Index 1 = Switch_2
    );
    
    // Register listener for Switch_3 being pressed (bypass toggle) - works while playing
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            ToggleBypass();
        },
        UIEventType::BUTTON_RELEASED,
        2  // Index 2 = Switch_3
    );
    
    // Register listener for Switch_3 being held (enter/exit volume mode)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            if (volumeMode_) {
                ExitVolumeMode();
            } else if (CanEnterVolumeMode()) {
                EnterVolumeMode();
            }
        },
        UIEventType::BUTTON_HELD,
        2  // Index 2 = Switch_3
    );
    
    // Register listener for Switch_4 being pressed (tap tempo) - works while playing
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            HandleTapTempo();
        },
        UIEventType::BUTTON_RELEASED,
        3  // Index 3 = Switch_4
    );
    
    // Register listener for Switch_4 being held (metronome toggle) - works while playing
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            ToggleMetronome();
        },
        UIEventType::BUTTON_HELD,
        3  // Index 3 = Switch_4
    );

}

void Perspective::ToggleBypass() {
    bypassMode_ = !bypassMode_;
    
    // Control hardware true bypass relay
    if (bypassMode_ && bypassType_ == BypassType::TRUE_BYPASS) {
        hardware.SetTrueBypass(true);  // Drive pin LOW to activate relay
    } else {
        hardware.SetTrueBypass(false); // Drive pin HIGH to deactivate relay
    }
    
    UpdateStatusDisplay();
}

void Perspective::HandleTapTempo() {
    if (!currentEffect_) return;
    
    uint32_t currentTime = hardware.system.GetNow();
    
    // Check if this is a valid tap (within timeout)
    if (lastTapTime_ > 0 && (currentTime - lastTapTime_) < TAP_TIMEOUT_MS) {
        // Calculate interval between taps
        tapInterval_ = currentTime - lastTapTime_;
        
        // Convert interval to frequency (Hz)
        // interval is in milliseconds, so frequency = 1000 / interval
        float tempoHz = 1000.0f / static_cast<float>(tapInterval_);
        
        // Tap tempo sets the effect's tempo parameter (or a compound's time
        // parameters in tempo mode): update the effect and show the new value
        currentEffect_->SetTempo(tempoHz);
        lastTempoBpm_ = tempoHz * 60.0f;
        UpdateCurrentEffect();
        RefreshParameterDisplays();
    }
    
    // Store current tap time for next tap
    lastTapTime_ = currentTime;
}

void Perspective::ToggleMetronome() {
    if (!currentEffect_) return;
    
    // Toggle global metronome state
    metronomeEnabled_ = !metronomeEnabled_;
    
    // Propagate to current effect
    currentEffect_->SetMetronomeEnabled(metronomeEnabled_);
    currentEffect_->SetMetronomeLevel(metronomeLevel_);
    UpdateCurrentEffect();

    UpdateStatusDisplay();
}

void Perspective::EnterVolumeMode() {
    volumeMode_ = true;
    UpdateStatusDisplay();
}

void Perspective::ExitVolumeMode() {
    volumeMode_ = false;
    volumeLevel_ = 1.0f;
    UpdateStatusDisplay();
}

void Perspective::UpdateVolumeLevel() {
    Knob* expKnob = hardware.GetKnob(KNOB_EXP_IDX);
    if (!expKnob) return;
    expKnob->Process(); // refresh raw_ from ADC
    expKnob->Filter();  // apply smoothing, update raw_val_
    float v = expKnob->Value(); // calibrated 0-1
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    volumeLevel_ = ApplyPotCurve(PotCurve::LOG, v); // LOG taper (ym=0.12)
}

bool Perspective::CanEnterVolumeMode() const {
    return hardware.IsJackExpressionInserted()
        && currentEffect_
        && !currentEffect_->UsesExpressionPedal();
}

namespace {

// The heap is RAM_D2 from the end symbol (STM32H750IB_sram.lds); nothing
// stops it growing past the end of that RAM, so watch the headroom
constexpr size_t kHeapRegionBytes = 256 * 1024;

// Never allocated from the system, plus freed blocks
size_t HeapFreeBytes() {
    struct mallinfo info = mallinfo();
    size_t arena = static_cast<size_t>(info.arena);
    size_t unused = arena < kHeapRegionBytes ? kHeapRegionBytes - arena : 0;
    return unused + static_cast<size_t>(info.fordblks);
}

} // namespace

void Perspective::LoadEffects() {
    float sampleRate = hardware.AudioSampleRate();
    // The stored configuration, then the copy before it, then the built-in
    // one: a stored configuration that cannot be built in full is not used
    static_assert(sizeof(g_configRecord) >= storage::SlotStore::PayloadFor(kConfigStoreSectors),
                  "room to load the slot");
    MeasurePrimitiveCosts();
    size_t len = 0;
    if (configStore_.Load(0, g_configRecord, len) == storage::SlotStore::Status::Present) {
        if (BuildConfiguration(g_configRecord, len, "stored", true)) {
            configSource_ = ConfigSource::Stored;
        } else if (configStore_.LoadPrevious(0, g_configRecord, len) == storage::SlotStore::Status::Present
                   && BuildConfiguration(g_configRecord, len, "previous", true)) {
            configSource_ = ConfigSource::PreviousAfterRefusal;
            logging::Warn("Configuration: using the one stored before");
        } else {
            configSource_ = ConfigSource::BuiltInAfterRefusal;
            logging::Warn("Configuration: using the built-in one");
        }
    }
    if (configSource_ == ConfigSource::BuiltIn || configSource_ == ConfigSource::BuiltInAfterRefusal) {
        // The host tests decode and build it, so a failure means a broken build
        BuildConfiguration(kDefaultConfiguration, sizeof(kDefaultConfiguration), "built-in", false);
    }
    primitiveUses_.assign(PrimitiveCount(), 0);
    {
        std::vector<size_t> uses(PrimitiveCount());
        char why[64];
        if (CountPrimitiveUses(configuration_, uses.data(), why, sizeof(why))) {
            for (size_t t = 0; t < uses.size(); t++) primitiveUses_[t] = static_cast<uint8_t>(uses[t] < 0xFF ? uses[t] : 0xFF);
        }
    }
    CheckSounds();
    
    // Initialize tuner separately (not part of effects list)
    tunerEffect_ = new TunerEffect();
    tunerEffect_->Init(sampleRate);

#if defined(PERSPECTIVE_PLATFORM_AMP)
    // Likewise the cab sim: a platform fixture on channel 2, not selectable
    cabSimEffect_ = new CabSimEffect();
    cabSimEffect_->Init(sampleRate);
    ApplyCabSettings();
#endif
    
    // Set display update callback for all effects
    for (auto* effect : effects_) {
        effect->SetDisplayUpdateCallback([this](EffectParameter* param, size_t displayIndex) {
            if (switchingEffect_) return; // Suppress during effect switching
            // During Update(): draw afterwards (UpdateCurrentEffect())
            if (inEffectUpdate_) {
                for (size_t i = 0; i < deferredRowCount_; i++) {
                    if (deferredRows_[i] == param) return;
                }
                if (deferredRowCount_ < kMaxDeferredRows) {
                    deferredRows_[deferredRowCount_++] = param;
                    return;
                }
            }
            if (mode_ != PerspectiveMode::PLAY) return;  // Settings or the tuner own the display
            if ((int)displayIndex == param->GetDisplayIndex()
                       && selectedParamIndex_ >= 0 && currentEffect_
                       && currentEffect_->GetParameter(selectedParamIndex_) == param) {
                if (paramEditMode_) {
                    this->UpdateParameterDisplayEditing(param, displayIndex + 1);
                } else {
                    this->UpdateParameterDisplayHighlighted(param, displayIndex + 1);
                }
            } else {
                this->UpdateParameterDisplay(param, displayIndex + 1); // +1 to skip effect name display
            }
        });
    }
}

void Perspective::SwitchToEffect(size_t index) {
    if (index >= effects_.size()) {
        return; // Invalid index
    }

    // Set by the caller, which clears it once the sound's values are applied
    switchingEffect_ = true;

    Effect* nextEffect = effects_[index];

    if (currentEffect_) {
        currentEffect_->OnDeselected();
    }

    nextEffect->OnSelected();
    
    // Propagate global metronome state to new effect (propagates through compound effect hierarchy)
    nextEffect->SetMetronomeEnabled(metronomeEnabled_);
    nextEffect->SetMetronomeLevel(metronomeLevel_);
    
    // Update effect to apply metronome state propagation through compound effect children
    nextEffect->Update();

    currentEffectIndex_ = index;
    currentEffect_ = nextEffect;
}

void Perspective::UpdateParameterDisplay(EffectParameter* param, size_t displayIndex) {
    if (!param) return;
    
    char valueStr[16];
    param->GetValueAsString(valueStr, sizeof(valueStr));
    hardware.SetParameterDisplay(displayIndex, param->GetName(), valueStr);
}

void Perspective::UpdateParameterDisplayHighlighted(EffectParameter* param, size_t displayIndex) {
    if (!param) return;
    
    char valueStr[16];
    param->GetValueAsString(valueStr, sizeof(valueStr));
    hardware.SetParameterDisplayHighlighted(displayIndex, param->GetName(), valueStr);
}

void Perspective::UpdateParameterDisplayEditing(EffectParameter* param, size_t displayIndex) {
    if (!param) return;
    
    char valueStr[16];
    param->GetValueAsString(valueStr, sizeof(valueStr));
    hardware.SetParameterDisplayEditing(displayIndex, param->GetName(), valueStr);
}

void Perspective::UpdateParameterRow(EffectParameter* param, size_t displayIndex) {
    if (!param) return;

    // Preserve the select/edit highlight when a macro pot or other control updates a
    // row that happens to be the parameter currently selected via the encoders.
    bool isSelected = mode_ == PerspectiveMode::PLAY && selectedParamIndex_ >= 0
        && currentEffect_ && currentEffect_->GetParameter(static_cast<size_t>(selectedParamIndex_)) == param;

    if (isSelected && paramEditMode_) {
        UpdateParameterDisplayEditing(param, displayIndex);
    } else if (isSelected) {
        UpdateParameterDisplayHighlighted(param, displayIndex);
    } else {
        UpdateParameterDisplay(param, displayIndex);
    }
}

void Perspective::UpdateStatusDisplay() {
    const char* bypassText = bypassMode_ ? "BP" : "";
    const char* volText    = volumeMode_ ? "Vol" : "";
    const char* metroText  = metronomeEnabled_ ? "Met" : "";
    hardware.SetStatusDisplay(bypassText, volText, metroText);
}

void Perspective::ShowParameterRow(EffectParameter* param) {
    if (!param || param->GetDisplayIndex() < 0) return;
    size_t row = static_cast<size_t>(param->GetDisplayIndex()) + 1;
    UpdateParameterRow(param, row);
}

void Perspective::OnParameterEdited(EffectParameter* param) {
    // The edited row is drawn after Update(), with any the effect asks for,
    // each once
    deferredRows_[0] = param;
    deferredRowCount_ = 1;
    UpdateCurrentEffect();
    NoteSoundEdited();
}

// Applies parameter changes to the current effect's DSP state. Interrupts,
// and so the audio callback, are held off while Update() runs, so the
// callback never processes a half-updated effect. This is safe because
// Update() is short: measured at 12 us or less for every effect against a
// 1 ms block, with display redraws deferred until it returns. The time is
// logged at debug level; keep Update() free of slow or blocking work.
void Perspective::UpdateCurrentEffect() {
    if (!currentEffect_) {
        deferredRowCount_ = 0;
        return;
    }
    uint32_t elapsed;
    inEffectUpdate_ = true;
    {
        ScopedIrqBlocker holdAudio;
        uint32_t start = System::GetTick();
        currentEffect_->Update();
        elapsed = System::GetTick() - start;
    }
    inEffectUpdate_ = false;

    // Rows the effect asked to redraw, drawn as the display callback would
    for (size_t i = 0; i < deferredRowCount_; i++) {
        ShowParameterRow(deferredRows_[i]);
    }
    deferredRowCount_ = 0;

    // Log each new longest Update() for this effect, with the audio callback's
    // longest run and the block period, for comparison
    if (elapsed > updateMaxTicks_) {
        updateMaxTicks_ = elapsed;
        float sampleRate = hardware.AudioSampleRate();
        unsigned long blockUs = sampleRate > 0.0f
            ? static_cast<unsigned long>(blockSize_ * 1000000.0f / sampleRate) : 0;
        logging::Debug("Timing: %s Update() %lu us; callback max %lu us; block %lu us",
                       currentEffect_->GetTypeKey(), static_cast<unsigned long>(elapsed / ticksPerUs_),
                       static_cast<unsigned long>(callbackMaxTicks_ / ticksPerUs_), blockUs);
    }
}

// The time from switchingEffect_ being set to it being cleared: the audio
// callback passes the input through dry for all of it. Deselecting the old
// effect, selecting the new one (which may claim and clear a shared buffer,
// as the reverb does), applying a preset's values and the first Update() are
// all inside it. Logged for every switch, with the block period: a switch
// shorter than a block may not reach the callback at all.
void Perspective::LogSwitchTiming(const char* what, uint32_t startTick) {
    uint32_t elapsed = System::GetTick() - startTick;
    if (!currentEffect_) return;
    float sampleRate = hardware.AudioSampleRate();
    unsigned long blockUs = sampleRate > 0.0f
        ? static_cast<unsigned long>(blockSize_ * 1000000.0f / sampleRate) : 0;
    logging::Debug("Timing: %s switch to %s %lu us dry; block %lu us", what,
                   currentEffect_->GetTypeKey(), static_cast<unsigned long>(elapsed / ticksPerUs_), blockUs);
}

void Perspective::MeasureCost(Effect* effect, EffectCost& cost) {
    // libDaisy's default block: 48 samples, 1 ms at 48 kHz
    constexpr size_t kBlock  = 48;
    constexpr int    kBlocks = 16;
    static float silence[kBlock] = {};
    static float outL[kBlock];
#if !defined(PERSPECTIVE_PLATFORM_AMP)
    static float outR[kBlock];
#endif

    // Longest block of kBlocks, after one to warm the caches. Silence leaves
    // every buffer as Init() left it, so nothing is heard later; an effect
    // that does more work on a signal (an open gate) can cost more in play,
    // which the Update() timing line's callback maximum shows.
    auto longestBlock = [&](Effect* effect) {
        uint32_t longest = 0;
        for (int b = 0; b <= kBlocks; ++b) {
            uint32_t start = System::GetTick();
#if defined(PERSPECTIVE_PLATFORM_AMP)
            effect->Process(silence, outL, kBlock);
#else
            effect->ProcessStereo(silence, silence, outL, outR, kBlock);
#endif
            uint32_t elapsed = System::GetTick() - start;
            if (b > 0 && elapsed > longest) longest = elapsed;
        }
        return longest;
    };

    static std::vector<float> saved;
    {
        effect->OnSelected();
        cost.defaultTicks = longestBlock(effect);

        // Every parameter at its maximum (an enum at its last option), then
        // back to what it was
        size_t count = effect->GetParameterCount();
        saved.assign(count, 0.0f);
        for (size_t p = 0; p < count; ++p) {
            EffectParameter* param = effect->GetParameter(p);
            saved[p] = param->GetValue();
            param->SetValue(param->GetMax());
        }
        effect->Update();
        cost.maxTicks = longestBlock(effect);
        for (size_t p = 0; p < count; ++p) {
            effect->GetParameter(p)->SetValue(saved[p]);
        }
        effect->Update();
        effect->OnDeselected();
        cost.measured = true;
    }
}

void Perspective::MeasureEffectCosts() {
    for (size_t i = 0; i < effects_.size() && i < effectCosts_.size(); ++i) {
        MeasureCost(effects_[i], effectCosts_[i]);
    }
}

void Perspective::MeasurePrimitiveCosts() {
    // Before the configuration: every pool is free and the heap unused, and
    // each is deleted, releasing its buffers, before the next
    primitiveCosts_.assign(PrimitiveCount(), EffectCost{});
    float sampleRate = hardware.AudioSampleRate();
    uint32_t startMs = System::GetNow();
    size_t measured = 0;
    for (size_t t = 0; t < primitiveCosts_.size(); t++) {
        size_t heapBefore = HeapFreeBytes();
        if (heapBefore < kHeapReserveBytes) break;
        size_t externalBefore = ExternalBytesClaimed();
        Effect* effect = CreatePrimitiveEffect(PrimitiveKey(t));
        if (!effect) continue;
        effect->Init(sampleRate);
        EffectCost& cost = primitiveCosts_[t];
        size_t heapAfter = HeapFreeBytes();
        cost.heapBytes = heapBefore > heapAfter ? static_cast<uint32_t>(heapBefore - heapAfter) : 0;
        cost.externalBytes = static_cast<uint32_t>(ExternalBytesClaimed() - externalBefore);
        MeasureCost(effect, cost);
        delete effect;
        measured++;
    }
    logging::Info("Costs: measured %u effect types in %u ms", static_cast<unsigned>(measured),
                  static_cast<unsigned>(System::GetNow() - startMs));
}

float Perspective::BlockTicks() {
    // libDaisy's default block: 48 samples, 1 ms at 48 kHz
    float sampleRate = hardware.AudioSampleRate();
    return sampleRate > 0.0f ? 48.0f / sampleRate * 1e6f * static_cast<float>(ticksPerUs_) : 0.0f;
}


void Perspective::ApplyCpuLimits() {
    // Starting thresholds (limits::kWarnPerMille, kRefusePerMille), to be
    // tuned on hardware (roadmap phase 7): only the selected chain runs, so
    // each is checked alone against a block
    float blockTicks = BlockTicks();
    if (blockTicks <= 0.0f) return;

    for (size_t i = 0; i < effects_.size() && i < effectCosts_.size();) {
        const EffectCost& cost = effectCosts_[i];
        uint32_t worst = cost.defaultTicks > cost.maxTicks ? cost.defaultTicks : cost.maxTicks;
        uint16_t perMille = limits::PerMille(worst, blockTicks);
        unsigned percent = perMille / 10;
        if (perMille >= limits::kRefusePerMille) {
            logging::Error("Chain %s: takes %u%% of a block, over %u%%; left out",
                           effects_[i]->GetTypeKey(), percent, limits::kRefusePerMille / 10u);
            delete effects_[i];
            effects_.erase(effects_.begin() + static_cast<long>(i));
            effectCosts_.erase(effectCosts_.begin() + static_cast<long>(i));
            continue;
        }
        if (perMille >= limits::kWarnPerMille) {
            logging::Warn("Chain %s: takes %u%% of a block", effects_[i]->GetTypeKey(), percent);
        }
        ++i;
    }
}

bool Perspective::BuildConfiguration(const uint8_t* record, size_t size, const char* what, bool strict) {
    config::Error error = config::Decode(record, size, configuration_);
    if (error != config::Error::None) {
        logging::Error("Configuration: the %s one does not decode (%s)", what, config::ErrorName(error));
        configuration_ = config::Configuration{};
        return false;
    }
    char why[64];
    if (strict && !ConfigurationFits(configuration_, why, sizeof(why))) {
        logging::Error("Configuration %s (%s): %s", configuration_.name, what, why);
        return false;
    }
    PopulateEffects(&effects_, hardware.AudioSampleRate(), configuration_, &effectCosts_, HeapFreeBytes);
    MeasureEffectCosts();
    ApplyCpuLimits();
    if (strict && effects_.size() != configuration_.chains.size()) {
        logging::Error("Configuration %s (%s): %u of %u chains could be built; not used", configuration_.name, what,
                       static_cast<unsigned>(effects_.size()), static_cast<unsigned>(configuration_.chains.size()));
        ClearEffects();
        return false;
    }
    return true;
}

void Perspective::ClearEffects() {
    for (Effect* effect : effects_) delete effect;  // Each releases its pooled buffers
    effects_.clear();
    effectCosts_.clear();
    costLogLine_ = 0;
}

void Perspective::CheckSounds() {
    for (size_t i = 0; i < configuration_.sounds.size(); ++i) {
        const config::Sound& sound = configuration_.sounds[i];
        SoundCheck check = CheckSound(sound, effects_);
        if (check != SoundCheck::Ok) {
            logging::Error("Sound %u (%s): %s", static_cast<unsigned>(i + 1), sound.chain,
                           check == SoundCheck::UnknownEffect ? "no such chain"
                           : check == SoundCheck::SchemaMismatch ? "saved with another schema version"
                           : "a value the chain cannot take");
        }
    }
}

void Perspective::LogEffectCosts() {
    // Logs written before the app connects are lost, so the lines wait for
    // the Debug log level, and repeat each time it is set
    if (hardware.GetLink().GetLogLevel() != link::LogLevel::Debug) {
        costLogLine_ = 0;
        return;
    }
    if (costLogLine_ > effectCosts_.size()) return;
    // One line every 20 ms, so the link's queue keeps up
    uint32_t now = System::GetNow();
    if (now - costLogLastMs_ < 20) return;
    costLogLastMs_ = now;

    if (costLogLine_ == 0) {
        size_t inUse = static_cast<size_t>(mallinfo().uordblks);
        size_t free  = HeapFreeBytes();
        size_t effectsHeap = 0;
        size_t external = 0;
        for (const auto& cost : effectCosts_) {
            effectsHeap += cost.heapBytes;
            external += cost.externalBytes;
        }
        logging::Debug("Cost: heap %u KB in use, %u KB free of %u KB; effects %u KB heap, %u KB external RAM",
                       static_cast<unsigned>(inUse / 1024), static_cast<unsigned>(free / 1024),
                       static_cast<unsigned>(kHeapRegionBytes / 1024), static_cast<unsigned>(effectsHeap / 1024),
                       static_cast<unsigned>(external / 1024));
    } else {
        size_t i = costLogLine_ - 1;
        const EffectCost& cost = effectCosts_[i];
        unsigned defaultUs = static_cast<unsigned>(cost.defaultTicks / ticksPerUs_);
        unsigned maxUs     = static_cast<unsigned>(cost.maxTicks / ticksPerUs_);
        // Percent of the 1000 us block
        logging::Debug("Cost: %s heap %u B, external %u KB; %u us (%u%%) at defaults, %u us (%u%%) at maximum",
                       effects_[i]->GetTypeKey(), static_cast<unsigned>(cost.heapBytes),
                       static_cast<unsigned>(cost.externalBytes / 1024), defaultUs, defaultUs / 10,
                       maxUs, maxUs / 10);
    }
    ++costLogLine_;
}

// Each effect gets its own maxima
void Perspective::ResetTiming() {
    updateMaxTicks_ = 0;
    callbackMaxTicks_ = 0;
}

void Perspective::ArmKnobPickup() {
    for (auto& pickup : knobPickup_) {
        pickup.Arm();
    }
}

void Perspective::ArmKnobPickupFor(const EffectParameter* param) {
    if (param->GetControlBinding() != ControlBinding::POTENTIOMETER) return;
    int index = param->GetIndex();
    if (index >= 0 && index < kPickupKnobs) knobPickup_[index].Arm();
}

void Perspective::ResetParameterSelection() {
    selectedParamIndex_ = -1;
    paramEditMode_ = false;
    if (!currentEffect_) return;
    // Auto-select the first visible parameter
    for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
        EffectParameter* param = currentEffect_->GetParameter(i);
        if (param && param->GetDisplayIndex() >= 0) {
            selectedParamIndex_ = static_cast<int>(i);
            break;
        }
    }
}

void Perspective::SelectAdjacentParameter(int direction) {
    if (!currentEffect_) return;
    size_t count = currentEffect_->GetParameterCount();
    if (count == 0) return;

    int start = selectedParamIndex_;
    int idx = start;
    for (size_t step = 0; step < count; step++) {
        idx = static_cast<int>((idx + direction + static_cast<int>(count)) % static_cast<int>(count));
        EffectParameter* param = currentEffect_->GetParameter(static_cast<size_t>(idx));
        if (param && param->GetDisplayIndex() >= 0) {
            selectedParamIndex_ = idx;
            break;
        }
    }

    RefreshParameterDisplays();
}

void Perspective::ToggleParameterEditMode() {
    if (!currentEffect_) return;
    if (selectedParamIndex_ < 0) return;
    paramEditMode_ = !paramEditMode_;
    RefreshParameterDisplays();
}

// Finds the TimeParameter (if any) in currentEffect_ whose mode toggle is
// exactly this parameter, so button presses only fire while that time
// parameter is selected.
EffectParameter* Perspective::FindTimeParameterForModeToggle(EffectParameter* toggle) const {
    if (!currentEffect_ || !toggle) return nullptr;
    for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
        EffectParameter* p = currentEffect_->GetParameter(i);
        if (p && p->GetKind() == ParameterKind::TIME) {
            TimeParameter* timeParam = static_cast<TimeParameter*>(p);
            if (timeParam->GetModeToggle() == toggle) {
                return p;
            }
        }
    }
    return nullptr;
}

void Perspective::AdjustSelectedParameter(int steps) {
    if (!currentEffect_ || selectedParamIndex_ < 0 || steps == 0) return;
    EffectParameter* param = currentEffect_->GetParameter(static_cast<size_t>(selectedParamIndex_));
    if (!param) return;

    switch (param->GetKind()) {
        case ParameterKind::VALUE: {
            static constexpr float kStepPerTick = 0.01f; // 1% of range per encoder tick
            float normalized = param->GetNormalizedValue() + (steps * kStepPerTick);
            param->SetNormalizedValue(normalized);
            break;
        }
        case ParameterKind::ENUM:
        case ParameterKind::TIME:
        case ParameterKind::INTEGER: {
            // Each kind's own Increment/Decrement already knows how to step
            // itself sensibly (Enum cycles by option, Time is BPM-aware in
            // tempo mode, Integer steps by a whole unit).
            if (steps > 0) param->Increment(steps);
            else param->Decrement(-steps);
            break;
        }
    }

    OnParameterEdited(param);
}

void Perspective::RefreshParameterDisplays() {
    if (!currentEffect_) return;
    for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
        EffectParameter* param = currentEffect_->GetParameter(i);
        if (!param || param->GetDisplayIndex() < 0) continue;
        size_t displayIndex = static_cast<size_t>(param->GetDisplayIndex()) + 1;
        if (static_cast<int>(i) == selectedParamIndex_) {
            if (paramEditMode_) {
                UpdateParameterDisplayEditing(param, displayIndex);
            } else {
                UpdateParameterDisplayHighlighted(param, displayIndex);
            }
        } else {
            UpdateParameterDisplay(param, displayIndex);
        }
    }
}

void Perspective::EnterTunerMode() {
    if (!tunerEffect_) return;
    
    mode_ = PerspectiveMode::TUNER;
    bypassMode_ = false;  // Disable bypass when entering tuner mode

    // A settings write waiting for a quiet moment goes now: the tuner mutes
    // the output, so the audio is not passed through dry for it
    if (settingsWrite_.Wanted() || (StartOnLast() && currentSound_ != static_cast<size_t>(lastSoundParam_->GetValue()))) {
        settingsWrite_.Cancel();
        if (StartOnLast()) lastSoundParam_->SetValue(static_cast<float>(currentSound_));
        trackedSound_ = currentSound_;
        WriteSettings(false);
    }

    // Init direct-poll state for exit detection
    tunerSw1ReleasedOnce_ = false;
    lastTunerDisplayTime_ = 0;  // Force immediate first update
    
    // Clear parameter text and enable full-screen tuner overlay
    hardware.ClearDisplay();
    
    // Initial tuner display
    UpdateTunerDisplay();
}

void Perspective::ExitTunerMode() {
    mode_ = PerspectiveMode::PLAY;
    hardware.HideTunerOverlay();
    ShowSound();
}

void Perspective::EnterSettingsMode() {
    mode_ = PerspectiveMode::SETTINGS;

    // Sync bypass type parameter to current runtime state before showing it
    if (settingsParameters_.size() > kSettingsParamBypassType) {
        settingsParameters_[kSettingsParamBypassType]->SetValue(
            bypassType_ == BypassType::TRUE_BYPASS ? 1.0f : 0.0f);
    }

    settingsAtEntry_.clear();
    for (EffectParameter* param : settingsParameters_) settingsAtEntry_.push_back(param->GetValue());

    calibrating_ = false;
    hardware.ClearDisplay();
    ShowSettingsTitle();
    // Show all settings parameters
    for (size_t i = 0; i < settingsParameters_.size(); i++) {
        EffectParameter* param = settingsParameters_[i];
        if (param && param->GetDisplayIndex() >= 0) {
            UpdateParameterDisplay(param, param->GetDisplayIndex() + 1);
        }
    }
}

void Perspective::ExitSettingsMode() {
    calibrating_ = false;  // A sweep not ended keeps the previous calibration
    // Starting on the last sound: from the one playing now
    if (StartOnLast()) lastSoundParam_->SetValue(static_cast<float>(currentSound_));
    ApplySettings();
    if (SaveSettings()) {
        settingsChanged_ = true;  // Tell a subscribed app
        settingsWrite_.Cancel();  // Written now, with anything the app set
    }
    trackedSound_ = currentSound_;
    mode_ = PerspectiveMode::PLAY;
    ShowSound();
}

bool Perspective::StartOnLast() const {
    return startOnParam_ && lastSoundParam_ && startOnParam_->GetValue() >= 0.5f;
}

void Perspective::ShowSettingsTitle(const char* note) {
    char text[24];
    if (note) {
        std::snprintf(text, sizeof(text), "%s", note);
    } else {
        std::snprintf(text, sizeof(text), "Exp %d-%d%%",
                      static_cast<int>(expHeelParam_->GetValue() * 100.0f + 0.5f),
                      static_cast<int>(expToeParam_->GetValue() * 100.0f + 0.5f));
    }
    hardware.SetParameterDisplay(0, "Settings", text);
}

void Perspective::ToggleCalibration() {
    if (!calibrating_) {
        calibrating_ = true;
        expSweep_.Reset();
        lastCalibrationDisplayMs_ = 0;
        hardware.SetParameterDisplay(0, "Sweep pedal", "");
        return;
    }
    calibrating_ = false;
    float heel = 0.0f;
    float toe = 1.0f;
    if (!expSweep_.Result(heel, toe)) {
        logging::Warn("Settings: expression sweep %.2f-%.2f too short; calibration kept",
                      static_cast<double>(expSweep_.Low()), static_cast<double>(expSweep_.High()));
        ShowSettingsTitle("Sweep too short");
        return;
    }
    expHeelParam_->SetValue(heel);
    expToeParam_->SetValue(toe);
    ApplyExpressionCalibration();
    logging::Info("Settings: expression pedal %.2f-%.2f", static_cast<double>(heel), static_cast<double>(toe));
    ShowSettingsTitle();
}

void Perspective::ServiceCalibration() {
    if (!calibrating_ || mode_ != PerspectiveMode::SETTINGS) return;
    Knob* exp = hardware.GetKnob(KNOB_EXP_IDX);
    if (!exp) return;
    expSweep_.Add(exp->RawValue());  // Smoothed, before calibration
    uint32_t now = System::GetNow();
    if (now - lastCalibrationDisplayMs_ < 100) return;
    lastCalibrationDisplayMs_ = now;
    char text[16];
    std::snprintf(text, sizeof(text), "%d-%d%%", static_cast<int>(expSweep_.Low() * 100.0f + 0.5f),
                  static_cast<int>(expSweep_.High() * 100.0f + 0.5f));
    hardware.SetParameterDisplay(0, "Sweep pedal", text);
}

void Perspective::ApplyExpressionCalibration() {
    float heel = expHeelParam_->GetValue();
    float toe = expToeParam_->GetValue();
    if (!settings::ExpRangeUsable(heel, toe)) {
        heel = settings::kDefaultExpHeel;
        toe = settings::kDefaultExpToe;
    }
    Knob* exp = hardware.GetKnob(KNOB_EXP_IDX);
    if (!exp) return;
    exp->SetOffset(heel);
    exp->SetScale(1.0f / (toe - heel));
}

void Perspective::ServiceSettingsWrite() {
    uint32_t now = System::GetNow();
    float peak = audioPeak_;
    audioPeak_ = 0.0f;
    settingsWrite_.Listen(now, peak);
    if (mode_ != PerspectiveMode::PLAY) return;  // The menu writes on leaving; the tuner on entering
    // Starting on the last sound: write it once the pedal stays on another
    if (StartOnLast() && currentSound_ != static_cast<size_t>(lastSoundParam_->GetValue()) &&
        trackedSound_ != currentSound_) {
        trackedSound_ = currentSound_;
        settingsWrite_.Want(now + kLastSoundDelayMs);
    }
    if (!settingsWrite_.Ready(now)) return;
    if (StartOnLast()) lastSoundParam_->SetValue(static_cast<float>(currentSound_));
    WriteSettings(true);
}

void Perspective::ApplySettings() {
    // Tuning reference
    if (settingsParameters_.size() > kSettingsParamTuningReference) {
        float ref = settingsParameters_[kSettingsParamTuningReference]->GetValue();
        if (tunerEffect_ && tunerEffect_->GetParameterCount() > 0) {
            tunerEffect_->GetParameter(0)->SetValue(ref);
            tunerEffect_->Update();
        }
    }
    // Metronome level
    if (settingsParameters_.size() > kSettingsParamMetronomeLevel) {
        metronomeLevel_ = settingsParameters_[kSettingsParamMetronomeLevel]->GetValue();
        if (currentEffect_) {
            currentEffect_->SetMetronomeLevel(metronomeLevel_);
        }
    }
    // Metronome mode
    if (settingsParameters_.size() > kSettingsParamMetronomeMode) {
        auto* modeParam = static_cast<EnumParameter*>(settingsParameters_[kSettingsParamMetronomeMode]);
        metronomeMode_ = modeParam->GetSelectedIndex();
    }
    // Bypass type
    if (settingsParameters_.size() > kSettingsParamBypassType) {
        auto* bypassParam = static_cast<EnumParameter*>(settingsParameters_[kSettingsParamBypassType]);
        int val = bypassParam->GetSelectedIndex();
        bypassType_ = (val == 1) ? BypassType::TRUE_BYPASS : BypassType::PASSTHROUGH;
        // Re-apply relay state with new bypass type
        if (bypassMode_ && bypassType_ == BypassType::TRUE_BYPASS) {
            hardware.SetTrueBypass(true);
        } else {
            hardware.SetTrueBypass(false);
        }
    }
#if defined(PERSPECTIVE_PLATFORM_AMP)
    ApplyCabSettings();
#endif
    ApplyExpressionCalibration();
}

void Perspective::LoadSettings() {
    static_assert(kSettingsStoreOffset >= 0x780000, "inside the reserved area");
    static_assert(kSettingsStoreOffset + storage::SlotStore::RegionSize(1, 1) == kConfigStoreOffset,
                  "just below the configuration");
    static uint8_t record[storage::SlotStore::kMaxPayload];  // A sector: not on the stack
    size_t len = 0;
    storage::SlotStore::Status status = settingsStore_.Load(0, record, len);
    if (status == storage::SlotStore::Status::Present) {
        if (settings::Apply(record, len, settingsParameters_)) {
            logging::Info("Settings: loaded");
        } else {
            logging::Warn("Settings: the stored record is not one this firmware reads; using the defaults");
        }
    }
    ApplySettings();  // The defaults if none are stored, as before
}

bool Perspective::SaveSettings() {
    bool changed = settingsAtEntry_.size() != settingsParameters_.size();
    for (size_t i = 0; !changed && i < settingsParameters_.size(); i++) {
        changed = settingsParameters_[i]->GetValue() != settingsAtEntry_[i];
    }
    if (!changed) return false;
    WriteSettings(true);
    return true;
}

bool Perspective::WriteSettings(bool dry) {
    static uint8_t record[storage::SlotStore::kMaxPayload];  // A sector: not on the stack
    size_t len = settings::Encode(settingsParameters_, record, sizeof(record));
    // As a sound save: the effect passes audio through dry during the write
    if (dry) switchingEffect_ = true;
    bool saved = len > 0 && settingsStore_.Save(0, record, len);
    if (dry) switchingEffect_ = false;
    if (saved) {
        logging::Info("Settings: saved");
    } else {
        logging::Error("Settings: saving failed; they apply until the pedal restarts");
    }
    return saved;
}

#if defined(PERSPECTIVE_PLATFORM_AMP)
// Push the cab settings into the channel-2 cab sim. Called at startup and on
// leaving settings mode.
void Perspective::ApplyCabSettings() {
    if (!cabSimEffect_ || cabSimEffect_->GetParameterCount() < 5) return;
    if (settingsParameters_.size() <= static_cast<size_t>(kSettingsParamCabLevel)) return;

    // CabSimEffect params: [0]=Low Cut, [1]=Reso, [2]=Presence, [3]=Rolloff, [4]=Level
    cabSimEffect_->GetParameter(3)->SetValue(settingsParameters_[kSettingsParamCabRolloff]->GetValue());
    cabSimEffect_->GetParameter(2)->SetValue(settingsParameters_[kSettingsParamCabPresence]->GetValue());
    cabSimEffect_->GetParameter(4)->SetValue(settingsParameters_[kSettingsParamCabLevel]->GetValue());
    // The cab sim always runs on channel 2: hold the audio callback off while
    // it updates, as UpdateCurrentEffect() does
    ScopedIrqBlocker holdAudio;
    cabSimEffect_->Update();
}
#endif

// ---------------------------------------------------------------------------
// Sounds (docs/design/sounds.md)

namespace {

// Room for the longest sound list, in external RAM: it is only a staging
// buffer for flash. Loading needs room for the whole slot (LoadSounds()
// checks), which is more than the longest list.
uint8_t DSY_SDRAM_BSS g_soundListBuffer[8 * storage::Flash::kSectorSize];

// The configuration record: the stored one the effects were built from
// (their chain entries point into it), what GET_CONFIGURATION reads, and
// what PUT_CONFIGURATION is sending
constexpr size_t kMaxConfigBytes = 0xFFFF;
uint8_t DSY_SDRAM_BSS g_configReadBuffer[kMaxConfigBytes];
uint8_t DSY_SDRAM_BSS g_configUploadBuffer[kMaxConfigBytes];
link::PagedUpload g_configUpload(g_configUploadBuffer, kMaxConfigBytes);

// The list as GET_SOUNDS reads it, encoded once per list version, and the
// list PUT_SOUNDS is sending
uint8_t DSY_SDRAM_BSS g_soundReadBuffer[config::kMaxSoundListBytes + 256];
uint8_t DSY_SDRAM_BSS g_soundUploadBuffer[config::kMaxSoundListBytes + 256];
link::PagedUpload g_soundUpload(g_soundUploadBuffer, config::kMaxSoundListBytes);

} // namespace

void Perspective::LoadSounds() {
    static_assert(sizeof(g_soundListBuffer) >= config::kMaxSoundListBytes, "room for the list");
    static_assert(sizeof(g_soundListBuffer) >= storage::SlotStore::PayloadFor(kSoundStoreSectors),
                  "room to load the slot");
    size_t len = 0;
    storage::SlotStore::Status status = soundStore_.Load(0, g_soundListBuffer, len);
    if (status == storage::SlotStore::Status::Present) {
        config::Error error = config::DecodeSoundList(g_soundListBuffer, len, sounds_);
        if (error == config::Error::None && !sounds_.empty()) {
            unsigned invalid = 0;
            for (const config::Sound& sound : sounds_) invalid += SoundIsPlayable(sound, effects_) ? 0 : 1;
            logging::Info("Sounds: %u loaded", static_cast<unsigned>(sounds_.size()));
            if (invalid > 0) logging::Warn("Sounds: %u cannot be played with this configuration", invalid);
            return;
        }
        logging::Error("Sounds: the stored list does not decode (%s); making one again",
                       config::ErrorName(error));
    }

    // None stored: the configuration's sounds, at most a list's worth
    sounds_ = configuration_.sounds;
    if (sounds_.size() > config::kMaxSounds) sounds_.resize(config::kMaxSounds);
    if (sounds_.empty() && !effects_.empty()) {
        config::Sound sound;
        std::strncpy(sound.chain, effects_[0]->GetTypeKey(), config::kKeyLen - 1);
        sounds_.push_back(sound);
    }
    logging::Info("Sounds: made %u from the configuration", static_cast<unsigned>(sounds_.size()));
    SaveSoundsToFlash();
}

bool Perspective::SaveSoundsToFlash() {
    size_t len = config::EncodeSoundList(sounds_, g_soundListBuffer, sizeof(g_soundListBuffer));
    bool ok = len > 0 && soundStore_.Save(0, g_soundListBuffer, len);
    if (ok) {
        logging::Info("Sounds: saved (%u bytes)", static_cast<unsigned>(len));
    } else {
        logging::Error("Sounds: saving the list failed");
    }
    return ok;
}

void Perspective::SelectSound(size_t index) {
    if (sounds_.empty()) return;
    if (index >= sounds_.size()) index = 0;

    // The tempo carries over: note the one playing now
    if (currentEffect_) {
        if (EffectParameter* tempo = currentEffect_->GetTempoParameter()) lastTempoBpm_ = tempo->GetValue();
    }

    currentSound_ = index;
    soundEdited_ = false;
    const config::Sound& sound = sounds_[index];
    int chain = FindChainForSound(sound, effects_);
    if (!SoundIsPlayable(sound, effects_)) {
        // No current effect: the audio passes through and the controls do nothing
        switchingEffect_ = true;
        if (currentEffect_) currentEffect_->OnDeselected();
        currentEffect_ = nullptr;
        switchingEffect_ = false;
        ResetParameterSelection();
        ShowSound();
        return;
    }

    const uint32_t switchStart = System::GetTick();
    Effect* next = effects_[chain];
    bool newChain = next != currentEffect_;
    if (newChain) {
        // Audio passes through dry until the values are applied
        switchingEffect_ = true;
        SwitchToEffect(static_cast<size_t>(chain));
    }
    // Same chain: it keeps playing, so its tails carry over. Values are only
    // read by Update(), which UpdateCurrentEffect() runs with audio held off.
    ApplySound(sound, next);
    if (!(sound.flags & config::kSoundUseTempo) && lastTempoBpm_ > 0.0f && next->HasTempoMode()) {
        // As tap tempo sets it: a chain's tempo control, or its children's
        next->SetTempo(lastTempoBpm_ / 60.0f);
    }
    if (newChain) {
        next->Update();
        switchingEffect_ = false;
        LogSwitchTiming("sound", switchStart);
    } else {
        UpdateCurrentEffect();
    }

    ResetTiming();
    ArmKnobPickup();
    ResetParameterSelection();
    if (volumeMode_ && currentEffect_->UsesExpressionPedal()) {
        ExitVolumeMode();
    }
    ShowSound();
}

void Perspective::ShowSound() {
    if (mode_ != PerspectiveMode::PLAY) return;
    hardware.ClearDisplay();
    ShowSoundTitle();
    if (currentEffect_) {
        RefreshParameterDisplays();
    } else {
        hardware.SetParameterDisplay(1, "?? Invalid ??", "");
    }
    if (soundMenuOpen_) ShowSoundMenuRow();
    UpdateStatusDisplay();
}

void Perspective::ShowSoundTitle() {
    if (sounds_.empty()) return;
    char title[32];
    snprintf(title, sizeof(title), "%u/%u %s%s", static_cast<unsigned>(currentSound_ + 1),
             static_cast<unsigned>(sounds_.size()), SoundDisplayName(sounds_[currentSound_], effects_),
             soundEdited_ ? "*" : "");
    hardware.SetParameterDisplay(0, title, "");
}

void Perspective::NoteSoundEdited() {
    if (!currentEffect_ || currentSound_ >= sounds_.size()) return;
    const config::Sound& sound = sounds_[currentSound_];
    // The tempo carries over, so it is not an edit unless the sound uses its own
    const EffectParameter* ignore =
        (sound.flags & config::kSoundUseTempo) ? nullptr : currentEffect_->GetTempoParameter();
    bool edited = SoundDiffers(sound, currentEffect_, ignore);
    if (edited != soundEdited_) {
        soundEdited_ = edited;
        ShowSoundTitle();
    }
}

void Perspective::OpenSoundMenu() {
    paramEditMode_ = false;
    soundMenuOpen_ = true;
    soundMenuItem_ = 0;
    soundMenuStep_ = SoundMenuStep::CHOOSE;
    soundMenuNote_ = nullptr;
    ShowSound();
}

void Perspective::CloseSoundMenu(bool cancel) {
    if (cancel && soundMenuStep_ == SoundMenuStep::MOVING && soundMoveFrom_ < sounds_.size()) {
        config::Sound moved = sounds_[currentSound_];
        sounds_.erase(sounds_.begin() + static_cast<long>(currentSound_));
        sounds_.insert(sounds_.begin() + static_cast<long>(soundMoveFrom_), moved);
        currentSound_ = soundMoveFrom_;
        NoteSoundListChanged();
    }
    soundMenuOpen_ = false;
    soundMenuStep_ = SoundMenuStep::CHOOSE;
    ShowSound();
}

void Perspective::TurnSoundMenu(int steps) {
    if (steps == 0) return;
    soundMenuNote_ = nullptr;
    switch (soundMenuStep_) {
        case SoundMenuStep::CHOOSE: {
            int count = static_cast<int>(SoundMenuItem::COUNT);
            soundMenuItem_ = ((soundMenuItem_ + steps) % count + count) % count;
            break;
        }
        case SoundMenuStep::PICK_CHAIN: {
            int count = static_cast<int>(effects_.size());
            if (count == 0) break;
            soundMenuChain_ = static_cast<size_t>(((static_cast<int>(soundMenuChain_) + steps) % count + count) % count);
            break;
        }
        case SoundMenuStep::MOVING: {
            // Moves the sound up or down the list, shown live
            int to = static_cast<int>(currentSound_) + (steps > 0 ? 1 : -1);
            if (to < 0 || to >= static_cast<int>(sounds_.size())) break;
            std::swap(sounds_[currentSound_], sounds_[static_cast<size_t>(to)]);
            NoteSoundListChanged();
            currentSound_ = static_cast<size_t>(to);
            ShowSoundTitle();
            break;
        }
        case SoundMenuStep::CONFIRM_DELETE:
            soundMenuStep_ = SoundMenuStep::CHOOSE;  // Turning away cancels
            break;
    }
    ShowSoundMenuRow();
}

void Perspective::PushSoundMenu() {
    switch (soundMenuStep_) {
        case SoundMenuStep::CHOOSE:
            break;
        case SoundMenuStep::PICK_CHAIN: {
            // A new sound on the chosen chain, at its defaults, after this one
            if (soundMenuChain_ >= effects_.size()) return;
            config::Sound sound;
            std::strncpy(sound.chain, effects_[soundMenuChain_]->GetTypeKey(), config::kKeyLen - 1);
            sound.schemaVersion = effects_[soundMenuChain_]->GetSchemaVersion();
            sounds_.insert(sounds_.begin() + static_cast<long>(currentSound_ + 1), sound);
            pendingSoundSave_ = true;
            NoteSoundListChanged();
            soundMenuOpen_ = false;
            soundMenuStep_ = SoundMenuStep::CHOOSE;
            SelectSound(currentSound_ + 1);
            return;
        }
        case SoundMenuStep::MOVING:
            pendingSoundSave_ = soundMoveFrom_ != currentSound_;
            NoteSoundListChanged();
            CloseSoundMenu(false);
            return;
        case SoundMenuStep::CONFIRM_DELETE: {
            sounds_.erase(sounds_.begin() + static_cast<long>(currentSound_));
            pendingSoundSave_ = true;
            NoteSoundListChanged();
            soundMenuOpen_ = false;
            soundMenuStep_ = SoundMenuStep::CHOOSE;
            SelectSound(currentSound_ < sounds_.size() ? currentSound_ : sounds_.size() - 1);
            return;
        }
    }

    bool full = sounds_.size() >= config::kMaxSounds;
    switch (static_cast<SoundMenuItem>(soundMenuItem_)) {
        case SoundMenuItem::SAVE:
            if (!currentEffect_) {
                soundMenuNote_ = "Invalid";
                break;
            }
            CaptureSound(currentEffect_, sounds_[currentSound_]);
            soundEdited_ = false;
            pendingSoundSave_ = true;
            NoteSoundListChanged();
            CloseSoundMenu(false);
            return;
        case SoundMenuItem::SAVE_AS_NEW: {
            if (!currentEffect_ || full) {
                soundMenuNote_ = full ? "List full" : "Invalid";
                break;
            }
            // A copy after this one with the current values; this one keeps its saved values
            config::Sound copy = sounds_[currentSound_];
            CaptureSound(currentEffect_, copy);
            NameForCopy(SoundDisplayName(sounds_[currentSound_], effects_), sounds_, copy.name, sizeof(copy.name));
            sounds_.insert(sounds_.begin() + static_cast<long>(currentSound_ + 1), copy);
            currentSound_++;
            soundEdited_ = false;
            pendingSoundSave_ = true;
            NoteSoundListChanged();
            CloseSoundMenu(false);
            return;
        }
        case SoundMenuItem::NEW_SOUND:
            if (full || effects_.empty()) {
                soundMenuNote_ = "List full";
                break;
            }
            soundMenuStep_ = SoundMenuStep::PICK_CHAIN;
            soundMenuChain_ = currentEffect_ ? currentEffectIndex_ : 0;
            break;
        case SoundMenuItem::MOVE:
            soundMenuStep_ = SoundMenuStep::MOVING;
            soundMoveFrom_ = currentSound_;
            break;
        case SoundMenuItem::REVERT:
            soundMenuOpen_ = false;
            SelectSound(currentSound_);
            return;
        case SoundMenuItem::DELETE:
            if (sounds_.size() <= 1) {
                soundMenuNote_ = "Last sound";
                break;
            }
            soundMenuStep_ = SoundMenuStep::CONFIRM_DELETE;
            break;
        case SoundMenuItem::COUNT:
            break;
    }
    ShowSoundMenuRow();
}

void Perspective::ShowSoundMenuRow() {
    static const char* const kItems[] = {"Save", "Save as new", "New sound", "Move", "Revert", "Delete"};
    static_assert(sizeof(kItems) / sizeof(kItems[0]) == static_cast<size_t>(SoundMenuItem::COUNT),
                  "a name for each item");
    char value[24];
    const char* label = "Sound:";
    switch (soundMenuStep_) {
        case SoundMenuStep::CHOOSE:
            snprintf(value, sizeof(value), "%s", soundMenuNote_ ? soundMenuNote_ : kItems[soundMenuItem_]);
            break;
        case SoundMenuStep::PICK_CHAIN:
            label = "New:";
            snprintf(value, sizeof(value), "%s",
                     soundMenuChain_ < effects_.size() ? effects_[soundMenuChain_]->GetName() : "");
            break;
        case SoundMenuStep::MOVING:
            label = "Move:";
            snprintf(value, sizeof(value), "%u/%u", static_cast<unsigned>(currentSound_ + 1),
                     static_cast<unsigned>(sounds_.size()));
            break;
        case SoundMenuStep::CONFIRM_DELETE:
            label = "Delete?";
            snprintf(value, sizeof(value), "Push again");
            break;
    }
    hardware.SetParameterDisplay(8, label, value);
}

void Perspective::UpdateTunerDisplay() {
    if (!tunerEffect_ || mode_ != PerspectiveMode::TUNER) return;

    hardware.ShowTunerOverlay(
        tunerEffect_->GetNoteName(),
        tunerEffect_->GetNoteOctave(),
        tunerEffect_->GetCentsOffset(),
        tunerEffect_->GetDetectedFrequency(),
        tunerEffect_->GetTuningReference(),
        tunerEffect_->IsSignalDetected()
    );
}

// ---------------------------------------------------------------------------
// Sounds in the control app (protocol version 6)

void Perspective::HandleGetSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetSounds);
    if (len != 2) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (soundReadVersion_ != soundListVersion_) {
        soundReadSize_ = config::EncodeSoundList(sounds_, g_soundReadBuffer, sizeof(g_soundReadBuffer));
        soundReadVersion_ = soundListVersion_;
    }
    static uint8_t reply[link::kMaxPayload];
    size_t n = WriteSoundsPage(g_soundReadBuffer, soundReadSize_, soundListVersion_, ReadU16(payload),
                               reply, sizeof(reply));
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Sounds, seq, reply, n);
}

void Perspective::HandlePutSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::PutSounds);
    if (len < 5) {
        g_soundUpload.Reset();
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link::PagedUpload::Result result = g_soundUpload.Accept(ReadU16(payload), ReadU16(payload + 2), payload + 4, len - 4);
    if (result == link::PagedUpload::Result::Bad) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (result == link::PagedUpload::Result::More) {
        link.Send(link::MessageType::Ack, seq, nullptr, 0);
        return;
    }

    // The last page: check the whole list, store it, then use it
    static std::vector<config::Sound> incoming;
    config::Error error = config::DecodeSoundList(g_soundUpload.Data(), g_soundUpload.Size(), incoming);
    g_soundUpload.Reset();
    if (error != config::Error::None || FindUnfitSound(incoming, effects_) >= 0) {
        logging::Warn("Sounds: upload refused (%s)",
                      error != config::Error::None ? config::ErrorName(error) : "a sound does not fit its chain");
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    std::swap(sounds_, incoming);
    switchingEffect_ = true;
    bool saved = SaveSoundsToFlash();
    switchingEffect_ = false;
    if (!saved) {
        std::swap(sounds_, incoming);  // Back to the list that is stored
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    pendingSoundSave_ = false;  // Anything the menu had queued is replaced
    NoteSoundListChanged();
    SelectSound(currentSound_ < sounds_.size() ? currentSound_ : sounds_.size() - 1);
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

void Perspective::HandleSaveSound(link::Link& link, uint8_t seq, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::SaveSound);
    if (len != 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_ || !currentEffect_ || currentSound_ >= sounds_.size()) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    // As the menu's Save, but written before replying
    static config::Sound previous;
    previous = sounds_[currentSound_];
    CaptureSound(currentEffect_, sounds_[currentSound_]);
    switchingEffect_ = true;
    bool saved = SaveSoundsToFlash();
    switchingEffect_ = false;
    if (!saved) {
        sounds_[currentSound_] = previous;
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    NoteSoundListChanged();
    if (soundEdited_) {
        soundEdited_ = false;
        if (mode_ == PerspectiveMode::PLAY) ShowSoundTitle();
    }
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

// ---------------------------------------------------------------------------
// The configuration in the control app (protocol version 7)

void Perspective::HandleGetConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetConfiguration);
    if (len != 2) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    // The running configuration with the pedal's sounds, encoded once for
    // each version of the sound list. A sound on a chain not in the
    // configuration cannot be part of one, so it is left out.
    if (configReadSize_ == 0 || configReadVersion_ != soundListVersion_) {
        static config::Configuration copy;
        copy = configuration_;
        copy.sounds.clear();
        for (const config::Sound& sound : sounds_) {
            if (configuration_.FindChain(sound.chain) >= 0) copy.sounds.push_back(sound);
        }
        configReadSize_ = config::Encode(copy, g_configReadBuffer, sizeof(g_configReadBuffer));
        configReadVersion_ = soundListVersion_;
        if (copy.sounds.size() != sounds_.size()) {
            logging::Warn("Configuration: %u sounds on chains it does not have are left out",
                          static_cast<unsigned>(sounds_.size() - copy.sounds.size()));
        }
    }
    if (configReadSize_ == 0) {
        link.SendError(link::ErrorCode::NotSupported, type, seq);  // Too large to encode
        return;
    }
    static uint8_t reply[link::kMaxPayload];
    const uint8_t header[] = {static_cast<uint8_t>(configSource_)};
    size_t n = link::WritePage(header, sizeof(header), g_configReadBuffer, configReadSize_, ReadU16(payload),
                               reply, sizeof(reply));
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Configuration, seq, reply, n);
}

void Perspective::HandlePutConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::PutConfiguration);
    if (len < 5) {
        g_configUpload.Reset();
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link::PagedUpload::Result result = g_configUpload.Accept(ReadU16(payload), ReadU16(payload + 2), payload + 4, len - 4);
    if (result == link::PagedUpload::Result::Bad) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (result == link::PagedUpload::Result::More) {
        link.Send(link::MessageType::Ack, seq, nullptr, 0);
        return;
    }

    // The last page: check what can be checked without building it
    static config::Configuration incoming;
    const uint8_t* record = g_configUpload.Data();
    size_t size = g_configUpload.Size();
    g_configUpload.Reset();
    config::Error error = config::Decode(record, size, incoming);
    char why[64];
    if (error != config::Error::None) {
        logging::Warn("Configuration: upload refused, the record does not decode (%s)", config::ErrorName(error));
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (!ConfigurationFits(incoming, why, sizeof(why))) {
        logging::Warn("Configuration %s: upload refused, %s", incoming.name, why);
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (mode_ != PerspectiveMode::PLAY || soundMenuOpen_ || restartPending_) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }

    // Stored in the copy not in use, so the running one stays until the
    // restart, and is the one to fall back to if this cannot be built
    switchingEffect_ = true;
    if (!configStore_.Save(0, record, size)) {
        switchingEffect_ = false;
        logging::Error("Configuration %s: storing it failed", incoming.name);
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    // Its sounds, if it has any, replace the pedal's
    if (!incoming.sounds.empty()) {
        size_t n = config::EncodeSoundList(incoming.sounds, g_soundListBuffer, sizeof(g_soundListBuffer));
        if (n == 0 || !soundStore_.Save(0, g_soundListBuffer, n)) {
            logging::Error("Configuration %s: storing its sounds failed; the previous sounds stay", incoming.name);
        }
    }
    pendingSoundSave_ = false;  // Whatever the menu had queued is replaced
    logging::Info("Configuration %s: stored (%u bytes, %u chains, %u sounds); restarting", incoming.name,
                  static_cast<unsigned>(size), static_cast<unsigned>(incoming.chains.size()),
                  static_cast<unsigned>(incoming.sounds.size()));
    // Audio stays dry until the restart
    restartPending_ = true;
    restartRequestedMs_ = System::GetNow();
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

// ---------------------------------------------------------------------------
// Limits and costs for the control app (protocol version 8)

void Perspective::HandleGetLimits(link::Link& link, uint8_t seq, size_t len) {
    if (len != 0) {
        link.SendError(link::ErrorCode::BadPayload, static_cast<uint8_t>(link::MessageType::GetLimits), seq);
        return;
    }
    limits::Limits l;
    float sampleRate = hardware.AudioSampleRate();
    l.blockUs = sampleRate > 0.0f ? static_cast<uint16_t>(48.0f / sampleRate * 1e6f + 0.5f) : 0;
    l.heapFree = static_cast<uint32_t>(HeapFreeBytes());
    l.heapReserve = static_cast<uint32_t>(kHeapReserveBytes);
    l.maxChains = static_cast<uint8_t>(config::kMaxChains);
    l.maxSounds = static_cast<uint8_t>(config::kMaxSounds);
    l.maxValues = static_cast<uint8_t>(config::kMaxValues);
    l.maxNodes = static_cast<uint8_t>(chain::kMaxNodes);
    l.maxMappings = static_cast<uint8_t>(chain::kMaxMappings);
    l.maxConfigBytes = static_cast<uint16_t>(configStore_.MaxPayload());
    uint8_t reply[32];
    link.Send(link::MessageType::Limits, seq, reply, limits::WriteLimits(l, reply, sizeof(reply)));
}

// ---------------------------------------------------------------------------
// Settings in the control app (protocol version 11)

void Perspective::SendSettings(link::Link& link, uint8_t seq) {
    static uint8_t reply[link::kMaxPayload];
    size_t n = describe::WriteSettings(settingsParameters_, 0, reply, sizeof(reply));
    if (n > 0) link.Send(link::MessageType::Settings, seq, reply, n);
}

void Perspective::HandleGetSettings(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetSettings);
    static uint8_t reply[link::kMaxPayload];
    size_t n = len == 1 ? describe::WriteSettings(settingsParameters_, payload[0], reply, sizeof(reply)) : 0;
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Settings, seq, reply, n);
}

void Perspective::HandleSetSetting(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::SetSetting);
    if (len != 5) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    EffectParameter* param = settings::Find(settingsParameters_, payload[0]);
    float value;
    std::memcpy(&value, payload + 1, sizeof(value));
    if (!param || param->IsInternal() || !std::isfinite(value)) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    // Not while the menu shows the settings, in the tuner or before a restart
    if (mode_ != PerspectiveMode::PLAY || restartPending_) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    if (param->GetKind() == ParameterKind::ENUM || param->GetKind() == ParameterKind::INTEGER) {
        value = std::round(value);
    }
    if (value < param->GetMin()) value = param->GetMin();
    if (value > param->GetMax()) value = param->GetMax();
    // Heel and toe must leave a usable sweep between them
    if (param == expHeelParam_ || param == expToeParam_) {
        float heel = param == expHeelParam_ ? value : expHeelParam_->GetValue();
        float toe = param == expToeParam_ ? value : expToeParam_->GetValue();
        if (!settings::ExpRangeUsable(heel, toe)) {
            link.SendError(link::ErrorCode::BadPayload, type, seq);
            return;
        }
    }
    param->SetValue(value);
    ApplySettings();
    // Written once the app has stopped changing settings, at a quiet moment
    settingsWrite_.Want(System::GetNow() + kAppSettingsDelayMs);
    settingsChanged_ = false;  // The reply tells the app
    SendSettings(link, seq);
}

void Perspective::HandleGetCosts(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetCosts);
    if (len != 2 || payload[0] > static_cast<uint8_t>(limits::Table::Chains)) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    limits::Table table = static_cast<limits::Table>(payload[0]);
    float blockTicks = BlockTicks();
    auto toEntry = [&](const EffectCost& cost, limits::CostEntry& e) {
        e.heapBytes = cost.heapBytes;
        e.externalBytes = cost.externalBytes;
        if (cost.measured) {
            e.defaultPerMille = limits::PerMille(cost.defaultTicks, blockTicks);
            e.maxPerMille = limits::PerMille(cost.maxTicks, blockTicks);
        }
    };
    static limits::CostEntry entries[config::kMaxChains > 32 ? config::kMaxChains : 32];
    size_t total = 0;
    if (table == limits::Table::EffectTypes) {
        total = primitiveCosts_.size() < 32 ? primitiveCosts_.size() : 32;
        for (size_t t = 0; t < total; t++) {
            limits::CostEntry& e = entries[t];
            e = limits::CostEntry{};
            e.key = PrimitiveKey(t);
            size_t limit = PrimitiveInstanceLimit(e.key);
            e.limit = limit < limits::kNoLimit ? static_cast<uint8_t>(limit) : limits::kNoLimit;
            e.used = t < primitiveUses_.size() ? primitiveUses_[t] : 0;
            toEntry(primitiveCosts_[t], e);
        }
    } else {
        total = effectCosts_.size() < config::kMaxChains ? effectCosts_.size() : config::kMaxChains;
        for (size_t i = 0; i < total; i++) {
            entries[i] = limits::CostEntry{};
            toEntry(effectCosts_[i], entries[i]);
        }
    }
    static uint8_t reply[link::kMaxPayload];
    size_t n = limits::WriteCostsPage(table, entries, total, payload[1], reply, sizeof(reply));
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Costs, seq, reply, n);
}
