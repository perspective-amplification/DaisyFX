// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_FLYEFFECT_H
#define PERSPECTIVE_FLYEFFECT_H

#include "effects/compoundeffect.h"

namespace perspective {

// Reference only: the C++ Fly as it was before it became a factory chain
// (chains/fly.json). Not built into the firmware; the host equivalence
// tests (tests/host/equivalencetests.cpp) check the chain against it.
//
// Fly Effect: AutowahV2 followed by a tempo-synced delay set to 3/16ths subdivision
class FlyEffect : public CompoundEffect {
public:
    FlyEffect();
    ~FlyEffect() override;

    void Init(float sampleRate) override;
    void Update() override;

private:
    // Pointers to child effects so we can control them
    class AutowahV2Effect* autowahV2Effect_;
    class DelayEffect* delayEffect_;
    int timeParamIndex_;  // Track time parameter for tempo updates
    int tempoModeParamIndex_;  // Track tempo mode toggle parameter
    bool tempoModeCached_ = true;  // Detects mode-toggle changes to refresh the E1 display
};

} // namespace perspective

#endif // PERSPECTIVE_FLYEFFECT_H
