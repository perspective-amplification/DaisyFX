// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "filtereffect.h"

#include "../controls.h"
#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"

#include <cmath>

using namespace perspective;

namespace {

// Short on the pedal's display, in full in the control app
const char* kTypeNames[FilterEffect::TYPE_COUNT] = {
    "HPF", "LPF", "BPF", "Notch", "Peak", "LoShlf", "HiShlf"
};
const char* const kTypeLabels[FilterEffect::TYPE_COUNT] = {
    "High-pass", "Low-pass", "Band-pass", "Notch", "Peak", "Low shelf", "High shelf"
};

constexpr float kButterworth = 0.70710678f;
// The two sections of a fourth-order Butterworth filter. Resonance scales the
// second: the first has no peak of its own at the default resonance.
constexpr float kSteepQ[2] = {0.54119610f, 1.30656296f};
constexpr float kShelfSlope = 0.70f;  // As the tone stack's

} // namespace

FilterEffect::FilterEffect()
    : Effect("filter", "Filter")
    , type_(-1)
    , freq_(0.0f)
    , resonance_(0.0f)
    , gain_db_(0.0f)
    , steep_(false) {
}

FilterEffect::~FilterEffect() {
}

void FilterEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    auto* typeParam = new EnumParameter("Type", kTypeNames, TYPE_COUNT, HIGH_PASS);
    typeParam->SetOptionLabels(kTypeLabels);
    AddParameter(0, typeParam);

    auto* freqParam = new ValueParameter("K1 Freq Hz", 20.0f, 12000.0f, 150.0f);
    freqParam->BindPotentiometer(KNOB_1_IDX, PotCurve::LOG);
    freqParam->SetStepSize(1.0f);
    AddParameter(1, freqParam);

    auto* resonanceParam = new ValueParameter("K2 Resonance", 0.5f, 8.0f, 0.71f);
    resonanceParam->BindPotentiometer(KNOB_2_IDX, PotCurve::LOG);
    AddParameter(2, resonanceParam);

    auto* gainParam = new ValueParameter("K3 Gain", -18.0f, 18.0f, 0.0f);
    gainParam->BindPotentiometer(KNOB_3_IDX, PotCurve::LIN);
    gainParam->SetStepSize(0.1f);
    AddParameter(3, gainParam);

    AddParameter(4, new EnumParameter("Slope", {"12 dB", "24 dB"}, 0));

    type_ = -1;  // Force a first design
    Update();
}

// Runs with interrupts off: both channels share one design
void FilterEffect::Update() {
    const int type = static_cast<EnumParameter*>(parameters_[kParamType])->GetSelectedIndex();
    const float freq = parameters_[kParamFreq]->GetValue();
    const float resonance = parameters_[kParamResonance]->GetValue();
    const float gain_db = parameters_[kParamGain]->GetValue();
    const bool steep = (type == HIGH_PASS || type == LOW_PASS)
        && static_cast<EnumParameter*>(parameters_[kParamSlope])->GetSelectedIndex() == 1;

    if (type == type_ && steep == steep_ && freq == freq_ && resonance == resonance_ && gain_db == gain_db_) return;

    // Another type mixes the filter's states quite differently, and a second
    // section holds what it had when it was last used: both start from silence
    if (type != type_) {
        for (Channel& c : channels_) c.first.Reset();
    }
    if (steep && (!steep_ || type != type_)) {
        for (Channel& c : channels_) c.second.Reset();
    }
    const float ringing = type == type_ ? std::fabsf(first_.m1) : 0.0f;
    type_ = type;
    steep_ = steep;
    freq_ = freq;
    resonance_ = resonance;
    gain_db_ = gain_db;

    const float q1 = steep ? kSteepQ[0] : resonance;
    const float q2 = kSteepQ[1] * resonance / kButterworth;
    switch (type) {
        case LOW_PASS:
            first_ = SvFilter::Lowpass(freq, q1, sampleRate_);
            if (steep) second_ = SvFilter::Lowpass(freq, q2, sampleRate_);
            break;
        case BAND_PASS: first_ = SvFilter::Bandpass(freq, resonance, sampleRate_); break;
        case NOTCH: first_ = SvFilter::Notch(freq, resonance, sampleRate_); break;
        case PEAK: first_ = SvFilter::Peaking(freq, resonance, gain_db, sampleRate_); break;
        case LOW_SHELF: first_ = SvFilter::LowShelf(freq, kShelfSlope, gain_db, sampleRate_); break;
        case HIGH_SHELF: first_ = SvFilter::HighShelf(freq, kShelfSlope, gain_db, sampleRate_); break;
        case HIGH_PASS:
        default:
            first_ = SvFilter::Highpass(freq, q1, sampleRate_);
            if (steep) second_ = SvFilter::Highpass(freq, q2, sampleRate_);
            break;
    }

    // These hear the filter's ringing through m1, which grows as the resonance
    // falls: a sharp filter ringing loudly would burst out when it is widened.
    // What it holds is turned down as m1 goes up, so its output carries on.
    if (type == BAND_PASS || type == NOTCH || type == PEAK) {
        const float now = std::fabsf(first_.m1);
        if (now > ringing) {
            for (Channel& c : channels_) c.first.Scale(ringing / now);
        }
    }
}

void FilterEffect::ProcessChannel(Channel& channel, const float* in, float* out, size_t size) {
    // Copies on the stack, which the compiler can keep in registers
    const SvFilter::Design first = first_;
    SvFilter a = channel.first;
    if (steep_) {
        const SvFilter::Design second = second_;
        SvFilter b = channel.second;
        for (size_t i = 0; i < size; ++i) out[i] = b.Process(second, a.Process(first, in[i]));
        channel.second = b;
    } else {
        for (size_t i = 0; i < size; ++i) out[i] = a.Process(first, in[i]);
    }
    channel.first = a;
}

void FilterEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_) {
        for (size_t i = 0; i < size; ++i) out[i] = in[i];
        return;
    }
    ProcessChannel(channels_[0], in, out, size);
}

void FilterEffect::ProcessStereo(const float* inL, const float* inR,
                                 float* outL, float* outR, size_t size) {
    if (!enabled_) {
        for (size_t i = 0; i < size; ++i) { outL[i] = inL[i]; outR[i] = inR[i]; }
        return;
    }
    ProcessChannel(channels_[0], inL, outL, size);
    ProcessChannel(channels_[1], inR, outR, size);
}
