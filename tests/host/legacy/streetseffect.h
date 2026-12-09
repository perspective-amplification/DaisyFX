// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_STREETSEFFECT_H
#define PERSPECTIVE_STREETSEFFECT_H

#include "effects/compoundeffect.h"
#include "tests/host/legacy/paralleldelayeffect.h"
#include "effects/slapbackdelayeffect.h"

namespace perspective {

// Reference only: the C++ Streets as it was before it became a factory chain
// (chains/streets.json), which changed how Delay 2 and tap tempo work. Not
// built into the firmware; the host equivalence tests compare the chain
// with it where the two should sound the same, and check presets it saved
// are converted to sound as they did.
class StreetsEffect : public CompoundEffect {
public:
    StreetsEffect();
    ~StreetsEffect() override;

    void Init(float sampleRate) override;
    void Update() override;

private:
    enum ParamIndex {
        kParamMix = 0,
        kParamFeedback,
        kParamSubdivision,
        kParamMix2,
        kParamFeedback2,
        kParamSlapMix,
        kParamTime1,
        kParamTime2,
        kParamTempoMode
    };

    ParallelDelayEffect* parallelDelay_;
    SlapbackDelayEffect* slapbackDelay_;

    static constexpr float kReferenceBpm = 125.5f;
    static constexpr float kPrimarySubdivision = 0.75f; // dotted 8th

    // Cached tempo mode states so we can detect changes and update our own display
    bool tempoMode1_ = false;
};

} // namespace perspective

#endif // PERSPECTIVE_STREETSEFFECT_H
