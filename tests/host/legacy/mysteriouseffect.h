// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_MYSTERIOUSEFFECT_H
#define PERSPECTIVE_MYSTERIOUSEFFECT_H

#include "effects/compoundeffect.h"
#include "effects/compressoreffect.h"

namespace perspective {

// Reference only: the C++ Mysterious as it was before it became a factory
// chain (chains/mysterious.json), with one change: Echo and Space now reach
// the reverb (see Update()). Not built into the firmware; the host
// equivalence tests (tests/host/equivalencetests.cpp) check the chain
// against it.
class MysteriousEffect : public CompoundEffect {
public:
    MysteriousEffect();
    ~MysteriousEffect() override;

    void Init(float sampleRate) override;
    void Update() override;

private:
    enum ParamIndex {
        kParamWahMix = 0,
        kParamSweep,
        kParamFlange,
        kParamMotion,
        kParamEcho,
        kParamSpace,
        kParamTime,
        kParamDownBoost
    };

    CompressorEffect* compressorEffect_;
    class TwelveStringEffect* twelveStringEffect_;
    Effect* wahEffect_;   // AutowahEffect (V1) or AutowahV2Effect (V2) — see MYSTERIOUS_WAH_V2 in .cpp
    class FlangerEffect* flangerEffect_;
    class DelayEffect* delayEffect_;
    class ReverbEffect* reverbEffect_;
};

} // namespace perspective

#endif // PERSPECTIVE_MYSTERIOUSEFFECT_H
