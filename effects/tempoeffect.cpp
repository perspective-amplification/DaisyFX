// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "../perspective.h"
extern perspective::Perspective* g_perspective;
#include "tempoeffect.h"
#include "../parameters/timeparameter.h"
#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"
#include "../preset.h"

using namespace perspective;

const char* TempoEffect::kSubdivisionGlyphs[8] = {
    "_", "^", "^ `", "]", "] _", "] `", "] ` `", "\\"
};

const char* const TempoEffect::kSubdivisionLabels[8] = {
    "1/16", "1/8", "1/8 dotted", "1/4", "5/16", "1/4 dotted", "1/4 double-dotted", "1/2"
};


TempoEffect::TempoEffect(const char* key, const char* name)
    : Effect(key, name) {
    // All metronome sound generators will be initialized in derived class Init()
    clickEnv_ = 0.0f;
    clickDecay_ = 0.0f;
}

TempoEffect::~TempoEffect() {
}

float TempoEffect::GetTempoPulseBrightness() const {
    return tempoPulseBrightness_;
}

void TempoEffect::AddTempoParameters(uint8_t ratioId, uint8_t tempoId, TimeParameter* timeParam) {
    // Hidden: neither has a display row. The pedal edits Tempo through the
    // time parameter's row in tempo mode; Ratio is set by a chain or the app.
    ratioParamIndex_ = static_cast<int>(parameters_.size());
    AddParameter(ratioId, new ValueParameter("Ratio", 0.5f, 2.0f, 1.0f, -1));

    auto* tempoParam = new ValueParameter("Tempo BPM", kMinBpm, kMaxBpm, kDefaultBpm, -1);
    tempoParamIndex_ = static_cast<int>(parameters_.size());
    tempoParamId_ = tempoId;
    AddParameter(tempoId, tempoParam);
    if (timeParam) timeParam->SetTempoParameter(tempoParam);
}

float TempoEffect::GetTempoBpm() const {
    if (tempoParamIndex_ >= 0 && static_cast<size_t>(tempoParamIndex_) < parameters_.size()) {
        return parameters_[tempoParamIndex_]->GetValue();
    }
    return kDefaultBpm;
}

void TempoEffect::SetTempo(float tempoHz) {
    tempo_ = tempoHz;
    if (tempoParamIndex_ >= 0 && static_cast<size_t>(tempoParamIndex_) < parameters_.size()) {
        parameters_[tempoParamIndex_]->SetValue(tempoHz * 60.0f);
    }
}

float TempoEffect::CalculateDelayTime() {
    if (tempoMode_) return CalculateDelayTimeFromTempo();
    if (timeParamIndex_ < 0 || static_cast<size_t>(timeParamIndex_) >= parameters_.size()) {
        return 0.5f;
    }
    return parameters_[timeParamIndex_]->GetValue() / 1000.0f;
}

float TempoEffect::CalculateDelayTimeFromTempo() {
    float bpm = GetTempoBpm();
    if (bpm <= 0.0f) bpm = kDefaultBpm;
    float ratio = 1.0f;
    if (ratioParamIndex_ >= 0 && static_cast<size_t>(ratioParamIndex_) < parameters_.size()) {
        ratio = parameters_[ratioParamIndex_]->GetValue();
    }
    // A beat is a quarter note: 60 s / BPM
    return (60.0f / bpm) * GetSubdivisionMultiplier() * ratio;
}

void TempoEffect::OnPresetApplied(const PresetData& preset) {
    if (tempoParamIndex_ < 0 || timeParamIndex_ < 0) return;
    if (PresetHasValue(preset, 0, tempoParamId_)) return;  // Saved with the Tempo parameter

    auto* timeParam = static_cast<TimeParameter*>(parameters_[timeParamIndex_]);
    float ms = timeParam->GetValue();
    if (timeParam->GetDisplayMode() == TimeDisplayMode::TEMPO_BPM) {
        // The tempo was kept in Time as a beat in ms
        if (ms > 0.0f) parameters_[tempoParamIndex_]->SetValue(60000.0f / ms);
    } else {
        // Time mode applied the note as well: keep the same delay time
        timeParam->SetValue(ms * GetSubdivisionMultiplier());
    }
}

float TempoEffect::SubdivisionMultiplier(int index) {
    switch (index) {
        case 0: return SUBDIVISION_1_16TH;
        case 1: return SUBDIVISION_2_16TH;
        case 2: return SUBDIVISION_3_16TH;
        case 3: return SUBDIVISION_4_16TH;
        case 4: return SUBDIVISION_5_16TH;
        case 5: return SUBDIVISION_6_16TH;
        case 6: return SUBDIVISION_7_16TH;
        case 7: return SUBDIVISION_8_16TH;
        default: return SUBDIVISION_4_16TH;
    }
}

float TempoEffect::GetSubdivisionMultiplier() const {
    if (subdivisionParamIndex_ < 0 ||
        static_cast<size_t>(subdivisionParamIndex_) >= parameters_.size() ||
        parameters_[subdivisionParamIndex_]->GetKind() != ParameterKind::ENUM) {
        return SUBDIVISION_4_16TH; // Default to quarter note (4 sixteenths)
    }

    EnumParameter* subdivParam = static_cast<EnumParameter*>(parameters_[subdivisionParamIndex_]);
    return SubdivisionMultiplier(subdivParam->GetSelectedIndex());
}

float TempoEffect::ProcessMetronome() {
    if (!tempoMode_) {
        tempoPulseBrightness_ = 0.0f;
        return 0.0f;
    }

    float bpm = GetTempoBpm();
    if (bpm <= 0.0f) bpm = kDefaultBpm;

    // Calculate samples per quarter note beat
    float secondsPerBeat = 60.0f / bpm;
    float samplesPerBeat = sampleRate_ * secondsPerBeat;

    // Countdown to next beat
    samplesUntilNextBeat_ -= 1.0f;

    // Get metronome mode from Perspective (default to Bass if not available)
    int metronomeMode = 0;
    if (g_perspective) {
        metronomeMode = g_perspective->GetMetronomeMode();
    }

    // Trigger sound on beat
    if (samplesUntilNextBeat_ <= 0.0f) {
        if (metronomeEnabled_) {
            switch (metronomeMode) {
                case 0: // Bass
                    metronomeDrum_.Trig();
                    break;
                case 1: // Snare
                    metronomeSnare_.Trig();
                    break;
                case 2: // High
                    metronomeHiHat_.Trig();
                    break;
                case 3: // Click
                    clickEnv_ = 1.0f;
                    clickDecay_ = 0.0f;
                    break;
                default:
                    metronomeDrum_.Trig();
                    break;
            }
        }
        samplesUntilNextBeat_ = samplesPerBeat;
        tempoPulseBrightness_ = 1.0f;
    }

    float pulseDecayPerSample = 1.0f / (sampleRate_ * TEMPO_PULSE_DECAY_TIME);
    tempoPulseBrightness_ = fmaxf(0.0f, tempoPulseBrightness_ - pulseDecayPerSample);

    if (!metronomeEnabled_) {
        return 0.0f;
    }

    float out = 0.0f;
    switch (metronomeMode) {
        case 0: // Bass
            out = metronomeDrum_.Process();
            break;
        case 1: // Snare
            out = metronomeSnare_.Process();
            break;
        case 2: // High
            out = metronomeHiHat_.Process();
            break;
        case 3: // Click (short pulse)
            if (clickEnv_ > 0.0001f) {
                out = clickEnv_;
                clickDecay_ += 1.0f / (sampleRate_ * 0.02f); // 20ms decay
                clickEnv_ = 1.0f - clickDecay_;
                if (clickEnv_ < 0.0f) clickEnv_ = 0.0f;
            } else {
                out = 0.0f;
            }
            break;
        default:
            out = metronomeDrum_.Process();
            break;
    }
    return out * metronomeLevel_;
}

