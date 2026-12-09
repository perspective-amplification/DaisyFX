// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_PARALLELDELAYEFFECT_H
#define PERSPECTIVE_PARALLELDELAYEFFECT_H

#include "compoundeffect.h"
#include "delayeffect.h"

namespace perspective {

class ParallelDelayEffect : public CompoundEffect {
public:
    ParallelDelayEffect();
    ~ParallelDelayEffect() override;

    void Init(float sampleRate) override;
    void Update() override;

private:
    enum ParamIndex {
        kParamD1Mix = 0,
        kParamD1Feedback,
        kParamD1Subdivision,
        kParamD2Mix,
        kParamD2Feedback,
        kParamD2Subdivision,
        kParamD1Time,
        kParamD2Time,
        kParamD1TempoMode,
        kParamD2TempoMode
    };

    // Sets a child delay's parameters; true if any changed
    static bool PushToDelay(DelayEffect* delay, float mix, float feedback, float subdivision,
                            float timeMs, bool tempoMode);

    // Child delay effects
    DelayEffect* delay1_;
    DelayEffect* delay2_;
    
    bool tempoMode1_ = false;  // Delay 1: false = Time mode (ms), true = Tempo mode (BPM-based)
    bool tempoMode2_ = false;  // Delay 2: false = Time mode (ms), true = Tempo mode (BPM-based)

};

} // namespace perspective

#endif // PERSPECTIVE_PARALLELDELAYEFFECT_H
