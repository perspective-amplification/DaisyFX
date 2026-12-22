// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_SVFILTER_H
#define PERSPECTIVE_SVFILTER_H

#include <cmath>

namespace perspective {

// A second-order state variable filter, discretised with the trapezoidal
// rule: the same responses as Biquad's designs, but its state is the two
// integrators' own values, which mean the same whatever the design. So it can
// be redesigned while it plays without the bursts a biquad gives, which makes
// it the one to use where a control sweeps the frequency.
// The form is Andrew Simper's ("Linear Trapezoidal Integrated SVF", Cytomic).
class SvFilter {
public:
    // Every response is of one design, mixed from the input and two states
    struct Design {
        float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;  // The integrators
        float m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;  // The mix: input, band, low
    };

    static Design Lowpass(float freq, float q, float sampleRate) {
        return Make(Warp(freq, sampleRate), 1.0f / q, 0.0f, 0.0f, 1.0f);
    }

    static Design Highpass(float freq, float q, float sampleRate) {
        const float k = 1.0f / q;
        return Make(Warp(freq, sampleRate), k, 1.0f, -k, -1.0f);
    }

    // 0 dB at its centre, whatever q is
    static Design Bandpass(float freq, float q, float sampleRate) {
        const float k = 1.0f / q;
        return Make(Warp(freq, sampleRate), k, 0.0f, k, 0.0f);
    }

    static Design Notch(float freq, float q, float sampleRate) {
        const float k = 1.0f / q;
        return Make(Warp(freq, sampleRate), k, 1.0f, -k, 0.0f);
    }

    static Design Peaking(float freq, float q, float gain_db, float sampleRate) {
        const float A = std::powf(10.0f, gain_db / 40.0f);
        const float k = 1.0f / (q * A);
        return Make(Warp(freq, sampleRate), k, 1.0f, k * (A * A - 1.0f), 0.0f);
    }

    static Design LowShelf(float freq, float slope, float gain_db, float sampleRate) {
        const float A = std::powf(10.0f, gain_db / 40.0f);
        const float k = ShelfK(A, slope);
        return Make(Warp(freq, sampleRate) / std::sqrtf(A), k, 1.0f, k * (A - 1.0f), A * A - 1.0f);
    }

    static Design HighShelf(float freq, float slope, float gain_db, float sampleRate) {
        const float A = std::powf(10.0f, gain_db / 40.0f);
        const float k = ShelfK(A, slope);
        return Make(Warp(freq, sampleRate) * std::sqrtf(A), k, A * A, k * (1.0f - A) * A, 1.0f - A * A);
    }

    void Reset() {
        s1_ = 0.0f;
        s2_ = 0.0f;
    }

    // Turns down what the filter is ringing with
    void Scale(float gain) {
        s1_ *= gain;
        s2_ *= gain;
    }

    inline float Process(const Design& d, float x) {
        const float v3 = x - s2_;
        const float band = d.a1 * s1_ + d.a2 * v3;
        const float low = s2_ + d.a2 * s1_ + d.a3 * v3;
        s1_ = 2.0f * band - s1_;
        s2_ = 2.0f * low - s2_;
        return d.m0 * x + d.m1 * band + d.m2 * low;
    }

private:
    static float Warp(float freq, float sampleRate) {
        // Below Nyquist, where the tangent goes to infinity
        const float limit = sampleRate * 0.49f;
        return std::tanf(3.14159265358979f * (freq < limit ? freq : limit) / sampleRate);
    }

    // The damping of a shelf of this slope, as Biquad's shelves have it
    static float ShelfK(float A, float slope) {
        return std::sqrtf((A + 1.0f / A) * (1.0f / slope - 1.0f) + 2.0f);
    }

    static Design Make(float g, float k, float m0, float m1, float m2) {
        Design d;
        d.a1 = 1.0f / (1.0f + g * (g + k));
        d.a2 = g * d.a1;
        d.a3 = g * d.a2;
        d.m0 = m0;
        d.m1 = m1;
        d.m2 = m2;
        return d;
    }

    float s1_ = 0.0f;
    float s2_ = 0.0f;
};

} // namespace perspective

#endif // PERSPECTIVE_SVFILTER_H
