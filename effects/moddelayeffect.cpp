// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "moddelayeffect.h"
#include "../controls.h"
#include "../core/link/log.h"
#include "../parameters/valueparameter.h"
#include "instancepool.h"
#include "../parameters/enumparameter.h"
#include "../parameters/timeparameter.h"
#include <cmath>

using namespace perspective;
using namespace daisysp;

// Epsilon for delay time comparison (0.5 samples is imperceptible)
static constexpr float DELAY_EPSILON = 0.5f;

// Each mod delay has its own pair of 2 s delay lines (768 KB), claimed at
// Init() and kept. Its modulated time is clamped to 2 s.
constexpr size_t MAX_DELAY = TempoEffect::kMaxDelaySamples;
struct ModDelayEffect::Lines {
    DelayLine<float, MAX_DELAY> left;
    DelayLine<float, MAX_DELAY> right;
};
static constexpr size_t kModDelayInstances = 8;
static ModDelayEffect::Lines DSY_SDRAM_BSS g_modDelayStorage[kModDelayInstances];
static InstancePool<ModDelayEffect::Lines, kModDelayInstances> g_modDelayPool(g_modDelayStorage);


static const char *lfoWaveShapes[8] = {
    "Sin", "Tri", "Saw", "Ramp", "Square", "PB Tri", "PB Saw", "PB Sq"
};

ModDelayEffect::ModDelayEffect() 
    : TempoEffect("mod_delay", "Mod Delay") {
}

ModDelayEffect::~ModDelayEffect() {
    if (lines_) g_modDelayPool.Release(lines_);
}

void ModDelayEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;
    
    // Initialize delay lines for stereo
    lines_ = g_modDelayPool.Claim();
    if (lines_) {
        lines_->left.Init();
        lines_->right.Init();
        AddDelayLine(retained_, lines_->left);
        AddDelayLine(retained_, lines_->right);
    } else {
        logging::Error("Mod delay: all %u delay pairs are in use; this one passes audio through",
                       static_cast<unsigned>(kModDelayInstances));
    }
    
    // Initialize metronome bass drum
    metronomeDrum_.Init(sampleRate);
    metronomeDrum_.SetFreq(60.0f);  // Low bass frequency
    metronomeDrum_.SetTone(0.5f);
    metronomeDrum_.SetDecay(0.3f);
    metronomeDrum_.SetAccent(1.0f);
    samplesUntilNextBeat_ = 0.0f;
    
    // Initialize modulation LFOs
    lfoL_.Init(sampleRate);
    lfoL_.SetWaveform(Oscillator::WAVE_SIN);
    lfoL_.SetAmp(1.0f);
    lfoL_.SetFreq(0.5f);
    
    lfoR_.Init(sampleRate);
    lfoR_.SetWaveform(Oscillator::WAVE_SIN);
    lfoR_.SetAmp(1.0f);
    lfoR_.SetFreq(0.5f);
    
    // Add parameters: Mix, Feedback, ModRate, ModDepth, Subdivision, Time/Tempo, Wave Shape, TempoToggle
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

    auto* modRateParam = new ValueParameter("K3 Mod Rate", 0.0f, 10.0f, 0.5f);
    modRateParam->BindPotentiometer(MACRO_KNOB_RATE_IDX, PotCurve::LOG);
    modRateParam->SetMacroRole(MacroRole::RATE);
    AddParameter(2, modRateParam);

    auto* modDepthParam = new ValueParameter("K2 Mod Depth", 0.0f, 1.0f, 0.0f);
    modDepthParam->BindPotentiometer(MACRO_KNOB_DEPTH_IDX, PotCurve::LIN);
    modDepthParam->SetDisplayType(DisplayType::SCALED);
    modDepthParam->SetScaleFactor(100.0f); // Display depth as percentage
    modDepthParam->SetMacroRole(MacroRole::DEPTH);
    AddParameter(3, modDepthParam);

    // 8 subdivisions: 1-8 sixteenths, default to quarter note (4 sixteenths)
    auto* subdivisionParam = new EnumParameter("K5 Subdivision", kSubdivisionGlyphs, 8, 3);
    subdivisionParam->SetOptionLabels(TempoEffect::kSubdivisionLabels);
    subdivisionParam->BindPotentiometer(MACRO_KNOB_SUBDIVISION_IDX);
    subdivisionParam->SetMacroRole(MacroRole::SUBDIVISION);
    AddParameter(4, subdivisionParam);
    subdivisionParamIndex_ = 4;  // Track subdivision parameter index

    // TimeParameter with milliseconds range (10-2000 ms), displayed as Time or Tempo
    auto* timeParam = new TimeParameter("Time", 10.0f, 2000.0f, 500.0f, "Tempo");
    timeParam->SetStepSize(1.0f);  // E2 steps it when editing
    AddParameter(5, timeParam);
    timeParamIndex_ = 5;  // Track time parameter index

    auto* waveParam = new EnumParameter("Wave", lfoWaveShapes, 8, 0);
    AddParameter(6, waveParam);

    auto* tempoModeParam = new EnumParameter("Tempo Mode", {"Off", "On"}, 0, -1); // Hidden - tempo mode toggle, on E2's push
    AddParameter(7, tempoModeParam);
    timeParam->SetModeToggle(tempoModeParam);

    // Ratio (ID 8) and Tempo (ID 9): see TempoEffect
    AddTempoParameters(8, 9, timeParam);

    // Note: Metronome is now controlled globally by Perspective via SetMetronomeEnabled()
    
    // Set default delay parameters
    Update();
}

void ModDelayEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_ || !lines_) {
        // Bypass - pass through dry signal
        for (size_t i = 0; i < size; i++) {
            out[i] = in[i];
        }
        return;
    }
    
    // Get parameters
    float mix = parameters_.size() > 0 ? parameters_[kParamMix]->GetValue() : 0.5f;
    float feedback = parameters_.size() > 1 ? parameters_[kParamFeedback]->GetValue() : 0.5f;
    float modDepth = parameters_.size() > 3 ? parameters_[kParamModDepth]->GetValue() : 0.0f;
    
    // Use cached effective delay time (updated in Update())
    float effectiveDelayTime = effectiveDelayTime_;
    
    // Optimization: only modulate delay time when modDepth > 0
    static constexpr float MOD_THRESHOLD = 0.001f; // 0.1% threshold
    bool hasModulation = modDepth > MOD_THRESHOLD;
    
    // Process with wet/dry blend and modulation
    for (size_t i = 0; i < size; i++) {
        if (hasModulation) {
            // Apply modulation to delay time
            float lfoValue = lfoL_.Process();
            float modulatedTime = effectiveDelayTime + (lfoValue * modDepth * 0.001f); // modDepth in ms
            modulatedTime = fclamp(modulatedTime, 0.001f, 2.0f);
            float delaySamples = sampleRate_ * modulatedTime;
            lines_->left.SetDelay(delaySamples);
        } else {
            // Skip LFO processing when not modulating
            lfoL_.Process();
        }
        
        float delayed = lines_->left.Read();
        lines_->left.Write(in[i] + delayed * feedback);
        
        // With the metronome, whose beat the LED shows too, as in stereo
        out[i] = (wetOnly_ ? (delayed * mix) : (in[i] + delayed * mix)) + ProcessMetronome();
    }
}

void ModDelayEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || !lines_) {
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
    float modDepth = parameters_.size() > 3 ? parameters_[kParamModDepth]->GetValue() : 0.0f;
    
    // Use cached effective delay time (updated in Update())
    float effectiveDelayTime = effectiveDelayTime_;
    
    // Optimization: only modulate delay time when modDepth > 0
    static constexpr float MOD_THRESHOLD = 0.001f; // 0.1% threshold
    bool hasModulation = modDepth > MOD_THRESHOLD;
    
    // Process stereo signal with independent delays and modulation
    for (size_t i = 0; i < size; i++) {
        if (hasModulation) {
            // Apply modulation to delay times (stereo LFOs for wider effect)
            float lfoValueL = lfoL_.Process();
            float lfoValueR = lfoR_.Process();
            
            float modulatedTimeL = effectiveDelayTime + (lfoValueL * modDepth * 0.001f); // modDepth in ms
            float modulatedTimeR = effectiveDelayTime + (lfoValueR * modDepth * 0.001f);
            modulatedTimeL = fclamp(modulatedTimeL, 0.001f, kMaxDelaySeconds);
            modulatedTimeR = fclamp(modulatedTimeR, 0.001f, kMaxDelaySeconds);
            
            lines_->left.SetDelay(sampleRate_ * modulatedTimeL);
            lines_->right.SetDelay(sampleRate_ * modulatedTimeR);
        } else {
            // Skip LFO processing when not modulating
            lfoL_.Process();
            lfoR_.Process();
        }
        
        float delayedL = lines_->left.Read();
        float delayedR = lines_->right.Read();
        
        lines_->left.Write(inL[i] + delayedL * feedback);
        lines_->right.Write(inR[i] + delayedR * feedback);
        
        // Mix in metronome
        float metronome = ProcessMetronome();
        
        outL[i] = wetOnly_ ? (delayedL * mix) : (inL[i] + delayedL * mix);
        outR[i] = wetOnly_ ? (delayedR * mix) : (inR[i] + delayedR * mix);
        
        // Add metronome to both channels
        outL[i] += metronome;
        outR[i] += metronome;
    }
}

void ModDelayEffect::Update() {
    // Update delay parameters from effect parameters
    if (parameters_.size() >= 8) {
        // Mix parameter (index 0) - handled in Process
        // Feedback parameter (index 1) - handled in Process
        
        // ModRate parameter (index 2)
        float modRate = parameters_[kParamModRate]->GetValue();
        lfoL_.SetFreq(modRate);
        // Offset right channel LFO by 90 degrees for stereo width
        lfoR_.SetFreq(modRate);
        lfoR_.PhaseAdd(0.25f); // 90 degree offset
        
        // ModDepth parameter (index 3) - handled in Process
        // Subdivision parameter (index 4) - handled in CalculateDelayTimeFromTempo
        
        // Time parameter (index 5) - TimeParameter stores value in milliseconds
        TimeParameter* timeParam = static_cast<TimeParameter*>(parameters_[kParamTime]);
        baseDelayTime_ = timeParam->GetValueAsMs() / 1000.0f; // Convert ms to seconds

        // Wave shape parameter (index 6) - controlled by Encoder 2
        int waveform = static_cast<int>(parameters_[kParamWaveShape]->GetValue());
        waveform = clamp(waveform, 0, static_cast<int>(Oscillator::WAVE_LAST - 1));
        lfoL_.SetWaveform(static_cast<uint8_t>(waveform));
        lfoR_.SetWaveform(static_cast<uint8_t>(waveform));

        // Tempo mode comes from the linked mode toggle (TempoMode, index 7)
        bool newTempoMode = timeParam->GetDisplayMode() == TimeDisplayMode::TEMPO_BPM;
        if (newTempoMode != tempoMode_) {
            tempoMode_ = newTempoMode;
            // Request display update since the parameter name changed
            RequestParameterDisplayUpdate(kParamTime);
        }

        // Tempo mode: beat x note x ratio. Time mode: Time alone.
        effectiveDelayTime_ = CalculateDelayTime();
        
        // Update delay line only when parameters change (not on every audio callback)
        float delaySamples = sampleRate_ * effectiveDelayTime_;
        if (lines_ && std::abs(delaySamples - currentDelaySamples_) > DELAY_EPSILON) {
            currentDelaySamples_ = delaySamples;
            lines_->left.SetDelay(delaySamples);
            lines_->right.SetDelay(delaySamples);
        }
    }
    
    // Note: metronomeEnabled_ is now set globally by Perspective via SetMetronomeEnabled()
}
