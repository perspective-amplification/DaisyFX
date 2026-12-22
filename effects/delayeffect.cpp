// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "delayeffect.h"
#include "instancepool.h"
#include "../controls.h"
#include "../parameters/valueparameter.h"
#include "../parameters/enumparameter.h"
#include "../parameters/timeparameter.h"
#include <cmath>

using namespace perspective;
using namespace daisysp;

// Epsilon for delay time comparison (0.5 samples is imperceptible)
static constexpr float DELAY_EPSILON = 0.5f;

// Tone at its maximum, the default, is off: the repeats are left as they are
static constexpr float kToneMinHz = 1000.0f;
static constexpr float kToneMaxHz = 20000.0f;

// Static pool of delay lines in SDRAM (supports up to MAX_DELAY_INSTANCES)
static DelayLine<float, MAX_DELAY> DSY_SDRAM_BSS delayPoolL_[MAX_DELAY_INSTANCES];
static DelayLine<float, MAX_DELAY> DSY_SDRAM_BSS delayPoolR_[MAX_DELAY_INSTANCES];
static bool delayPoolUsed_[MAX_DELAY_INSTANCES] = {false};

// Allocate a delay line pair from the pool
static int AllocateDelayInstance() {
    for (size_t i = 0; i < MAX_DELAY_INSTANCES; i++) {
        if (!delayPoolUsed_[i]) {
            delayPoolUsed_[i] = true;
            ExternalBytesClaimed() += sizeof(delayPoolL_[0]) + sizeof(delayPoolR_[0]);
            return static_cast<int>(i);
        }
    }
    return -1; // Pool exhausted
}

// Free a delay line pair back to the pool
static void FreeDelayInstance(int id) {
    if (id >= 0 && static_cast<size_t>(id) < MAX_DELAY_INSTANCES && delayPoolUsed_[id]) {
        delayPoolUsed_[id] = false;
        ExternalBytesClaimed() -= sizeof(delayPoolL_[0]) + sizeof(delayPoolR_[0]);
    }
}


DelayEffect::DelayEffect() 
    : TempoEffect("delay", "Delay")
    , delayL_(nullptr)
    , delayR_(nullptr)
    , instanceId_(-1)
    , delayBuffersAllocated_(false) {
}

DelayEffect::~DelayEffect() {
    ReleaseDelayLines();
}

bool DelayEffect::TryAllocateDelayLines() {
    if (delayBuffersAllocated_) {
        return true;
    }

    instanceId_ = AllocateDelayInstance();
    if (instanceId_ < 0) {
        return false;
    }

    delayL_ = &delayPoolL_[instanceId_];
    delayR_ = &delayPoolR_[instanceId_];
    delayL_->Init();
    delayR_->Init();
    delayBuffersAllocated_ = true;
    AddDelayLine(retained_, *delayL_);
    AddDelayLine(retained_, *delayR_);
    return true;
}

void DelayEffect::ReleaseDelayLines() {
    if (instanceId_ >= 0) {
        FreeDelayInstance(instanceId_);
        instanceId_ = -1;
    }
    delayBuffersAllocated_ = false;
    delayL_ = nullptr;
    delayR_ = nullptr;
}

void DelayEffect::OnSelected() {
    // Buffers are allocated once during Init(); keep parameter-derived state fresh.
    Update();
}

void DelayEffect::OnDeselected() {
    // Keep buffers owned for the lifetime of this effect instance.
}

void DelayEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    // Claim delay buffers once at startup (before audio thread starts).
    TryAllocateDelayLines();
    
    // Initialize metronome sound generators
    metronomeDrum_.Init(sampleRate);
    metronomeDrum_.SetFreq(60.0f);  // Low bass frequency
    metronomeDrum_.SetTone(0.5f);
    metronomeDrum_.SetDecay(0.3f);
    metronomeDrum_.SetAccent(1.0f);

    metronomeSnare_.Init(sampleRate);
    metronomeSnare_.SetFreq(180.0f); // Snare freq
    metronomeSnare_.SetTone(0.7f);
    metronomeSnare_.SetDecay(0.18f);
    metronomeSnare_.SetAccent(0.8f);
    metronomeSnare_.SetSnappy(1.0f); // Full snare

    metronomeHiHat_.Init(sampleRate);
    metronomeHiHat_.SetFreq(8000.0f);
    metronomeHiHat_.SetTone(0.8f);
    metronomeHiHat_.SetDecay(0.85f);
    metronomeHiHat_.SetAccent(0.8f);
    metronomeHiHat_.SetNoisiness(0.9f);
    metronomeHiHat_.SetSustain(false);
    samplesUntilNextBeat_ = 0.0f;
    
    // Add parameters: Mix, Feedback, Subdivision, Time, TempoToggle
    auto* mixParam = new ValueParameter("K1 Mix", 0.0f, 1.0f, 0.50f);
    mixParam->BindPotentiometer(MACRO_KNOB_MIX_IDX, PotCurve::LIN);
    mixParam->SetDisplayType(DisplayType::SCALED);
    mixParam->SetScaleFactor(100.0f); // Display mix as percentage
    mixParam->SetMacroRole(MacroRole::MIX);
    AddParameter(0, mixParam);

    auto* feedbackParam = new ValueParameter("K4 Feedback", 0.0f, 0.95f, 0.5f);
    feedbackParam->BindPotentiometer(MACRO_KNOB_FEEDBACK_IDX, PotCurve::LIN);
    feedbackParam->SetDisplayType(DisplayType::SCALED);
    feedbackParam->SetScaleFactor(100.0f); // Display feedback as percentage
    feedbackParam->SetMacroRole(MacroRole::FEEDBACK);
    AddParameter(1, feedbackParam);

    auto* subdivisionParam = new EnumParameter("K5 Subdivision", kSubdivisionGlyphs, 8, 3);
    subdivisionParam->SetOptionLabels(TempoEffect::kSubdivisionLabels);
    subdivisionParam->BindPotentiometer(MACRO_KNOB_SUBDIVISION_IDX);
    subdivisionParam->SetMacroRole(MacroRole::SUBDIVISION);
    AddParameter(2, subdivisionParam);
    subdivisionParamIndex_ = 2;  // Track subdivision parameter index

    // TimeParameter with milliseconds range (10-2000 ms), 1ms step in time mode, 0.5 BPM in tempo mode
    auto* timeParam = new TimeParameter("Time", 10.0f, 2000.0f, 500.0f, "Tempo");
    timeParam->SetStepSize(1.0f);  // E2 steps it when editing
    AddParameter(3, timeParam);
    timeParamIndex_ = 3;  // Track time parameter index

    auto* tempoModeParam = new EnumParameter("Tempo Mode", {"Off", "On"}, 0, -1);  // Hidden - tempo mode toggle, on E2's push
    AddParameter(4, tempoModeParam);
    timeParam->SetModeToggle(tempoModeParam);

    // Ratio (ID 5) and Tempo (ID 6): see TempoEffect
    AddTempoParameters(5, 6, timeParam);

    toneParam_ = new ValueParameter("Tone Hz", kToneMinHz, kToneMaxHz, kToneMaxHz);
    toneParam_->SetStepSize(50.0f);  // E2 steps it when editing
    AddParameter(kToneId, toneParam_);

    // Set default delay parameters
    Update();
}

void DelayEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_ || !delayBuffersAllocated_ || !delayL_) {
        // Bypass - pass through dry signal
        for (size_t i = 0; i < size; i++) {
            out[i] = in[i];
        }
        return;
    }
    
    // Get parameters
    float mix = parameters_.size() > 0 ? parameters_[kParamMix]->GetValue() : 0.5f;
    float feedback = parameters_.size() > 1 ? parameters_[kParamFeedback]->GetValue() : 0.5f;
    
    const float tone = toneGain_;

    // Process with wet/dry blend
    float delayed = toneL_.state;
    for (size_t i = 0; i < size; i++) {
        delayed = delayL_->Read();
        if (tone != kToneOff) delayed = toneL_.Process(delayed, tone);
        delayL_->Write(in[i] + delayed * feedback);
        
        // With the metronome, whose beat the LED shows too, as in stereo
        out[i] = (wetOnly_ ? (delayed * mix) : (in[i] + delayed * mix)) + ProcessMetronome();
    }
    // Off, it follows the signal, so that turning it on does not click
    if (tone == kToneOff) toneL_.state = delayed;
}

void DelayEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || !delayBuffersAllocated_ || !delayL_ || !delayR_) {
        // Bypass - pass through dry signal
        for (size_t i = 0; i < size; i++) {
            outL[i] = inL[i];
            outR[i] = inR[i];
        }
        return;
    }
    
    // Get parameters
    float mix = parameters_.size() > 0 ? parameters_[kParamMix]->GetValue() : 0.5f;
    float feedback = parameters_.size() > 1 ? parameters_[kParamFeedback]->GetValue() : 0.5f;
    
    const float tone = toneGain_;

    // Process stereo signal with independent delays
    float delayedL = toneL_.state;
    float delayedR = toneR_.state;
    for (size_t i = 0; i < size; i++) {
        delayedL = delayL_->Read();
        delayedR = delayR_->Read();
        if (tone != kToneOff) {
            delayedL = toneL_.Process(delayedL, tone);
            delayedR = toneR_.Process(delayedR, tone);
        }
        
        delayL_->Write(inL[i] + delayedL * feedback);
        delayR_->Write(inR[i] + delayedR * feedback);
        
        // Mix in metronome
        float metronome = ProcessMetronome();
        
        outL[i] = wetOnly_ ? (delayedL * mix) : (inL[i] + delayedL * mix);
        outR[i] = wetOnly_ ? (delayedR * mix) : (inR[i] + delayedR * mix);
        
        // Add metronome to both channels
        outL[i] += metronome;
        outR[i] += metronome;
    }
    if (tone == kToneOff) {
        toneL_.state = delayedL;
        toneR_.state = delayedR;
    }
}

void DelayEffect::Update() {
    // Update delay parameters from effect parameters
    if (parameters_.size() >= 5) {
        // Mix parameter (index 0) - handled in Process
        // Feedback parameter (index 1) - handled in Process
        // Subdivision parameter (index 2) - handled in CalculateDelayTimeFromTempo
        
        // Time parameter (index 3) - TimeParameter stores value in milliseconds
        TimeParameter* timeParam = static_cast<TimeParameter*>(parameters_[kParamTime]);
        baseDelayTime_ = timeParam->GetValueAsMs() / 1000.0f; // Convert ms to seconds

        // Tempo mode comes from the linked mode toggle (TempoMode, index 4)
        bool newTempoMode = timeParam->GetDisplayMode() == TimeDisplayMode::TEMPO_BPM;
        if (newTempoMode != tempoMode_) {
            tempoMode_ = newTempoMode;
            // Request display update since the parameter name changed
            RequestParameterDisplayUpdate(kParamTime);
        }

        // Note: metronomeEnabled_ is now set globally by Perspective via SetMetronomeEnabled()
        
        // Tempo mode: beat x note x ratio. Time mode: Time alone.
        effectiveDelayTime_ = CalculateDelayTime();
        
        // Update delay line only when parameters change (not on every audio callback)
        float delaySamples = sampleRate_ * effectiveDelayTime_;
        if (std::abs(delaySamples - currentDelaySamples_) > DELAY_EPSILON) {
            currentDelaySamples_ = delaySamples;
            if (delayBuffersAllocated_ && delayL_ && delayR_) {
                delayL_->SetDelay(delaySamples);
                delayR_->SetDelay(delaySamples);
            }
        }
    }

    if (toneParam_ && toneParam_->GetValue() != toneHz_) {
        toneHz_ = toneParam_->GetValue();
        if (toneHz_ >= kToneMaxHz) {
            toneGain_ = kToneOff;
        } else {
            const float g = std::tanf(3.14159265358979f * toneHz_ / sampleRate_);
            toneGain_ = g / (1.0f + g);
        }
    }
}
