// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "perspective.h"
#include "effects/effect.h"
#include "parameters/effectparameter.h"
#include "parameters/valueparameter.h"
#include "parameters/enumparameter.h"
#include "parameters/timeparameter.h"
#include "effects/effectfactory.h"
#include "effects/defaultconfiguration.h"
#include "effects/tempoeffect.h"
#include "core/link/log.h"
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

    LoadPresetsFromFlash();

    // Effect messages from the control app, handled in Exec() via ServiceLink()
    hardware.GetLink().SetMessageHandler(this);

    // Initialize perspective-specific UI elements
    RegisterEventListeners();

    hardware.StartAudio(AudioCallback);
}

void Perspective::Exec() {
    while(true) {
        if (mode_ == PerspectiveMode::TUNER) {
            // In tuner mode skip control/event processing - only sw1 raw poll needed for exit.
            perspective::Switch* sw1 = hardware.GetSwitch(0);
            if (sw1) {
                bool pressed = sw1->RawState();
                if (!tunerSw1ReleasedOnce_) {
                    if (!pressed) tunerSw1ReleasedOnce_ = true;
                } else if (pressed) {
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

        // Service deferred preset saves outside the audio ISR, one slot per
        // pass. switchingEffect_ passes audio through dry during the write.
        if (pendingPresetSaves_ != 0) {
            size_t slot = 0;
            while (!(pendingPresetSaves_ & (1u << slot))) slot++;
            pendingPresetSaves_ &= ~(1u << slot);
            switchingEffect_ = true;
            SaveSlotToFlash(slot);
            switchingEffect_ = false;
        }

        if (volumeMode_) {
            UpdateVolumeLevel();
        }

        // Control link: runs in every mode, including the tuner.
        LogEffectCosts();
        ServiceAppSync();
        hardware.ServiceLink();
    }
}     
// ---------------------------------------------------------------------------
// Control app messages (docs/protocol.md). Runs in the foreground from
// ServiceLink(), like the UI, so it can read effects and parameters directly.

namespace {

uint16_t ReadU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint8_t ModeCode(PerspectiveMode mode) {
    switch (mode) {
        case PerspectiveMode::EFFECT:   return 0;
        case PerspectiveMode::PRESET:   return 1;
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
    if (mode_ == PerspectiveMode::PRESET && presetMuted_) flags |= 0x02;
    if (metronomeEnabled_) flags |= 0x04;
    if (volumeMode_) flags |= 0x08;
    out[0] = ModeCode(mode_);
    out[1] = currentEffect_ && currentEffectIndex_ < 0xFF
        ? static_cast<uint8_t>(currentEffectIndex_) : describe::kNoIndex;
    out[2] = static_cast<uint8_t>(currentPresetSlot_);
    out[3] = flags;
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
    if (mode_ != PerspectiveMode::EFFECT || !currentEffect_ || payload[0] != currentEffectIndex_) {
        return link.SendError(link::ErrorCode::BadState, type, seq);
    }
    EffectParameter* param = describe::FindParameter(currentEffect_, payload[1], payload[2]);
    float value;
    std::memcpy(&value, payload + 3, sizeof(value));
    if (!param || param->IsInternal() || !std::isfinite(value)) {
        return link.SendError(link::ErrorCode::BadPayload, type, seq);
    }
    // A child's parameters are set by its compound, which would overwrite an edit
    if (payload[1] != 0) {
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
    OnParameterEdited(param);
    ArmKnobPickupFor(param);
    valueTracker_.Note(param);

    // Reply with the value applied, after clamping and rounding
    uint8_t reply[8];
    float applied = param->GetValue();
    reply[0] = payload[0];
    reply[1] = 1;
    reply[2] = 0;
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
        case MessageType::SelectEffect: {
            if (len != 1 || payload[0] >= effects_.size()) break;
            if (mode_ == PerspectiveMode::PRESET && !presetEditMode_) {
                ExitPresetMode();
            } else if (mode_ != PerspectiveMode::EFFECT) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            if (payload[0] != currentEffectIndex_) SetCurrentEffect(payload[0]);
            ReplyState(link, seq);
            return true;
        }
        case MessageType::SetBypass: {
            if (len != 1 || payload[0] > 1) break;
            if (mode_ != PerspectiveMode::EFFECT && mode_ != PerspectiveMode::PRESET) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            if ((payload[0] != 0) != bypassMode_) ToggleBypass();
            ReplyState(link, seq);
            return true;
        }
        case MessageType::LoadPreset: {
            if (len != 1 || payload[0] >= PRESET_COUNT) break;
            if (mode_ == PerspectiveMode::EFFECT) {
                currentPresetSlot_ = payload[0];
                EnterPresetMode();
            } else if (mode_ == PerspectiveMode::PRESET && !presetEditMode_) {
                currentPresetSlot_ = payload[0];
                LoadPresetAtIndex(currentPresetSlot_);
            } else {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            ReplyState(link, seq);
            return true;
        }
        case MessageType::GetPreset:
        case MessageType::PutPreset:
        case MessageType::DeletePreset:
            HandlePresetMessage(link, type, seq, payload, len);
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
    // loop insert, so bypass, tuner and empty presets are all about the loop —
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
    } else if (mode_ == PerspectiveMode::PRESET && presetMuted_) {
        // Preset mode with empty slot: mute output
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
        // Bypass or fallback: pass input through unchanged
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

    uint32_t elapsed = System::GetTick() - callbackStart;
    if (elapsed > callbackMaxTicks_) callbackMaxTicks_ = elapsed;
    blockSize_ = static_cast<uint32_t>(size);
}

void Perspective::RegisterEventListeners() {
    // Register event listeners, setup display, etc.
    
    // Generic listener for knob changes - updates effect parameters
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT) return;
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

    // Effect mode: Encoder 1 rotate = select parameter, Encoder 2 rotate = set value of selected parameter (while editing)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT) return;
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
            if (mode_ != PerspectiveMode::EFFECT) return;
            if (!currentEffect_) return;
            if (!paramEditMode_) return; // Rotation only adjusts value while editing
            AdjustSelectedParameter(event.value);
        },
        UIEventType::ENCODER_CHANGED,
        ENCODER_2_IDX
    );

    // Preset mode: encoder changes only pass through for the tempo effect's Encoder 1 (unchanged behavior)
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PRESET) return;
            if (!currentEffect_) return;
            if (presetEditMode_) return;
            // In preset mode, only allow encoder 1 changes for tempo effects
            if (!currentEffect_->HasTempoMode() || event.controlIndex != ENCODER_1_IDX) return;

            // Find parameter with matching index
            for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
                EffectParameter* param = currentEffect_->GetParameter(i);
                if (param && param->GetIndex() == event.controlIndex) {
                    // Update parameter based on control binding
                    if (param->GetControlBinding() == ControlBinding::ENCODER) {
                        if (event.value > 0) {
                            param->Increment(event.value);
                        } else if (event.value < 0) {
                            param->Decrement(-event.value);
                        }
                        OnParameterEdited(param);
                        break;
                    }
                }
            }
        },
        UIEventType::ENCODER_CHANGED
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
    
    // Generic listener for button presses - updates toggle parameters
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT && mode_ != PerspectiveMode::PRESET) return;
            if (!currentEffect_) return;
            if (mode_ == PerspectiveMode::PRESET && presetEditMode_) return;
            // In preset mode, only allow encoder 1 button toggles for tempo effects
            if (mode_ == PerspectiveMode::PRESET
                && (!currentEffect_->HasTempoMode() || event.controlIndex != ENCODER_1_BUTTON_IDX)) return;
            
            // Find parameter with matching index
            for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
                EffectParameter* param = currentEffect_->GetParameter(i);
                if (param && param->GetIndex() == event.controlIndex) {
                    // Update parameter based on control binding
                    if (param->GetControlBinding() == ControlBinding::BUTTON) {
                        // A time parameter's mode toggle only fires while that time
                        // parameter is selected in edit mode.
                        EffectParameter* pairedTime = FindTimeParameterForModeToggle(param);
                        if (mode_ == PerspectiveMode::EFFECT && pairedTime != nullptr) {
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
    
    // Register listener for Switch_1 being pressed (next effect / exit settings / preset up)
    // Note: tuner exit is handled via direct polling in Exec() to bypass event timing issues
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::SETTINGS) {
                ExitSettingsMode();
                return;
            }
            if (mode_ == PerspectiveMode::PRESET) {
                if (presetEditMode_) return;
                currentPresetSlot_ = (currentPresetSlot_ + 1) % PRESET_COUNT;
                LoadPresetAtIndex(currentPresetSlot_);
                return;
            }
            if (mode_ != PerspectiveMode::EFFECT) return;
            if (effects_.empty()) return;
            
            // Navigate to next effect (wrap around)
            if (currentEffectIndex_ < effects_.size() - 1) {
                SetCurrentEffect(currentEffectIndex_ + 1);
            } else {
                SetCurrentEffect(0); // Wrap to first effect
            }
        },
        UIEventType::BUTTON_RELEASED,
        0  // Index 0 = Switch_1
    );

    // Preset mode: encoder 2 rotation selects edit option (only when in edit sub-mode)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PRESET) return;
            if (!presetEditMode_) return;
            
            int optionCount = static_cast<int>(PresetEditOption::COUNT);
            if (event.value > 0) {
                presetEditSelection_ = (presetEditSelection_ + 1) % optionCount;
            } else if (event.value < 0) {
                presetEditSelection_ = (presetEditSelection_ + optionCount - 1) % optionCount;
            }
            UpdatePresetDisplay();
        },
        UIEventType::ENCODER_CHANGED,
        1  // Index 1 = Encoder 2
    );

    // Preset mode: encoder 2 button toggles edit sub-mode / confirms action
    // Effect mode: encoder 2 button toggles parameter edit mode
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::PRESET) {
                if (!presetEditMode_) {
                    EnterPresetEditMode();
                } else {
                    ExecutePresetEditAction();
                }
                return;
            }
            if (mode_ == PerspectiveMode::EFFECT) {
                ToggleParameterEditMode();
            }
        },
        UIEventType::BUTTON_RELEASED,
        ENCODER_2_BUTTON_IDX
    );
    
    // Register listener for Switch_1 being held (enter preset mode / exit preset mode)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::PRESET) {
                if (presetEditMode_) return;
                ExitPresetMode();
                return;
            }
            if (mode_ == PerspectiveMode::EFFECT) {
                EnterPresetMode();
            }
        },
        UIEventType::BUTTON_HELD,
        0  // Index 0 = Switch_1
    );

    // Register listener for Switch_1 + Switch_2 held together (enter settings mode)
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT) return;
            bool isSwitch1And2 = (event.controlIndex == 0 && event.previousValue == 1)
                              || (event.controlIndex == 1 && event.previousValue == 0);
            if (isSwitch1And2) {
                EnterSettingsMode();
            }
        },
        UIEventType::BUTTONS_HELD_TOGETHER
    );
    
    // Register listener for Switch_2 being pressed (previous effect / preset down)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::PRESET) {
                if (presetEditMode_) return;
                currentPresetSlot_ = (currentPresetSlot_ + PRESET_COUNT - 1) % PRESET_COUNT;
                LoadPresetAtIndex(currentPresetSlot_);
                return;
            }
            if (mode_ != PerspectiveMode::EFFECT) return;
            if (effects_.empty()) return;
            
            // Navigate to previous effect (wrap around)
            if (currentEffectIndex_ > 0) {
                SetCurrentEffect(currentEffectIndex_ - 1);
            } else {
                SetCurrentEffect(effects_.size() - 1); // Wrap to last effect
            }
        },
        UIEventType::BUTTON_RELEASED,
        1  // Index 1 = Switch_2
    );

    // Register listener for Switch_2 being held (enter tuner mode)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::EFFECT) {
                EnterTunerMode();
            }
        },
        UIEventType::BUTTON_HELD,
        1  // Index 1 = Switch_2
    );
    
    // Register listener for Switch_3 being pressed (bypass toggle) - works in EFFECT and PRESET modes
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT && mode_ != PerspectiveMode::PRESET) return;
            ToggleBypass();
        },
        UIEventType::BUTTON_RELEASED,
        2  // Index 2 = Switch_3
    );
    
    // Register listener for Switch_3 being held (enter/exit volume mode)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT && mode_ != PerspectiveMode::PRESET) return;
            if (volumeMode_) {
                ExitVolumeMode();
            } else if (CanEnterVolumeMode()) {
                EnterVolumeMode();
            }
        },
        UIEventType::BUTTON_HELD,
        2  // Index 2 = Switch_3
    );
    
    // Register listener for Switch_4 being pressed (tap tempo) - works in EFFECT and PRESET modes
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT && mode_ != PerspectiveMode::PRESET) return;
            HandleTapTempo();
        },
        UIEventType::BUTTON_RELEASED,
        3  // Index 3 = Switch_4
    );
    
    // Register listener for Switch_4 being held (metronome toggle) - works in EFFECT and PRESET modes
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::EFFECT && mode_ != PerspectiveMode::PRESET) return;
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
    // Populate effects vector using the factory function
    float sampleRate = hardware.AudioSampleRate();
    config::Error error = config::Decode(kDefaultConfiguration, sizeof(kDefaultConfiguration), configuration_);
    if (error != config::Error::None) {
        // The host tests decode and build it, so this means a broken build
        logging::Error("Configuration: the built-in one does not decode (%s)", config::ErrorName(error));
        configuration_ = config::Configuration{};
    }
    PopulateEffects(&effects_, sampleRate, configuration_, &effectCosts_, HeapFreeBytes);
    MeasureEffectCosts();
    ApplyCpuLimits();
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
            if (mode_ == PerspectiveMode::PRESET) {
                // In preset mode, only encoder 1 params on tempo effects are highlighted
                bool controllable = currentEffect_ && currentEffect_->HasTempoMode()
                    && param->GetControlBinding() == ControlBinding::ENCODER
                    && param->GetIndex() == ENCODER_1_IDX;
                if (controllable) {
                    this->UpdateParameterDisplayHighlighted(param, displayIndex + 1);
                } else {
                    this->UpdateParameterDisplay(param, displayIndex + 1);
                }
            } else if (mode_ == PerspectiveMode::EFFECT && (int)displayIndex == param->GetDisplayIndex()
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
    
    // Set the first effect as current
    SetCurrentEffect(0);
}

void Perspective::SetCurrentEffect(size_t index) {
    if (index >= effects_.size()) {
        return; // Invalid index
    }

    switchingEffect_ = true;
    const uint32_t switchStart = System::GetTick();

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
    switchingEffect_ = false;
    LogSwitchTiming("effect", switchStart);

    ResetTiming();
    ArmKnobPickup();
    ResetParameterSelection();

    // Auto-exit volume mode if the new effect uses the expression pedal
    if (volumeMode_ && currentEffect_->UsesExpressionPedal()) {
        ExitVolumeMode();
    }

    // Clear the display before showing new effect
    hardware.ClearDisplay();
    
    hardware.SetParameterDisplay(0, currentEffect_->GetName(), "");
    
    // Display initial values for visible parameters only, highlighting the selected one
    RefreshParameterDisplays();
    
    UpdateStatusDisplay();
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
    bool isSelected = mode_ == PerspectiveMode::EFFECT && selectedParamIndex_ >= 0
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
    if (mode_ == PerspectiveMode::PRESET) {
        // In preset mode only encoder 1 on a tempo effect can be adjusted
        bool controllable = currentEffect_ && currentEffect_->HasTempoMode()
            && param->GetControlBinding() == ControlBinding::ENCODER
            && param->GetIndex() == ENCODER_1_IDX;
        if (controllable) {
            UpdateParameterDisplayHighlighted(param, row);
        } else {
            UpdateParameterDisplay(param, row);
        }
    } else {
        UpdateParameterRow(param, row);
    }
}

void Perspective::OnParameterEdited(EffectParameter* param) {
    // The edited row is drawn after Update(), with any the effect asks for,
    // each once
    deferredRows_[0] = param;
    deferredRowCount_ = 1;
    UpdateCurrentEffect();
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

void Perspective::MeasureEffectCosts() {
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

    std::vector<float> saved;
    for (size_t i = 0; i < effects_.size() && i < effectCosts_.size(); ++i) {
        Effect* effect = effects_[i];
        effect->OnSelected();
        effectCosts_[i].defaultTicks = longestBlock(effect);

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
        effectCosts_[i].maxTicks = longestBlock(effect);
        for (size_t p = 0; p < count; ++p) {
            effect->GetParameter(p)->SetValue(saved[p]);
        }
        effect->Update();
        effect->OnDeselected();
    }
}

void Perspective::ApplyCpuLimits() {
    // Starting thresholds, to be tuned on hardware (roadmap phase 7): only
    // the selected chain runs, so each is checked alone against a block
    constexpr unsigned kWarnPercent = 70;
    constexpr unsigned kRefusePercent = 85;
    float sampleRate = hardware.AudioSampleRate();
    if (sampleRate <= 0.0f) return;
    float blockTicks = 48.0f / sampleRate * 1e6f * static_cast<float>(ticksPerUs_);

    for (size_t i = 0; i < effects_.size() && i < effectCosts_.size();) {
        const EffectCost& cost = effectCosts_[i];
        uint32_t worst = cost.defaultTicks > cost.maxTicks ? cost.defaultTicks : cost.maxTicks;
        unsigned percent = static_cast<unsigned>(100.0f * static_cast<float>(worst) / blockTicks);
        if (percent >= kRefusePercent) {
            logging::Error("Chain %s: takes %u%% of a block, over %u%%; left out",
                           effects_[i]->GetTypeKey(), percent, kRefusePercent);
            delete effects_[i];
            effects_.erase(effects_.begin() + static_cast<long>(i));
            effectCosts_.erase(effectCosts_.begin() + static_cast<long>(i));
            continue;
        }
        if (percent >= kWarnPercent) {
            logging::Warn("Chain %s: takes %u%% of a block", effects_[i]->GetTypeKey(), percent);
        }
        ++i;
    }
}

void Perspective::CheckSounds() {
    for (size_t i = 0; i < configuration_.sounds.size(); ++i) {
        const config::Sound& sound = configuration_.sounds[i];
        PresetCheck check = CheckSound(sound, effects_);
        if (check != PresetCheck::Ok) {
            logging::Error("Sound %u (%s): %s", static_cast<unsigned>(i + 1), sound.chain,
                           check == PresetCheck::UnknownEffect ? "no such chain"
                           : check == PresetCheck::SchemaMismatch ? "saved with another schema version"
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

    // Init direct-poll state for exit detection
    tunerSw1ReleasedOnce_ = false;
    lastTunerDisplayTime_ = 0;  // Force immediate first update
    
    // Clear parameter text and enable full-screen tuner overlay
    hardware.ClearDisplay();
    
    // Initial tuner display
    UpdateTunerDisplay();
}

void Perspective::ExitTunerMode() {
    mode_ = PerspectiveMode::EFFECT;
    hardware.HideTunerOverlay();
    
    // Restore current effect display
    SetCurrentEffect(currentEffectIndex_);
}

void Perspective::EnterSettingsMode() {
    mode_ = PerspectiveMode::SETTINGS;

    // Sync bypass type parameter to current runtime state before showing it
    if (settingsParameters_.size() > kSettingsParamBypassType) {
        settingsParameters_[kSettingsParamBypassType]->SetValue(
            bypassType_ == BypassType::TRUE_BYPASS ? 1.0f : 0.0f);
    }

    hardware.ClearDisplay();
    hardware.SetParameterDisplay(0, "Settings", "");
    // Show all settings parameters
    for (size_t i = 0; i < settingsParameters_.size(); i++) {
        EffectParameter* param = settingsParameters_[i];
        if (param && param->GetDisplayIndex() >= 0) {
            UpdateParameterDisplay(param, param->GetDisplayIndex() + 1);
        }
    }
}

void Perspective::ExitSettingsMode() {
    // On exit, propagate settings parameter values to global state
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
    mode_ = PerspectiveMode::EFFECT;
    SetCurrentEffect(currentEffectIndex_);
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

void Perspective::EnterPresetMode() {
    CacheCurrentEffect();
    mode_ = PerspectiveMode::PRESET;
    presetEditMode_ = false;
    presetEditSelection_ = 0;
    LoadPresetAtIndex(currentPresetSlot_);
}

void Perspective::ExitPresetMode() {
    presetEditMode_ = false;
    mode_ = PerspectiveMode::EFFECT;
    RestoreCachedEffect();
}

void Perspective::CacheCurrentEffect() {
    cachedEffectIndex_ = currentEffectIndex_;
    cachedParamCount_ = 0;
    if (currentEffect_) {
        size_t count = currentEffect_->GetParameterCount();
        if (count > PRESET_MAX_PARAMS) count = PRESET_MAX_PARAMS;
        for (size_t i = 0; i < count; i++) {
            EffectParameter* p = currentEffect_->GetParameter(i);
            cachedParamValues_[i] = p ? p->GetValue() : 0.0f;
        }
        cachedParamCount_ = count;
    }
}

void Perspective::RestoreCachedEffect() {
    if (cachedEffectIndex_ >= effects_.size()) {
        SetCurrentEffect(0);
        return;
    }
    
    // Switch to the cached effect
    SetCurrentEffect(cachedEffectIndex_);
    
    // Restore cached parameter values
    if (currentEffect_) {
        size_t count = currentEffect_->GetParameterCount();
        if (count > cachedParamCount_) count = cachedParamCount_;
        for (size_t i = 0; i < count; i++) {
            EffectParameter* p = currentEffect_->GetParameter(i);
            if (p) p->SetValue(cachedParamValues_[i]);
        }
        UpdateCurrentEffect();

        // Refresh display with restored values, re-arming knob pickup since values changed
        ArmKnobPickup();
        hardware.ClearDisplay();
        hardware.SetParameterDisplay(0, currentEffect_->GetName(), "");
        RefreshParameterDisplays();
        UpdateStatusDisplay();
    }
}

void Perspective::LoadPresetAtIndex(size_t slot) {
    if (slot >= PRESET_COUNT) return;
    
    presetMuted_ = !presetBank_.IsOccupied(slot);
    
    if (presetMuted_) {
        // Empty slot - show empty label, mute output
        hardware.ClearDisplay();
        char title[32];
        snprintf(title, sizeof(title), "P%d ** Empty **", static_cast<int>(slot + 1));
        hardware.SetParameterDisplay(0, title, "");
        UpdateStatusDisplay();
        return;
    }
    
    const PresetData& preset = presetBank_.Get(slot);
    int effectIndex = FindEffectByKey(preset.effectKey);

    // An effect that no longer exists, or whose parameter schema has changed
    if (effectIndex < 0 || effects_[effectIndex]->GetSchemaVersion() != preset.schemaVersion) {
        presetMuted_ = true;
        hardware.ClearDisplay();
        char title[32];
        snprintf(title, sizeof(title), "P%d ?? Invalid ??", static_cast<int>(slot + 1));
        hardware.SetParameterDisplay(0, title, "");
        return;
    }
    
    // Switch to the preset's effect
    switchingEffect_ = true;
    const uint32_t switchStart = System::GetTick();
    
    Effect* presetEffect = effects_[effectIndex];
    if (currentEffect_) {
        currentEffect_->OnDeselected();
    }
    presetEffect->OnSelected();
    
    ApplyPresetValues(preset, presetEffect);
    
    presetEffect->SetMetronomeEnabled(metronomeEnabled_);
    presetEffect->SetMetronomeLevel(metronomeLevel_);
    presetEffect->Update();
    
    currentEffectIndex_ = static_cast<size_t>(effectIndex);
    currentEffect_ = presetEffect;
    switchingEffect_ = false;
    LogSwitchTiming("preset", switchStart);

    ResetTiming();
    ArmKnobPickup();
    ResetParameterSelection();

    // Auto-exit volume mode if the preset effect uses the expression pedal
    if (volumeMode_ && currentEffect_->UsesExpressionPedal()) {
        ExitVolumeMode();
    }

    UpdatePresetDisplay();
}

void Perspective::UpdatePresetDisplay() {
    hardware.ClearDisplay();
    
    char title[32];
    if (presetBank_.IsOccupied(currentPresetSlot_)) {
        const PresetData& preset = presetBank_.Get(currentPresetSlot_);
        snprintf(title, sizeof(title), "P%d %s", static_cast<int>(currentPresetSlot_ + 1), preset.name);
    } else {
        snprintf(title, sizeof(title), "P%d ** Empty **", static_cast<int>(currentPresetSlot_ + 1));
    }
    hardware.SetParameterDisplay(0, title, "");
    
    // Show all parameters; grey out those that can't be controlled in preset mode
    if (!presetMuted_ && currentEffect_) {
        bool hasTempo = currentEffect_->HasTempoMode();
        for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
            EffectParameter* param = currentEffect_->GetParameter(i);
            if (param && param->GetDisplayIndex() >= 0) {
                size_t slot = param->GetDisplayIndex() + 1;
                bool controllable = hasTempo && param->GetControlBinding() == ControlBinding::ENCODER
                    && param->GetIndex() == ENCODER_1_IDX;
                if (controllable) {
                    UpdateParameterDisplayHighlighted(param, slot);
                } else {
                    UpdateParameterDisplay(param, slot);
                }
            }
        }
    }
    
    // Show edit options if in edit sub-mode
    if (presetEditMode_) {
        static const char* editOptionNames[] = { "Save", "Overwrite", "Delete", "Cancel" };
        hardware.SetParameterDisplay(8, "Edit:", editOptionNames[presetEditSelection_]);
    }
    
    UpdateStatusDisplay();
}

void Perspective::EnterPresetEditMode() {
    presetEditMode_ = true;
    presetEditSelection_ = 0;
    UpdatePresetDisplay();
}

void Perspective::ExitPresetEditMode() {
    presetEditMode_ = false;
    UpdatePresetDisplay();
}

void Perspective::ExecutePresetEditAction() {
    PresetEditOption action = static_cast<PresetEditOption>(presetEditSelection_);
    
    switch (action) {
        case PresetEditOption::SAVE: {
            if (!presetBank_.IsOccupied(currentPresetSlot_)) {
                SaveCachedEffectToPreset(currentPresetSlot_);
                pendingPresetSaves_ |= 1u << currentPresetSlot_;
                LoadPresetAtIndex(currentPresetSlot_);
            }
            break;
        }
        case PresetEditOption::OVERWRITE: {
            SaveCachedEffectToPreset(currentPresetSlot_);
            pendingPresetSaves_ |= 1u << currentPresetSlot_;
            LoadPresetAtIndex(currentPresetSlot_);
            break;
        }
        case PresetEditOption::DELETE: {
            presetBank_.ClearSlot(currentPresetSlot_);
            pendingPresetSaves_ |= 1u << currentPresetSlot_;
            LoadPresetAtIndex(currentPresetSlot_);
            break;
        }
        case PresetEditOption::CANCEL:
        default:
            break;
    }
    
    ExitPresetEditMode();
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
// Preset flash persistence (docs/design/presets-and-storage.md)
//
// Each slot is a record (EncodePreset()) in a storage::SlotStore: two sectors
// per slot, so a power cut during a save loses at most that save. The store
// sits just below kLegacyPresetOffset, where format 2 kept the whole bank in
// one sector; that sector is read once, to migrate, and not written again.
// ---------------------------------------------------------------------------

namespace {

// Format 2 (firmware v0.2.0 and v0.3.0), read only to migrate
constexpr uint32_t kLegacyPresetMagic   = 0x50525354; // "PRST"
constexpr uint32_t kLegacyPresetVersion = 2;
constexpr size_t   kLegacyMaxParams     = 16;

struct LegacyPresetParam {
    uint8_t id;
    float value;
};

struct LegacyPresetData {
    bool occupied;
    char effectKey[16];
    uint16_t schemaVersion;
    char name[24];
    uint8_t paramCount;
    LegacyPresetParam params[kLegacyMaxParams];
};
static_assert(sizeof(LegacyPresetData) == 176, "Format 2 layout");

struct LegacyPresetHeader {
    uint32_t magic;
    uint32_t version;
};

static_assert(PRESET_COUNT <= 32, "pendingPresetSaves_ has one bit per slot");

} // namespace

bool Perspective::ReadLegacyPresets() {
    LegacyPresetHeader header;
    presetFlash_.Read(kLegacyPresetOffset, &header, sizeof(header));
    if (header.magic != kLegacyPresetMagic || header.version != kLegacyPresetVersion) return false;

    presetBank_.Clear();
    for (size_t i = 0; i < PRESET_COUNT; ++i) {
        LegacyPresetData old;
        presetFlash_.Read(kLegacyPresetOffset + sizeof(header) + i * sizeof(old), &old, sizeof(old));
        if (!old.occupied) continue;

        uint8_t ids[kLegacyMaxParams];
        float values[kLegacyMaxParams];
        size_t count = old.paramCount < kLegacyMaxParams ? old.paramCount : kLegacyMaxParams;
        for (size_t p = 0; p < count; ++p) {
            ids[p] = old.params[p].id;
            values[p] = old.params[p].value;
        }
        // Copy the key and name through bounded buffers: flash contents are untrusted
        char key[PRESET_KEY_LEN];
        char name[PRESET_NAME_LEN];
        strncpy(key, old.effectKey, PRESET_KEY_LEN - 1);
        key[PRESET_KEY_LEN - 1] = '\0';
        strncpy(name, old.name, PRESET_NAME_LEN - 1);
        name[PRESET_NAME_LEN - 1] = '\0';
        presetBank_.Save(i, key, old.schemaVersion, name, ids, values, count);
    }
    return true;
}

void Perspective::LoadPresetsFromFlash() {
    static uint8_t record[storage::SlotStore::kMaxPayload];
    static PresetData preset;
    bool initialised = false;
    unsigned unreadable = 0;

    presetBank_.Clear();
    for (size_t slot = 0; slot < PRESET_COUNT; ++slot) {
        size_t len = 0;
        switch (presetStore_.Load(slot, record, len)) {
            case storage::SlotStore::Status::Present:
                initialised = true;
                if (DecodePreset(record, len, preset)) {
                    presetBank_.Set(slot, preset);
                } else {
                    unreadable++;
                }
                break;
            case storage::SlotStore::Status::Deleted:
                initialised = true;
                break;
            case storage::SlotStore::Status::Missing:
                unreadable++;
                break;
        }
    }

    if (initialised) {
        if (unreadable > 0) {
            logging::Warn("Presets: %u slot(s) could not be read and are empty.", unreadable);
        }
        logging::Info("Presets: loaded from flash.");
        return;
    }

    // Nothing saved in this format yet: migrate, or start with the factory
    // presets, then write every slot so the store counts as set up
    if (ReadLegacyPresets()) {
        logging::Info("Presets: migrating from the previous format.");
    } else {
        SeedFactoryPresets();
        logging::Info("Presets: none saved; seeded factory presets.");
    }
    for (size_t slot = 0; slot < PRESET_COUNT; ++slot) {
        SaveSlotToFlash(slot);
    }
}

// Populate the factory presets. Each entry captures an effect's own default
// parameter values, so the tone lives with the effect rather than being
// duplicated as a table of magic numbers here.
//
// Effects are looked up by type key, which never changes.
void Perspective::SeedFactoryPresets() {
    struct FactoryPreset {
        const char* effectKey;
        const char* presetName;
        size_t slot;
    };

    static const FactoryPreset kFactoryPresets[] = {
        {"sandman", "Sandman", 0},
    };

    for (const auto& factory : kFactoryPresets) {
        int index = FindEffectByKey(factory.effectKey);
        if (index < 0) continue;
        Effect* effect = effects_[index];

        size_t count = effect->GetParameterCount();
        if (count > PRESET_MAX_PARAMS) count = PRESET_MAX_PARAMS;

        uint8_t ids[PRESET_MAX_PARAMS];
        float values[PRESET_MAX_PARAMS];
        for (size_t p = 0; p < count; ++p) {
            EffectParameter* param = effect->GetParameter(p);
            ids[p] = param ? param->GetId() : 0;
            values[p] = param ? param->GetValue() : 0.0f;
        }

        presetBank_.Save(factory.slot, effect->GetTypeKey(), effect->GetSchemaVersion(),
                         factory.presetName, ids, values, count);
    }
}

int Perspective::FindEffectByKey(const char* key) const {
    for (size_t i = 0; i < effects_.size(); ++i) {
        if (effects_[i] && std::strcmp(effects_[i]->GetTypeKey(), key) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Perspective::SaveCachedEffectToPreset(size_t slot) {
    if (cachedEffectIndex_ >= effects_.size()) return;
    Effect* effect = effects_[cachedEffectIndex_];

    // The cache holds values by position in this firmware's parameter list.
    // Internal parameters (a chain's block settings) are not saved.
    uint8_t ids[PRESET_MAX_PARAMS];
    float values[PRESET_MAX_PARAMS];
    size_t count = 0;
    for (size_t p = 0; p < cachedParamCount_; ++p) {
        EffectParameter* param = effect->GetParameter(p);
        if (!param || param->IsInternal()) continue;
        ids[count] = param->GetId();
        values[count] = cachedParamValues_[p];
        count++;
    }
    presetBank_.Save(slot, effect->GetTypeKey(), effect->GetSchemaVersion(),
                     effect->GetName(), ids, values, count);
}

bool Perspective::SaveSlotToFlash(size_t slot) {
    static uint8_t record[kPresetRecordMax];
    bool ok;
    if (presetBank_.IsOccupied(slot)) {
        size_t len = EncodePreset(presetBank_.Get(slot), record, sizeof(record));
        ok = len > 0 && presetStore_.Save(slot, record, len);
    } else {
        ok = presetStore_.Delete(slot);
    }
    if (ok) {
        logging::Info("Presets: slot %u saved.", static_cast<unsigned>(slot + 1));
    } else {
        logging::Error("Presets: saving slot %u failed.", static_cast<unsigned>(slot + 1));
    }
    return ok;
}

// GET_PRESET, PUT_PRESET and DELETE_PRESET (docs/protocol.md). Changes are
// written straight away, so the reply reports whether the write succeeded.
void Perspective::HandlePresetMessage(link::Link& link, link::MessageType type, uint8_t seq,
                                      const uint8_t* payload, size_t len) {
    using link::ErrorCode;
    using link::MessageType;
    const uint8_t typeByte = static_cast<uint8_t>(type);
    if (len < 1 || payload[0] >= PRESET_COUNT) {
        link.SendError(ErrorCode::BadPayload, typeByte, seq);
        return;
    }
    const size_t slot = payload[0];

    if (type == MessageType::GetPreset) {
        if (len != 1) {
            link.SendError(ErrorCode::BadPayload, typeByte, seq);
            return;
        }
        static uint8_t reply[2 + kPresetRecordMax];
        size_t replyLen = 2;
        reply[0] = static_cast<uint8_t>(slot);
        reply[1] = 0;  // Empty
        if (presetBank_.IsOccupied(slot)) {
            const PresetData& preset = presetBank_.Get(slot);
            // Valid, or invalid when the effect or its schema version is unknown
            reply[1] = CheckPreset(preset, effects_, nullptr, false) == PresetCheck::Ok ? 1 : 2;
            replyLen += EncodePreset(preset, reply + 2, sizeof(reply) - 2);
        }
        link.Send(MessageType::Preset, seq, reply, replyLen);
        return;
    }

    static PresetData incoming;
    if (type == MessageType::PutPreset) {
        if (!DecodePreset(payload + 1, len - 1, incoming)
            || CheckPreset(incoming, effects_) != PresetCheck::Ok) {
            link.SendError(ErrorCode::BadPayload, typeByte, seq);
            return;
        }
    } else if (len != 1) {
        link.SendError(ErrorCode::BadPayload, typeByte, seq);
        return;
    }
    if (mode_ == PerspectiveMode::PRESET && presetEditMode_) {
        link.SendError(ErrorCode::BadState, typeByte, seq);
        return;
    }

    static PresetData previous;
    previous = presetBank_.Get(slot);
    if (type == MessageType::PutPreset) {
        presetBank_.Set(slot, incoming);
    } else {
        presetBank_.ClearSlot(slot);
    }
    pendingPresetSaves_ &= ~(1u << slot);

    // The audio passes through dry during the write, as for a save on the pedal
    switchingEffect_ = true;
    bool ok = SaveSlotToFlash(slot);
    switchingEffect_ = false;
    if (!ok) {
        presetBank_.Set(slot, previous);
        link.SendError(ErrorCode::StorageFailed, typeByte, seq);
        return;
    }

    // Show the new contents if the pedal is on that slot
    if (mode_ == PerspectiveMode::PRESET && slot == currentPresetSlot_) {
        LoadPresetAtIndex(slot);
    }
    link.Send(MessageType::Ack, seq, nullptr, 0);
}
