// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_SLAPBACKDELAYEFFECT_H
#define PERSPECTIVE_SLAPBACKDELAYEFFECT_H

#include "effect.h"
#include "retainedaudio.h"
#include "daisysp.h"

using namespace daisysp;

namespace perspective {

class SlapbackDelayEffect : public Effect {
public:
    SlapbackDelayEffect();
    ~SlapbackDelayEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;
    // Retained audio (retainedaudio.h), cleared once the effect is left
    void MarkAudioStale() override { retained_.MarkStale(); }
    size_t StaleAudioBytes() const override { return retained_.StaleBytes(); }
    size_t ClearStaleAudio(size_t budget) override { return retained_.Clear(budget); }

    struct Lines;  // Left and right delay lines, in external RAM

private:
    RetainedAudio retained_;  // The samples it keeps between selections
    enum ParamIndex {
        kParamMix = 0,
        kParamFeedback,
        kParamTimeMs
    };

    float delayTime_ = 0.125f;  // Default 125ms (typical slapback range)
    float currentDelaySamples_ = 0.0f;  // Cache current delay time in samples
    Lines* lines_ = nullptr;  // Own pair, claimed in Init(); nullptr if none was free
};

} // namespace perspective

#endif // PERSPECTIVE_SLAPBACKDELAYEFFECT_H
