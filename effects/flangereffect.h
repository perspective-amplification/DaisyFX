// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_FLANGEREFFECT_H
#define PERSPECTIVE_FLANGEREFFECT_H

#include "effect.h"

namespace perspective {

class FlangerEffect : public Effect {
public:
    // Delay line length, in samples; the lines are in external RAM
    static constexpr int kMaxDelaySamples = 2048;

    FlangerEffect();
    ~FlangerEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;

private:
    enum ParamIndex {
        kParamMix = 0,
        kParamDepth,
        kParamRate,
        kParamFeedback,
        kParamManualMs,
        kParamWave
    };


    // Own left and right lines in external RAM, claimed in Init(); nullptr
    // if none was free (flangereffect.cpp)
    float* delayBufferL_ = nullptr;
    float* delayBufferR_ = nullptr;
    int writeIndex_;

    float lfoPhaseL_;
    float lfoPhaseR_;

    float feedbackStateL_;
    float feedbackStateR_;
};

} // namespace perspective

#endif // PERSPECTIVE_FLANGEREFFECT_H
