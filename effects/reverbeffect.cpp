// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "reverbeffect.h"

#include "../controls.h"
#include "../parameters/valueparameter.h"

#include <algorithm>

using namespace perspective;
using namespace daisysp;

namespace {

static constexpr size_t kMaxReverbInstances = 1;

static daisysp::ReverbSc DSY_SDRAM_BSS reverbPool_[kMaxReverbInstances];
static bool reverbPoolUsed_[kMaxReverbInstances] = {false};

static int AllocateReverbInstance() {
    for (size_t i = 0; i < kMaxReverbInstances; ++i) {
        if (!reverbPoolUsed_[i]) {
            reverbPoolUsed_[i] = true;
            return static_cast<int>(i);
        }
    }
    return -1;
}

static void FreeReverbInstance(int id) {
    if (id >= 0 && static_cast<size_t>(id) < kMaxReverbInstances) {
        reverbPoolUsed_[id] = false;
    }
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
    , lpFreq_(2800.0f)
    , instanceId_(-1)
    , reverbAllocated_(false) {
}

ReverbEffect::~ReverbEffect() {
    ReleaseReverb();
}

bool ReverbEffect::TryAllocateReverb() {
    if (reverbAllocated_) {
        return true;
    }

    instanceId_ = AllocateReverbInstance();
    if (instanceId_ < 0) {
        return false;
    }

    reverb_ = &reverbPool_[instanceId_];
    reverb_->Init(sampleRate_);
    reverbAllocated_ = true;
    return true;
}

void ReverbEffect::ReleaseReverb() {
    if (instanceId_ >= 0) {
        FreeReverbInstance(instanceId_);
        instanceId_ = -1;
    }
    reverbAllocated_ = false;
}

void ReverbEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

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

void ReverbEffect::OnSelected() {
    TryAllocateReverb();
    Update();
}

void ReverbEffect::OnDeselected() {
    ReleaseReverb();
}

void ReverbEffect::Process(const float* in, float* out, size_t size) {
    ProcessStereo(in, in, out, out, size);
}

void ReverbEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || !reverbAllocated_ || !reverb_) {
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

    if (!reverbAllocated_ || !reverb_) {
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