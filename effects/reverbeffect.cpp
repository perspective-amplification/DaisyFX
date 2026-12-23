// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "reverbeffect.h"

#include "../controls.h"
#include "../core/link/log.h"
#include "../parameters/valueparameter.h"
#include "instancepool.h"

#include <algorithm>

using namespace perspective;
using namespace daisysp;

namespace {

// Each reverb has its own ReverbSc (about 400 KB), claimed at Init() and
// kept, so selecting a chain with a reverb clears nothing. Before, one shared
// ReverbSc was cleared on every selection: 435 us of dry audio.
static constexpr size_t kReverbInstances = 16;
static daisysp::ReverbSc DSY_SDRAM_BSS g_reverbStorage[kReverbInstances];
static InstancePool<daisysp::ReverbSc, kReverbInstances> g_reverbPool(g_reverbStorage);

// A ReverbSc's members are private: its layout is mirrored here
// (dependencies/DaisySP/DaisySP-LGPL/Source/Effects/reverbsc.h) and checked
// against its size, to reach the tank (aux_, which the eight delay lines
// share) and each line's filter state. Nothing else is touched.
struct ReverbScMirror {
    float feedback, lpfreq;
    float iSampleRate, iPitchMod, iSkipInit;
    float sampleRate;
    float dampFact;
    float prvLpfreq;
    int   initDone;
    daisysp::ReverbScDl delayLines[8];
    float aux[DSY_REVERBSC_MAX_SIZE];
};
static_assert(sizeof(daisysp::ReverbSc) == sizeof(ReverbScMirror),
              "ReverbSc layout changed: update reverbeffect.cpp");
constexpr size_t kReverbTankBytes = sizeof(float) * DSY_REVERBSC_MAX_SIZE;

static float* ReverbTank(daisysp::ReverbSc& reverb) {
    return reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(&reverb) + offsetof(ReverbScMirror, aux));
}

struct ReverbLineSpan {
    daisysp::ReverbScDl* lines;
    daisysp::ReverbScDl* begin() const { return lines; }
    daisysp::ReverbScDl* end() const { return lines + 8; }
};

static ReverbLineSpan ReverbLines(daisysp::ReverbSc& reverb) {
    return {reinterpret_cast<daisysp::ReverbScDl*>(reinterpret_cast<uint8_t*>(&reverb)
                                                    + offsetof(ReverbScMirror, delayLines))};
}

static float Clamp01(float value) {
    return std::max(0.0f, std::min(1.0f, value));
}

} // namespace

ReverbEffect::ReverbEffect()
    : Effect("reverb", "Reverb")
    , reverb_(nullptr)
    , mix_(0.15f)
    , feedback_(0.82f)
    , lpFreq_(2800.0f) {
}

ReverbEffect::~ReverbEffect() {
    if (reverb_) g_reverbPool.Release(reverb_);
}

void ReverbEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    reverb_ = g_reverbPool.Claim();
    if (reverb_) {
        reverb_->Init(sampleRate_);
        retained_.Add(ReverbTank(*reverb_), kReverbTankBytes);
    } else {
        logging::Error("Reverb: all %u reverbs are in use; this one passes audio through",
                       static_cast<unsigned>(kReverbInstances));
    }

    auto* mixParam = new ValueParameter("K1 Mix", 0.0f, 1.0f, 0.15f);
    mixParam->BindPotentiometer(MACRO_KNOB_MIX_IDX, PotCurve::LIN);
    mixParam->SetMacroRole(MacroRole::MIX);
    AddParameter(0, mixParam);

    auto* feedbackParam = new ValueParameter("K4 Feedback", 0.0f, 1.0f, 0.82f);
    feedbackParam->BindPotentiometer(MACRO_KNOB_FEEDBACK_IDX, PotCurve::LIN);
    feedbackParam->SetMacroRole(MacroRole::FEEDBACK);
    AddParameter(1, feedbackParam);

    AddParameter(2, new ValueParameter("Cutoff Hz", 200.0f, 12000.0f, 2800.0f));

    Update();
}

void ReverbEffect::MarkAudioStale() {
    // Each line's one-sample filter state is signal too: cleared now, as the
    // effect is not running
    if (reverb_) {
        for (daisysp::ReverbScDl& line : ReverbLines(*reverb_)) line.filter_state = 0.0f;
    }
    retained_.MarkStale();
}

void ReverbEffect::OnSelected() {
    Update();
}

void ReverbEffect::Process(const float* in, float* out, size_t size) {
    ProcessStereo(in, in, out, out, size);
}

void ReverbEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || !reverb_) {
        for (size_t i = 0; i < size; ++i) {
            outL[i] = inL[i];
            outR[i] = inR[i];
        }
        return;
    }

    for (size_t i = 0; i < size; ++i) {
        float wetL = 0.0f;
        float wetR = 0.0f;
        reverb_->Process(inL[i], inR[i], &wetL, &wetR);

        outL[i] = inL[i] * (1.0f - mix_) + wetL * mix_;
        outR[i] = inR[i] * (1.0f - mix_) + wetR * mix_;
    }
}

void ReverbEffect::Update() {
    if (parameters_.size() < 3) {
        return;
    }

    float mix = Clamp01(parameters_[kParamMix]->GetValue());
    float feedback = Clamp01(parameters_[kParamFeedback]->GetValue());
    float lpFreq = parameters_[kParamCutoffHz]->GetValue();

    SetMix(mix);
    SetFeedback(feedback);
    SetLpFreq(lpFreq);

    if (!reverb_) {
        return;
    }

    reverb_->SetFeedback(Clamp01(feedback_));
    reverb_->SetLpFreq(std::max(200.0f, std::min(lpFreq_, sampleRate_ * 0.45f)));
}

void ReverbEffect::SetMix(float mix) {
    mix_ = Clamp01(mix);
}

void ReverbEffect::SetFeedback(float feedback) {
    feedback_ = Clamp01(feedback);
}

void ReverbEffect::SetLpFreq(float lpFreq) {
    lpFreq_ = lpFreq;
}