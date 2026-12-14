// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "choruseffect.h"

#include "../controls.h"
#include "../core/link/log.h"
#include "instancepool.h"
#include "../parameters/valueparameter.h"
#include "../parameters/enumparameter.h"

#include <algorithm>
#include <cmath>

using namespace perspective;

namespace {

static constexpr float kPi = 3.14159265358979323846f;

static inline float Clamp01(float x) {
    return std::max(0.0f, std::min(x, 1.0f));
}

static inline float WrapPhase(float phase) {
    while (phase >= 1.0f) {
        phase -= 1.0f;
    }
    while (phase < 0.0f) {
        phase += 1.0f;
    }
    return phase;
}

static inline float LfoValue(float phase, int shape) {
    phase = WrapPhase(phase);
    switch (shape) {
        case 1: {
            // Triangle [-1, 1]
            float t = phase * 2.0f;
            return (t < 1.0f) ? (-1.0f + 2.0f * t) : (3.0f - 2.0f * t);
        }
        case 2:
            // Rising saw [-1, 1]
            return -1.0f + 2.0f * phase;
        case 3:
            // Square [-1, 1]
            return (phase < 0.5f) ? 1.0f : -1.0f;
        case 0:
        default:
            // Sine [-1, 1]
            return std::sinf(2.0f * kPi * phase);
    }
}

static inline float CubicInterpolate(float y0, float y1, float y2, float y3, float t) {
    float a0 = y3 - y2 - y0 + y1;
    float a1 = y0 - y1 - a0;
    float a2 = y2 - y0;
    float a3 = y1;
    return ((a0 * t + a1) * t + a2) * t + a3;
}

static inline float ReadDelayInterpolated(const float* buffer, int size, float readPos) {
    while (readPos < 0.0f) {
        readPos += static_cast<float>(size);
    }
    while (readPos >= static_cast<float>(size)) {
        readPos -= static_cast<float>(size);
    }

    int x1 = static_cast<int>(readPos);
    float frac = readPos - static_cast<float>(x1);

    int x0 = (x1 - 1 + size) % size;
    int x2 = (x1 + 1) % size;
    int x3 = (x1 + 2) % size;

    return CubicInterpolate(buffer[x0], buffer[x1], buffer[x2], buffer[x3], frac);
}

} // namespace

ChorusEffect::ChorusEffect()
    : Effect("chorus", "Chorus")
    , writeIndex_(0)
    , lfoPhaseL_(0.0f)
    , lfoPhaseR_(0.25f)
    , feedbackStateL_(0.0f)
    , feedbackStateR_(0.0f) {
}

namespace {
// Each chorus has its own lines (64 KB) in external RAM, claimed at Init()
// and kept. They were members, on the heap, which is nearly full
// (docs/design/audio-and-effects.md).
struct Lines {
    float left[ChorusEffect::kMaxDelaySamples];
    float right[ChorusEffect::kMaxDelaySamples];
};
constexpr size_t kInstances = 8;
Lines DSY_SDRAM_BSS g_storage[kInstances];
InstancePool<Lines, kInstances> g_pool(g_storage);
} // namespace

ChorusEffect::~ChorusEffect() {
    if (delayBufferL_) g_pool.Release(reinterpret_cast<Lines*>(delayBufferL_));
}

void ChorusEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    // Zeroed by Claim()
    if (Lines* lines = g_pool.Claim()) {
        delayBufferL_ = lines->left;
        delayBufferR_ = lines->right;
        retained_.Add(lines, sizeof(Lines));
    } else {
        logging::Error("Chorus: all %u are in use; this one passes audio through",
                       static_cast<unsigned>(kInstances));
    }

    auto* mixParam = new ValueParameter("K1 Mix", 0.0f, 1.0f, 0.45f);
    mixParam->BindPotentiometer(MACRO_KNOB_MIX_IDX, PotCurve::LIN);
    mixParam->SetMacroRole(MacroRole::MIX);
    AddParameter(0, mixParam);

    auto* depthParam = new ValueParameter("K2 Depth", 0.0f, 1.0f, 0.65f);
    depthParam->BindPotentiometer(MACRO_KNOB_DEPTH_IDX, PotCurve::LIN);
    depthParam->SetMacroRole(MacroRole::DEPTH);
    AddParameter(1, depthParam);

    auto* rateParam = new ValueParameter("K3 Rate", 0.05f, 3.0f, 0.35f);
    rateParam->BindPotentiometer(MACRO_KNOB_RATE_IDX, PotCurve::LOG);
    rateParam->SetMacroRole(MacroRole::RATE);
    AddParameter(2, rateParam);

    auto* feedbackParam = new ValueParameter("K4 Feedback", -0.75f, 0.75f, 0.1f);
    feedbackParam->BindPotentiometer(MACRO_KNOB_FEEDBACK_IDX, PotCurve::LIN);
    feedbackParam->SetMacroRole(MacroRole::FEEDBACK);
    AddParameter(3, feedbackParam);

    AddParameter(4, new ValueParameter("Delay ms", 5.0f, 25.0f, 12.0f));

    static const char* kWaveNames[] = {"Sine", "Tri", "Saw", "Square"};
    auto* waveParam = new EnumParameter("Wave", kWaveNames, 4, 0);
    AddParameter(5, waveParam);

    Update();
}

void ChorusEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_ || !delayBufferL_) {
        for (size_t i = 0; i < size; ++i) {
            out[i] = in[i];
        }
        return;
    }

    float mix = Clamp01(parameters_[kParamMix]->GetValue());
    float depth = Clamp01(parameters_[kParamDepth]->GetValue());
    float rateHz = parameters_[kParamRate]->GetValue();
    float feedback = parameters_[kParamFeedback]->GetValue();
    float baseDelayMs = parameters_[kParamDelayMs]->GetValue();
    int waveShape = static_cast<int>(parameters_[kParamWave]->GetValue());

    float maxSweepMs = 12.0f;
    float phaseInc = rateHz / sampleRate_;

    for (size_t i = 0; i < size; ++i) {
        float lfo = LfoValue(lfoPhaseL_, waveShape);
        float mod = 0.5f * (lfo + 1.0f);
        float delayMs = baseDelayMs + depth * maxSweepMs * mod;
        float delaySamples = delayMs * sampleRate_ * 0.001f;

        float input = in[i] + feedbackStateL_ * feedback;
        delayBufferL_[writeIndex_] = input;

        float readPos = static_cast<float>(writeIndex_) - delaySamples;
        float wet = ReadDelayInterpolated(delayBufferL_, kMaxDelaySamples, readPos);
        feedbackStateL_ = wet;

        out[i] = in[i] * (1.0f - mix) + wet * mix;

        writeIndex_ = (writeIndex_ + 1) % kMaxDelaySamples;
        lfoPhaseL_ = WrapPhase(lfoPhaseL_ + phaseInc);
    }
}

void ChorusEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || !delayBufferL_) {
        for (size_t i = 0; i < size; ++i) {
            outL[i] = inL[i];
            outR[i] = inR[i];
        }
        return;
    }

    float mix = Clamp01(parameters_[kParamMix]->GetValue());
    float depth = Clamp01(parameters_[kParamDepth]->GetValue());
    float rateHz = parameters_[kParamRate]->GetValue();
    float feedback = parameters_[kParamFeedback]->GetValue();
    float baseDelayMs = parameters_[kParamDelayMs]->GetValue();
    int waveShape = static_cast<int>(parameters_[kParamWave]->GetValue());

    float maxSweepMs = 12.0f;
    float phaseInc = rateHz / sampleRate_;

    for (size_t i = 0; i < size; ++i) {
        float lfoL = LfoValue(lfoPhaseL_, waveShape);
        float lfoR = LfoValue(lfoPhaseR_, waveShape);

        float modL = 0.5f * (lfoL + 1.0f);
        float modR = 0.5f * (lfoR + 1.0f);

        float delaySamplesL = (baseDelayMs + depth * maxSweepMs * modL) * sampleRate_ * 0.001f;
        float delaySamplesR = (baseDelayMs + depth * maxSweepMs * modR) * sampleRate_ * 0.001f;

        float inputL = inL[i] + feedbackStateL_ * feedback;
        float inputR = inR[i] + feedbackStateR_ * feedback;
        delayBufferL_[writeIndex_] = inputL;
        delayBufferR_[writeIndex_] = inputR;

        float wetL = ReadDelayInterpolated(delayBufferL_, kMaxDelaySamples, static_cast<float>(writeIndex_) - delaySamplesL);
        float wetR = ReadDelayInterpolated(delayBufferR_, kMaxDelaySamples, static_cast<float>(writeIndex_) - delaySamplesR);

        feedbackStateL_ = wetL;
        feedbackStateR_ = wetR;

        outL[i] = inL[i] * (1.0f - mix) + wetL * mix;
        outR[i] = inR[i] * (1.0f - mix) + wetR * mix;

        writeIndex_ = (writeIndex_ + 1) % kMaxDelaySamples;
        lfoPhaseL_ = WrapPhase(lfoPhaseL_ + phaseInc);
        lfoPhaseR_ = WrapPhase(lfoPhaseR_ + phaseInc * 1.017f);
    }
}

void ChorusEffect::Update() {
    // Parameters are read per-sample in Process for smooth modulation behavior.
}
