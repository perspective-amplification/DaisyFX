// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_DELAYEFFECT_H
#define PERSPECTIVE_DELAYEFFECT_H

#include "tempoeffect.h"
#include "retainedaudio.h"
#include "daisysp.h"

using namespace daisysp;

namespace perspective {

// Each delay claims a left/right pair of 2 s lines (768 KB) at Init() and
// keeps it. 32 pairs take 24.6 MB of the 64 MB of SDRAM: a whole
// configuration's delays (docs/design/audio-and-effects.md).
constexpr size_t MAX_DELAY = TempoEffect::kMaxDelaySamples;
constexpr size_t MAX_DELAY_INSTANCES = 32; // Maximum number of DelayEffect instances

class DelayEffect : public TempoEffect {
public:
    DelayEffect();
    ~DelayEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    bool MakesClick() const override { return tempoMode_; }
    void Update() override;
    // Retained audio (retainedaudio.h), cleared once the effect is left
    void MarkAudioStale() override {
        retained_.MarkStale();
        toneL_.state = 0.0f;
        toneR_.state = 0.0f;
    }
    size_t StaleAudioBytes() const override { return retained_.StaleBytes(); }
    size_t ClearStaleAudio(size_t budget) override { return retained_.Clear(budget); }
    void OnSelected() override;
    void OnDeselected() override;

private:
    RetainedAudio retained_;  // The samples it keeps between selections
    enum ParamIndex {
        kParamMix = 0,
        kParamFeedback,
        kParamSubdivision,
        kParamTime,
        kParamTempoMode
    };

    static constexpr uint8_t kToneId = 7;  // Its ID, not its position

    // Darkens the repeats: one pole on what is read from a line, so inside the
    // feedback, where each repeat passes through it once more. Its gain is at
    // most 1, so it never makes the feedback build up.
    struct Tone {
        float state = 0.0f;
        inline float Process(float x, float gain) {
            const float v = (x - state) * gain;
            const float low = state + v;
            state = low + v;
            return low;
        }
    };
    Tone toneL_, toneR_;
    float toneHz_ = 0.0f;         // What toneGain_ is for
    float toneGain_ = kToneOff;
    static constexpr float kToneOff = 1.0f;  // No other setting gives 1
    EffectParameter* toneParam_ = nullptr;

    float currentDelaySamples_ = 0.0f;  // Cache current delay time in samples
    
    // Pointer to delay lines (allocated from static pool) - kept valid to avoid race conditions
    DelayLine<float, MAX_DELAY>* delayL_;
    DelayLine<float, MAX_DELAY>* delayR_;
    int instanceId_; // Which instance from the pool this is using (-1 if not allocated)
    volatile bool delayBuffersAllocated_; // Flag to indicate if buffers are currently allocated

    bool TryAllocateDelayLines();
    void ReleaseDelayLines();
};

} // namespace perspective

#endif // PERSPECTIVE_DELAYEFFECT_H
