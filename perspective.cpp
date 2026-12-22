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
#include "ui/parameterinput.h"
#include "ui/rowview.h"
#include "per/rng.h"
#include <cmath>
#include <cstring>
#include <malloc.h>

using namespace perspective;

Perspective* g_perspective = nullptr;

#if defined(PERSPECTIVE_PLATFORM_AMP)
// The cab's impulse response, 43 KB read on every block: in the processor's own
// memory (.bss), which needs no cache. In external RAM it takes over four
// times as long (roadmap, "Cab impulse responses")
static Cab::Memory g_cabMemory;
#endif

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

    store_.SetDryFlag(&switchingEffect_);

    LoadEffects(); // Load effects before registering listeners so we can populate effect selection menu

    // The list version starts somewhere new at each startup, so an app's
    // version from before a restart cannot match (protocol version 16).
    // System::Init starts the RNG; GetValue() can wait up to 100 ms
    soundList_.StartVersionAt(SoundListVersionStart(daisy::Random::GetValue()));
    soundList_.Load(builder_.Configuration());
    cabIrs_.Load();
    LoadSettings();  // After the tuner and cab sim are built, before the first sound
    // The first sound, or the last one used if the settings say so and it
    // is still in the list
    size_t first = 0;
    if (settings_.StartOnLast() && settings_.LastSound() < soundList_.Count()) first = settings_.LastSound();
    settings_.NoteStartSound(first);
    SelectSound(first);

    // Effect messages from the control app, handled in Exec() via ServiceLink()
    hardware.GetLink().SetMessageHandler(&appLink_);

    // Initialize perspective-specific UI elements
    RegisterEventListeners();

    // A block's length, for counting callbacks that run longer than one:
    // libDaisy's default block, 48 samples, as EffectBuilder::BlockTicks()
    float sampleRate = hardware.AudioSampleRate();
    if (sampleRate > 0.0f) {
        runTiming_.blockTicks = static_cast<uint32_t>(48.0f / sampleRate * 1e6f * static_cast<float>(ticksPerUs_));
    }
    runTiming_.Reset(System::GetTick());

#if defined(PERSPECTIVE_CPU_LIMIT_TEST)
    // Kept until the app connects, as start-up lines are
    logging::Warn("CPU limit test build: chains are left out only at %u%%; for the measurement check, not for playing",
                  static_cast<unsigned>(limits::kRefusePerMille / 10u));
#endif

    hardware.StartAudio(AudioCallback);
}

void Perspective::Exec() {
    while(true) {
        // Timing only: the longest pass of this loop since the sound changed
        runTiming_.RecordLoop(System::GetTick());

        if (mode_ == PerspectiveMode::TUNER) {
            // In tuner mode skip control/event processing - only sw1 is polled: holding it
            // leaves, as it leaves the sound menu and the settings.
            perspective::Switch* sw1 = hardware.GetSwitch(0);
            if (sw1) {
                sw1->Process();
                bool pressed = sw1->IsDown();
                if (!tunerSw1ReleasedOnce_) {
                    if (!pressed) tunerSw1ReleasedOnce_ = true;
                } else if (pressed && sw1->TimeHeld() >= Hardware::BUTTON_HOLD_THRESHOLD_MS) {
                    // The hold is spent: it does not open the sound menu, nor its
                    // release step to the next sound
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
        soundList_.ServicePendingSave();

        if (volumeMode_) {
            UpdateVolumeLevel();
        }
        if (mode_ == PerspectiveMode::SETTINGS) settings_.ServiceCalibration(System::GetNow());
        ServiceSettingsWrite();
        ServiceStaleAudio();
#if defined(PERSPECTIVE_PLATFORM_AMP)
        ServiceCab();
#endif

        // Control link: runs in every mode, including the tuner.
        builder_.LogCosts();
        appLink_.Service();
        hardware.ServiceLink();

        // A new configuration is stored: restart into it once the reply has gone
        if (appLink_.RestartDue(System::GetNow())) {
            NVIC_SystemReset();
        }
    }
}     
// ---------------------------------------------------------------------------
// What the control app's messages (pedal/applink.h) need from the pedal

uint8_t Perspective::ModeCode() const {
    switch (mode_) {
        case PerspectiveMode::PLAY:     return 0;
        case PerspectiveMode::TUNER:    return 2;
        case PerspectiveMode::SETTINGS: return 3;
    }
    return 0;
}

void Perspective::SetBypass(bool bypassed) {
    if (bypassed != bypassMode_) ToggleBypass();
}

bool Perspective::ExpressionPedalIn() const { return hardware.IsJackExpressionInserted(); }

describe::TunerReading Perspective::ReadTuner() const {
    describe::TunerReading r;
    if (!tunerEffect_) return r;
    r.reference = tunerEffect_->GetTuningReference();
    const int note = tunerEffect_->GetNoteIndex();
    if (!tunerEffect_->IsSignalDetected() || note < 0) return r;
    r.note = static_cast<uint8_t>(note);
    r.octave = static_cast<int8_t>(tunerEffect_->GetNoteOctave());
    r.cents = tunerEffect_->GetCentsOffset();
    r.frequency = tunerEffect_->GetDetectedFrequency();
    return r;
}

void Perspective::SetFunction(describe::Function function, bool on) {
    switch (function) {
        case describe::Function::Tuner:
            if (on == (mode_ == PerspectiveMode::TUNER)) return;
            if (on) EnterTunerMode();
            else ExitTunerMode();
            return;
        case describe::Function::Metronome:
            if (on != metronomeEnabled_) ToggleMetronome();
            return;
        case describe::Function::Volume:
            if (on == volumeMode_) return;
            if (on) EnterVolumeMode();
            else ExitVolumeMode();
            return;
    }
}

void Perspective::OnAppEdit(EffectParameter* param, bool inner) {
    if (inner) {
        // Not on the pedal's display or knobs: its own row and knob binding
        // are the inner effect's, not the chain's
        UpdateCurrentEffect();
        soundList_.NoteEdited(currentEffect_);
    } else {
        OnParameterEdited(param);
        ArmKnobPickupFor(param);
    }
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
    cab_.Process(in[1], out[1], size);  // Silent until ServiceCab() starts it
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

    runTiming_.RecordCallback(System::GetTick() - callbackStart);
    blockSize_ = static_cast<uint32_t>(size);
}

void Perspective::RegisterEventListeners() {
    // Register event listeners, setup display, etc.
    
    // Generic listener for knob changes: a knob drives every parameter of
    // the current effect on it (two may share a knob)
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundList_.MenuOpen()) return;
            if (!currentEffect_) return;

            Knob* knob = static_cast<Knob*>(event.source);
            float normalizedValue = knob->Value(); // Get processed value from knob
            for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
                EffectParameter* param = currentEffect_->GetParameter(i);
                if (!param || param->GetControlBinding() != ControlBinding::POTENTIOMETER
                    || param->GetIndex() != event.controlIndex) {
                    continue;
                }

                // Soft take-over, for each parameter: after its value was set
                // another way (effect or preset change, or the app), the knob
                // takes it only once it reaches or passes the stored value, so
                // the value never jumps. The expression pedal always applies.
                if (event.controlIndex >= 0 && event.controlIndex < NUM_PANEL_KNOBS
                    && !knobPickups_.Offer(param, param->ValueForKnob(normalizedValue), param->GetValue(),
                                           PickupTolerance(param))) {
                    continue; // Not caught yet - ignore this movement for it
                }

                param->SetNormalizedValueWithCurve(normalizedValue);
                OnParameterEdited(param);
            }
        },
        UIEventType::KNOB_CHANGED
    );

    // Play: Encoder 1 rotate = select parameter, Encoder 2 rotate = set value
    // of selected parameter (while editing), or turn through the sound menu
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundList_.MenuOpen()) return;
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
            if (soundList_.MenuOpen()) {
                soundList_.TurnMenu(event.value);
                return;
            }
            if (!currentEffect_) return;
            if (!paramEditMode_) return; // Rotation only adjusts value while editing
            AdjustSelectedParameter(event.value);
        },
        UIEventType::ENCODER_CHANGED,
        ENCODER_2_IDX
    );

    // Settings mode, worked as play is (protocol version 19): encoder 1
    // selects a setting, encoder 2 changes it while editing and knobs set
    // theirs. A change applies at once; leaving stores it.
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::SETTINGS) return;
            if (settings_.OnEncoder(event.controlIndex, static_cast<int>(event.value))) ApplySettings();
        },
        UIEventType::ENCODER_CHANGED
    );
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::SETTINGS) return;
            if (settings_.OnKnob(event.controlIndex, static_cast<Knob*>(event.source)->Value())) ApplySettings();
        },
        UIEventType::KNOB_CHANGED
    );
    
    // Settings mode: encoder 1's push starts and ends editing the selected
    // setting, a sweep for the expression pedal
    eventHandler_.RegisterListener(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::SETTINGS) return;
            settings_.OnButton(event.controlIndex);
        },
        UIEventType::BUTTON_RELEASED
    );

    // Encoder 2 button: switches the selected time parameter between time
    // and tempo mode (its mode toggle). Footswitches and encoder 1's push
    // never act on parameters.
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundList_.MenuOpen()) return;
            ToggleSelectedTimeMode();
        },
        UIEventType::BUTTON_RELEASED,
        ENCODER_2_BUTTON_IDX
    );
    
    // Register listener for Switch_1 being pressed (next sound)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY || soundList_.MenuOpen()) return;
            if (soundList_.Count() == 0) return;
            SelectSound((soundList_.Current() + 1) % soundList_.Count());  // Wraps to the first
        },
        UIEventType::BUTTON_RELEASED,
        0  // Index 0 = Switch_1
    );

    // Encoder 1 button: confirms in the sound menu, otherwise toggles
    // parameter edit mode
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ != PerspectiveMode::PLAY) return;
            if (soundList_.MenuOpen()) {
                PushSoundMenu();
            } else {
                ToggleParameterEditMode();
            }
        },
        UIEventType::BUTTON_RELEASED,
        ENCODER_1_BUTTON_IDX
    );
    
    // Register listener for Switch_1 being held (open the sound menu, or leave
    // it without changing anything; leave the settings, keeping them)
    // Note: the tuner, which a hold also leaves, polls the switch in Exec()
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::SETTINGS) {
                ExitSettingsMode();
                return;
            }
            if (mode_ != PerspectiveMode::PLAY) return;
            if (soundList_.MenuOpen()) {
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
            if (mode_ != PerspectiveMode::PLAY || soundList_.MenuOpen()) return;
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
            if (mode_ != PerspectiveMode::PLAY || soundList_.MenuOpen()) return;
            if (soundList_.Count() == 0) return;
            SelectSound((soundList_.Current() + soundList_.Count() - 1) % soundList_.Count());  // Wraps to the last
        },
        UIEventType::BUTTON_RELEASED,
        1  // Index 1 = Switch_2
    );

    // Register listener for Switch_2 being held (enter tuner mode)
    eventHandler_.RegisterListenerByIndex(
        [this](const UIEvent& event) {
            if (mode_ == PerspectiveMode::PLAY && !soundList_.MenuOpen()) {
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

void Perspective::LoadEffects() {
    float sampleRate = hardware.AudioSampleRate();
    // The configuration's effects, with what they cost (pedal/effectbuilder.h)
    builder_.Build(ticksPerUs_);
    
    // Initialize tuner separately (not part of effects list)
    tunerEffect_ = new TunerEffect();
    tunerEffect_->Init(sampleRate);

#if defined(PERSPECTIVE_PLATFORM_AMP)
    // Likewise the cab sim: a platform fixture on channel 2, not selectable
    cabSimEffect_ = new CabSimEffect();
    cabSimEffect_->Init(sampleRate);
    cab_.Init(*cabSimEffect_, g_cabMemory);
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
            // Only rows in the view are drawn (protocol version 17)
            const int layer = LayerForRow(static_cast<int>(displayIndex));
            if (layer < 0) return;
            if ((int)displayIndex == param->GetDisplayIndex()
                       && selectedParamIndex_ >= 0 && currentEffect_
                       && currentEffect_->GetParameter(selectedParamIndex_) == param) {
                if (paramEditMode_) {
                    this->UpdateParameterDisplayEditing(param, layer);
                } else {
                    this->UpdateParameterDisplayHighlighted(param, layer);
                }
            } else {
                this->UpdateParameterDisplay(param, layer);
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

    if (currentEffect_ == nextEffect) {
        currentEffect_->OnDeselected();  // Not left: it keeps what it holds
    } else if (currentEffect_) {
        LeaveEffect(currentEffect_);
    }

    // Anything it still held from when it was last left, cleared now while
    // the audio passes through dry
    ClearStaleAudioNow(nextEffect);
    nextEffect->OnSelected();
    
    // Propagate global metronome state to new effect (propagates through compound effect hierarchy)
    nextEffect->SetMetronomeEnabled(metronomeEnabled_);
    nextEffect->SetMetronomeLevel(metronomeLevel_);
    
    // Update effect to apply metronome state propagation through compound effect children
    nextEffect->Update();

    currentEffectIndex_ = index;
    currentEffect_ = nextEffect;
}

void Perspective::LeaveEffect(Effect* effect) {
    effect->OnDeselected();
    effect->MarkAudioStale();
    staleAudioPending_ = true;
}

void Perspective::ClearStaleAudioNow(Effect* effect) {
    size_t cleared = effect->ClearStaleAudio(SIZE_MAX);
    if (cleared > 0) {
        logging::Debug("Timing: %s selected again before it was cleared: %lu KB cleared in the switch",
                       effect->GetName(), static_cast<unsigned long>(cleared / 1024));
    }
}

void Perspective::ServiceStaleAudio() {
    if (!staleAudioPending_) return;
    // Only effects that are not current: the audio callback processes the
    // current one. A pass clears at most kStaleAudioBytesPerPass, so the
    // controls and the link are not held up.
    size_t budget = kStaleAudioBytesPerPass;
    bool   pending = false;
    for (Effect* effect : effects_) {
        if (effect == currentEffect_) continue;
        if (budget > 0) budget -= effect->ClearStaleAudio(budget);
        if (effect->StaleAudioBytes() > 0) pending = true;
    }
    staleAudioPending_ = pending;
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
    const int layer = LayerForRow(param->GetDisplayIndex());
    if (layer < 0) return;  // Outside the view
    UpdateParameterRow(param, static_cast<size_t>(layer));
}

// Layer 1 shows firstRow_; the sound menu borrows the last row's layer
int Perspective::LayerForRow(int row) const {
    if (row < firstRow_ || row >= firstRow_ + NUM_DISPLAY_ROWS) return -1;
    const int layer = row - firstRow_ + 1;
    if (layer == NUM_DISPLAY_ROWS && soundList_.MenuOpen()) return -1;
    return layer;
}

bool Perspective::ScrollToRow(int row) {
    const int first = rowview::FirstRowToShow(firstRow_, row, NUM_DISPLAY_ROWS);
    if (first == firstRow_) return false;
    firstRow_ = first;
    return true;
}

// Only when the effect has rows past the view
void Perspective::ShowScrollBar() {
    rowview::ScrollBar bar = rowview::ScrollBarFor(firstRow_, NUM_DISPLAY_ROWS, rowview::RowsUsed(currentEffect_),
                                                   Hardware::kScrollTrackHeight, Hardware::kScrollThumbMin);
    hardware.SetScrollBar(bar.shown, bar.top, bar.height);
}

void Perspective::OnParameterEdited(EffectParameter* param) {
    // The edited row is drawn after Update(), with any the effect asks for,
    // each once
    deferredRows_[0] = param;
    deferredRowCount_ = 1;
    UpdateCurrentEffect();
    soundList_.NoteEdited(currentEffect_);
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
                       static_cast<unsigned long>(runTiming_.callbackMaxTicks / ticksPerUs_), blockUs);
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

// What the sound being left did in play, from its selection to now: the
// callback's longest run, how many runs took longer than a block (each one a
// late block, heard as a click or dropout), and the foreground loop's longest
// pass, which knobs, the display and the control link wait on. A pass that
// saved the sound list or settings is in it too.
void Perspective::LogPlayTiming() {
    if (!currentEffect_) return;
    logging::Debug("Timing: %s in play: callback max %lu us, over a block %lu times; loop max %lu us",
                   currentEffect_->GetTypeKey(),
                   static_cast<unsigned long>(runTiming_.callbackMaxTicks / ticksPerUs_),
                   static_cast<unsigned long>(runTiming_.overBlock),
                   static_cast<unsigned long>(runTiming_.loopMaxTicks / ticksPerUs_));
}

// Each effect gets its own maxima
void Perspective::ResetTiming() {
    updateMaxTicks_ = 0;
    runTiming_.Reset(System::GetTick());
}

// STATE: the row E1 has selected while playing with the sound menu closed, or
// in the settings menu, whose rows, view and pickup it then describes
// (protocol version 19)
uint8_t Perspective::SelectedRow() const {
    if (mode_ == PerspectiveMode::SETTINGS) return settings_.SelectedRow();
    if (mode_ != PerspectiveMode::PLAY || soundList_.MenuOpen()) return describe::kNoIndex;
    return describe::SelectedRow(currentEffect_, selectedParamIndex_);
}

bool Perspective::EditingSelected() const {
    return mode_ == PerspectiveMode::SETTINGS ? settings_.Editing() : paramEditMode_;
}

uint8_t Perspective::FirstRow() const {
    if (mode_ == PerspectiveMode::SETTINGS) return settings_.FirstRow();
    return currentEffect_ ? static_cast<uint8_t>(firstRow_) : 0;
}

uint8_t Perspective::KnobsWaiting() const {
    if (mode_ == PerspectiveMode::SETTINGS) return settings_.KnobsWaiting();
    return describe::KnobsWaiting(currentEffect_, knobPickups_);
}

void Perspective::ArmKnobPickup() {
    knobPickups_.ArmAll();
}

void Perspective::ArmKnobPickupFor(const EffectParameter* param) {
    if (param->GetControlBinding() != ControlBinding::POTENTIOMETER) return;
    knobPickups_.Arm(param);
}

// A new sound or effect: the view at row 0, the parameter on the lowest row
// selected (protocol version 17)
void Perspective::ResetParameterSelection() {
    selectedParamIndex_ = -1;
    paramEditMode_ = false;
    firstRow_ = 0;
    if (!currentEffect_) return;
    selectedParamIndex_ = rowview::FirstInRowOrder(currentEffect_);
    if (selectedParamIndex_ >= 0) ScrollToRow(rowview::RowOf(currentEffect_, static_cast<size_t>(selectedParamIndex_)));
}

// Encoder 1: the next or previous parameter in row order, wrapping; the
// view follows (protocol version 17)
void Perspective::SelectAdjacentParameter(int direction) {
    if (!currentEffect_) return;
    int idx = rowview::AdjacentInRowOrder(currentEffect_, selectedParamIndex_, direction);
    if (idx < 0) return;
    selectedParamIndex_ = idx;
    ScrollToRow(rowview::RowOf(currentEffect_, static_cast<size_t>(idx)));
    RefreshParameterDisplays();
}

void Perspective::ToggleParameterEditMode() {
    if (!currentEffect_) return;
    if (selectedParamIndex_ < 0) return;
    paramEditMode_ = !paramEditMode_;
    RefreshParameterDisplays();
}

// E2's push: works the mode toggle of the selected parameter, if it is a
// time parameter with one
void Perspective::ToggleSelectedTimeMode() {
    if (!currentEffect_ || selectedParamIndex_ < 0) return;
    EffectParameter* selected = currentEffect_->GetParameter(static_cast<size_t>(selectedParamIndex_));
    if (!selected || selected->GetKind() != ParameterKind::TIME) return;
    EnumParameter* toggle = static_cast<TimeParameter*>(selected)->GetModeToggle();
    if (!toggle) return;
    toggle->OnButtonPress();
    OnParameterEdited(toggle);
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

// Every row in the view: a row with no parameter is drawn empty. Then the
// scroll bar (protocol version 17)
void Perspective::RefreshParameterDisplays() {
    if (!currentEffect_) return;
    Hardware::DisplayHold hold(hardware);
    bool drawn[NUM_DISPLAY_ROWS + 1] = {};
    for (size_t i = 0; i < currentEffect_->GetParameterCount(); i++) {
        EffectParameter* param = currentEffect_->GetParameter(i);
        if (!param || param->GetDisplayIndex() < 0) continue;
        const int layer = LayerForRow(param->GetDisplayIndex());
        if (layer < 0) continue;  // Outside the view
        drawn[layer] = true;
        size_t displayIndex = static_cast<size_t>(layer);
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
    for (int layer = 1; layer <= NUM_DISPLAY_ROWS; layer++) {
        // The menu's row is its own
        if (!drawn[layer] && LayerForRow(firstRow_ + layer - 1) == layer) hardware.SetParameterDisplay(layer, "", "");
    }
    ShowScrollBar();
}

void Perspective::EnterTunerMode() {
    if (!tunerEffect_) return;
    
    mode_ = PerspectiveMode::TUNER;
    // Out of true bypass, or the relay would pass the guitar round the tuner
    // and its mute. bypassMode_ is kept: the tuner comes before it in the
    // audio callback, and leaving returns to it.
    hardware.SetTrueBypass(false);

    // A settings write waiting for a quiet moment goes now: the tuner mutes
    // the output, so the audio is not passed through dry for it
    settings_.WriteHeld(soundList_.Current());

    // Init direct-poll state for exit detection
    tunerSw1ReleasedOnce_ = false;
    lastTunerDisplayTime_ = 0;  // Force immediate first update
    
    // Clear parameter text and enable full-screen tuner overlay
    Hardware::DisplayHold hold(hardware);
    hardware.ClearDisplay();
    
    // Initial tuner display
    UpdateTunerDisplay();
}

void Perspective::ExitTunerMode() {
    mode_ = PerspectiveMode::PLAY;
    hardware.SetTrueBypass(bypassMode_ && bypassType_ == BypassType::TRUE_BYPASS);
    Hardware::DisplayHold hold(hardware);
    hardware.HideTunerOverlay();
    ShowSound();
}

void Perspective::EnterSettingsMode() {
    mode_ = PerspectiveMode::SETTINGS;
    // Show the bypass type the pedal is using
    settings_.SetTrueBypass(bypassType_ == BypassType::TRUE_BYPASS);
    settings_.OpenMenu();
}

void Perspective::ExitSettingsMode() {
    settings_.CloseMenu(soundList_.Current());
    // A knob turned in the menu is not where its parameter was left: it
    // picks it up again
    for (size_t i = 0; currentEffect_ && i < currentEffect_->GetParameterCount(); i++) {
        const EffectParameter* param = currentEffect_->GetParameter(i);
        if (param && settings_.KnobMoved(param->GetIndex())) ArmKnobPickupFor(param);
    }
    ApplySettings();
    settings_.SaveMenuChanges(soundList_.Current());
    mode_ = PerspectiveMode::PLAY;
    ShowSound();
}

void Perspective::ServiceSettingsWrite() {
    // The loudest sample since the last call: the callback keeps it
    float peak = audioPeak_;
    audioPeak_ = 0.0f;
    settings_.ServiceWrite(System::GetNow(), peak, mode_ == PerspectiveMode::PLAY, soundList_.Current());
}

void Perspective::ApplySettings() {
    if (tunerEffect_ && tunerEffect_->GetParameterCount() > 0) {
        tunerEffect_->GetParameter(0)->SetValue(settings_.TuningReference());
        tunerEffect_->Update();
    }
    metronomeLevel_ = settings_.MetronomeLevel();
    if (currentEffect_) currentEffect_->SetMetronomeLevel(metronomeLevel_);
    metronomeMode_ = settings_.MetronomeMode();
    bypassType_ = settings_.TrueBypass() ? BypassType::TRUE_BYPASS : BypassType::PASSTHROUGH;
    // Re-apply the relay with the new bypass type
    hardware.SetTrueBypass(bypassMode_ && bypassType_ == BypassType::TRUE_BYPASS);
#if defined(PERSPECTIVE_PLATFORM_AMP)
    ApplyCabSettings();
#endif
    settings_.ApplyExpressionCalibration();
}

void Perspective::LoadSettings() {
    settings_.Load();
    ApplySettings();  // The defaults if none are stored
}

#if defined(PERSPECTIVE_PLATFORM_AMP)
// Push the cab settings into the channel-2 cab sim. Called at startup and by
// ApplySettings(), whenever a setting changes.
void Perspective::ApplyCabSettings() {
    if (!cabSimEffect_ || cabSimEffect_->GetParameterCount() < 5) return;

    // CabSimEffect params: [0]=Low Cut, [1]=Reso, [2]=Presence, [3]=Rolloff, [4]=Level
    cabSimEffect_->GetParameter(3)->SetValue(settings_.CabRolloff());
    cabSimEffect_->GetParameter(2)->SetValue(settings_.CabPresence());
    cabSimEffect_->GetParameter(4)->SetValue(settings_.CabLevel());
    // The cab sim always runs on channel 2: hold the audio callback off while
    // it updates, as UpdateCurrentEffect() does
    ScopedIrqBlocker holdAudio;
    cabSimEffect_->Update();
}

void Perspective::ServiceCab() {
    const uint8_t source = CabPlaying();
    const uint16_t version = source > 0 ? cabIrs_.Version(source - 1) : 0;
    if (cabStarted_ && source == cabSource_ && version == cabVersion_) return;
    if (!cab_.ReadyToSwitch()) return;  // Fading out: again next time

    // Silent now, and the callback leaves it alone until this starts it
    size_t count = 0;
    const float* samples = source > 0 ? cabIrs_.Samples(source - 1, count) : nullptr;
    if (samples && cab_.UseIr(samples, count)) {
        logging::Info("Cab: IR %u, %s", static_cast<unsigned>(source), cabIrs_.Slots()[source - 1].name);
    } else {
        cab_.UseFilters();
        if (cabStarted_ || source > 0) logging::Info("Cab: the filters");
    }
    cabStarted_ = true;
    cabSource_ = source;
    cabVersion_ = version;
}
#endif

// CAB_IRS: the slot the Cab setting names, unless it is empty
uint8_t Perspective::CabPlaying() const {
#if defined(PERSPECTIVE_PLATFORM_AMP)
    const uint8_t source = settings_.CabSource();
    return source > 0 && cabIrs_.Has(source - 1) ? source : 0;
#else
    return 0;
#endif
}

// ---------------------------------------------------------------------------
// Sounds (docs/design/sounds.md)

void Perspective::SelectSound(size_t index) {
    if (soundList_.Count() == 0) return;

    // The tempo carries over: note the one playing now
    if (currentEffect_) {
        if (EffectParameter* tempo = currentEffect_->GetTempoParameter()) lastTempoBpm_ = tempo->GetValue();
    }

    const config::Sound& sound = soundList_.Select(index);
    int chain = FindChainForSound(sound, effects_);
    if (!SoundIsPlayable(sound, effects_)) {
        // No current effect: the audio passes through and the controls do nothing
        switchingEffect_ = true;
        if (currentEffect_) LeaveEffect(currentEffect_);
        currentEffect_ = nullptr;
        switchingEffect_ = false;
        ResetParameterSelection();
        ShowSound();
        return;
    }

    const uint32_t switchStart = System::GetTick();
    LogPlayTiming();
    Hardware::DisplayHold hold(hardware);  // Sent once, at the end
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
    // Drawn over what is there, not cleared first, so that only what differs
    // is sent, once: the controls and the app wait while it goes
    Hardware::DisplayHold hold(hardware);
    soundList_.ShowTitle();
    if (currentEffect_) {
        RefreshParameterDisplays();
    } else {
        hardware.SetParameterDisplay(1, "?? Invalid ??", "");
        for (int layer = 2; layer <= NUM_DISPLAY_ROWS; layer++) {
            if (LayerForRow(firstRow_ + layer - 1) == layer) hardware.SetParameterDisplay(layer, "", "");
        }
        hardware.SetScrollBar(false, 0, 0);
    }
    if (soundList_.MenuOpen()) soundList_.ShowMenuRow();
    UpdateStatusDisplay();
}

void Perspective::OpenSoundMenu() {
    paramEditMode_ = false;
    soundList_.OpenMenu();
    ShowSound();
}

void Perspective::CloseSoundMenu(bool cancel) {
    soundList_.CloseMenu(cancel);
    ShowSound();
}

void Perspective::PushSoundMenu() {
    SoundList::MenuResult result =
        soundList_.PushMenu(currentEffect_, currentEffect_ ? currentEffectIndex_ : 0);
    switch (result.action) {
        case SoundList::MenuResult::Action::None:
            break;
        case SoundList::MenuResult::Action::Show:
            ShowSound();
            break;
        case SoundList::MenuResult::Action::Select:
            SelectSound(result.index);
            break;
    }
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
