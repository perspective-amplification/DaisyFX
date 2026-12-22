// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_MODDELAYEFFECT_H
#define PERSPECTIVE_MODDELAYEFFECT_H

#include "tempoeffect.h"
#include "retainedaudio.h"
#include "daisysp.h"

using namespace daisysp;

namespace perspective {

class ModDelayEffect : public TempoEffect {
public:
    ModDelayEffect();
    ~ModDelayEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    bool MakesClick() const override { return tempoMode_; }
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
        kParamModRate,
        kParamModDepth,
        kParamSubdivision,
        kParamTime,
        kParamWaveShape,
        kParamTempoMode
    };

protected:
    // Modulation
    Oscillator lfoL_;
    Oscillator lfoR_;
    float currentDelaySamples_ = 0.0f;  // Cache current delay time in samples
    Lines* lines_ = nullptr;  // Own pair, claimed in Init(); nullptr if none was free
};

} // namespace perspective

#endif // PERSPECTIVE_MODDELAYEFFECT_H
