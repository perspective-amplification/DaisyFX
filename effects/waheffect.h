// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_WAHEFFECT_H
#define PERSPECTIVE_WAHEFFECT_H

#include "effect.h"
#include "daisysp.h"

using namespace daisysp;

namespace perspective {

class WahEffect : public Effect {
public:
    WahEffect();
    ~WahEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;
    bool UsesExpressionPedal() const override;

private:
    enum ParamIndex {
        kParamMix = 0,
        kParamResonance,
        kParamSweep,
        kParamLowFreq,
        kParamHighFreq
    };

    Svf filterL_;
    Svf filterR_;
};

} // namespace perspective

#endif // PERSPECTIVE_WAHEFFECT_H
