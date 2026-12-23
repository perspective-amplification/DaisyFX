// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_FILTEREFFECT_H
#define PERSPECTIVE_FILTEREFFECT_H

#include "effect.h"
#include "svfilter.h"

namespace perspective {

// One filter of a chosen type: a building block for chains, for example to
// keep the lows out of a wet path or to feed a drive only the highs. Runs at
// base rate, as it generates no harmonics.
class FilterEffect : public Effect {
public:
    // The order is the Type parameter's: changing it, or the list, changes
    // what saved values mean and needs a new schema version.
    enum Type { HIGH_PASS = 0, LOW_PASS, BAND_PASS, NOTCH, PEAK, LOW_SHELF, HIGH_SHELF, TYPE_COUNT };

    FilterEffect();
    ~FilterEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;
    // Nothing to clear later, but what the filters hold would start a later
    // selection with a click, loud if a drive follows
    void MarkAudioStale() override {
        for (Channel& c : channels_) {
            c.first.Reset();
            c.second.Reset();
        }
    }

private:
    enum ParamIndex {
        kParamType = 0,
        kParamFreq,
        kParamResonance,  // Not for the shelves
        kParamGain,       // The peak and shelves only
        kParamSlope       // High-pass and low-pass only
    };

    // Per-channel filter state: [0] is mono / left, [1] is right
    struct Channel {
        SvFilter first;
        SvFilter second;  // Only for 24 dB an octave
    };

    Channel channels_[2];

    void ProcessChannel(Channel& channel, const float* in, float* out, size_t size);

    SvFilter::Design first_;
    SvFilter::Design second_;

    // What the filters are designed for, so Update() can skip what did not move
    int type_;
    float freq_;
    float resonance_;
    float gain_db_;
    bool steep_;  // Two sections: 24 dB an octave
};

} // namespace perspective

#endif // PERSPECTIVE_FILTEREFFECT_H
