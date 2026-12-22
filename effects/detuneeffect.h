// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_DETUNEEFFECT_H
#define PERSPECTIVE_DETUNEEFFECT_H

#include "effect.h"
#include "retainedaudio.h"

namespace perspective {

// A steady shift of a few cents with a short delay: the still thickening of a
// studio detune, where a chorus moves. One tap reads a short delay line,
// sliding slowly towards the newest sample (sharp) or away from it (flat).
// When it has slid across its window it jumps back, fading from the old place
// to the new, so the delay varies by up to half the window around the one
// set. At 0 cents it is a plain delay.
class DetuneEffect : public Effect {
public:
    // Line length in samples, a power of two; the lines are in external RAM
    static constexpr int kLineSamples = 4096;

    DetuneEffect();
    ~DetuneEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;
    // Retained audio (retainedaudio.h), cleared once the effect is left
    void MarkAudioStale() override { retained_.MarkStale(); }
    size_t StaleAudioBytes() const override { return retained_.StaleBytes(); }
    size_t ClearStaleAudio(size_t budget) override { return retained_.Clear(budget); }

private:
    enum ParamIndex {
        kParamMix = 0,
        kParamCents,
        kParamDelayMs,
        kParamSides
    };

    // A delay in samples. The fraction is apart, as a slide of a thousandth of
    // a sample is lost in a float that holds the whole delay
    struct Tap {
        int whole = 0;
        float part = 0.0f;  // 0 to under 1

        void Slide(float by) {
            part += by;
            if (part >= 1.0f) {
                part -= 1.0f;
                whole++;
            } else if (part < 0.0f) {
                part += 1.0f;
                whole--;
                if (part >= 1.0f) {  // A tiny negative rounds up to 1
                    part = 0.0f;
                    whole++;
                }
            }
        }
        bool operator==(const Tap& other) const { return whole == other.whole && part == other.part; }
    };

    // Per-channel state: [0] is mono / left, [1] is right
    struct Channel {
        float* line = nullptr;  // External RAM, claimed in Init(); nullptr if none was free
        Tap tap;                // Where it reads, and fades from while it jumps
        Tap next;               // Where it is jumping to
        int fade = 0;           // Samples of the jump left; 0 when not jumping
        float slide = 0.0f;     // Samples of delay a sample: under 0 is sharp
    };

    float Read(const float* line, const Tap& tap) const;
    float ProcessSample(Channel& channel, float in);
    void StartJump(Channel& channel, const Tap& to) const;

    RetainedAudio retained_;  // The samples it keeps between selections
    Channel channels_[2];
    int write_ = 0;

    // Set by Update()
    float cents_ = 1e9f;
    float delayMs_ = -1.0f;
    int centre_ = 0;     // The delay set, in samples
    int nearest_ = 0;    // The window the taps slide across
    int farthest_ = 0;
    bool opposite_ = true;
};

} // namespace perspective

#endif // PERSPECTIVE_DETUNEEFFECT_H
