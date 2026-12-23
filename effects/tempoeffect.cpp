// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "tempoeffect.h"
#include "../parameters/timeparameter.h"
#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"

using namespace perspective;

const char* TempoEffect::kSubdivisionGlyphs[8] = {
    "_", "^", "^ `", "]", "] _", "] `", "] ` `", "\\"
};

const char* const TempoEffect::kSubdivisionLabels[8] = {
    "1/16", "1/8", "1/8 dotted", "1/4", "5/16", "1/4 dotted", "1/4 double-dotted", "1/2"
};


TempoEffect::TempoEffect(const char* key, const char* name)
    : Effect(key, name) {
}

TempoEffect::~TempoEffect() {
}

float TempoEffect::GetTempoPulseBrightness() const {
    return metronome_.GetPulseBrightness();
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
    float seconds = (60.0f / bpm) * GetSubdivisionMultiplier() * ratio;
    return seconds < kMaxDelaySeconds ? seconds : kMaxDelaySeconds;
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
        metronome_.Silence();
        return 0.0f;
    }
    float bpm = GetTempoBpm();
    if (bpm <= 0.0f) bpm = kDefaultBpm;
    return metronome_.Process(bpm, metronomeEnabled_);
}
