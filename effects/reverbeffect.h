// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_REVERBEFFECT_H
#define PERSPECTIVE_REVERBEFFECT_H

#include "effect.h"
#include "retainedaudio.h"
#include "daisysp.h"
#include "daisysp-lgpl.h"

namespace perspective {

class ReverbEffect : public Effect {
public:
    ReverbEffect();
    ~ReverbEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;
    // Retained audio (retainedaudio.h), cleared once the effect is left
    void MarkAudioStale() override;
    size_t StaleAudioBytes() const override { return retained_.StaleBytes(); }
    size_t ClearStaleAudio(size_t budget) override { return retained_.Clear(budget); }
    void OnSelected() override;

    void SetMix(float mix);
    void SetFeedback(float feedback);
    void SetLpFreq(float lpFreq);

private:
    RetainedAudio retained_;  // The samples it keeps between selections
    enum ParamIndex {
        kParamMix = 0,
        kParamFeedback,
        kParamCutoffHz
    };

    daisysp::ReverbSc* reverb_ = nullptr;  // Own instance, claimed in Init(); nullptr if none was free
    float mix_;
    float feedback_;
    float lpFreq_;
};

} // namespace perspective

#endif // PERSPECTIVE_REVERBEFFECT_H