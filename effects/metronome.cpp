// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "metronome.h"

#include <cmath>

using namespace perspective;

void Metronome::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    drum_.Init(sampleRate);
    drum_.SetFreq(60.0f);  // Low bass frequency
    drum_.SetTone(0.5f);
    drum_.SetDecay(0.3f);
    drum_.SetAccent(1.0f);

    snare_.Init(sampleRate);
    snare_.SetFreq(180.0f);
    snare_.SetTone(0.7f);
    snare_.SetDecay(0.18f);
    snare_.SetAccent(0.8f);
    snare_.SetSnappy(1.0f);  // Full snare

    hiHat_.Init(sampleRate);
    hiHat_.SetFreq(8000.0f);
    hiHat_.SetTone(0.8f);
    hiHat_.SetDecay(0.85f);
    hiHat_.SetAccent(0.8f);
    hiHat_.SetNoisiness(0.9f);
    hiHat_.SetSustain(false);

    samplesUntilNextBeat_ = 0.0f;
}

float Metronome::Process(float bpm, bool audible) {
    const int mode = CurrentMetronomeMode();

    samplesUntilNextBeat_ -= 1.0f;
    if (samplesUntilNextBeat_ <= 0.0f) {
        if (audible) {
            switch (mode) {
                case 1: // Snare
                    snare_.Trig();
                    break;
                case 2: // High
                    hiHat_.Trig();
                    break;
                case 3: // Click
                    clickEnv_ = 1.0f;
                    clickDecay_ = 0.0f;
                    break;
                case 0: // Bass
                default:
                    drum_.Trig();
                    break;
            }
        }
        samplesUntilNextBeat_ = sampleRate_ * (60.0f / bpm);  // A quarter note
        pulse_ = 1.0f;
    }
    pulse_ = std::fmax(0.0f, pulse_ - 1.0f / (sampleRate_ * kPulseSeconds));

    if (!audible) return 0.0f;

    float out = 0.0f;
    switch (mode) {
        case 1: // Snare
            out = snare_.Process();
            break;
        case 2: // High
            out = hiHat_.Process();
            break;
        case 3: // Click: a short pulse
            if (clickEnv_ > 0.0001f) {
                out = clickEnv_;
                clickDecay_ += 1.0f / (sampleRate_ * kClickSeconds);
                clickEnv_ = std::fmax(0.0f, 1.0f - clickDecay_);
            }
            break;
        case 0: // Bass
        default:
            out = drum_.Process();
            break;
    }
    return out * level_;
}
