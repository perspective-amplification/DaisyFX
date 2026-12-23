// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_METRONOME_H
#define PERSPECTIVE_METRONOME_H

#include "daisysp.h"

namespace perspective {

// The metronome sound chosen in the settings: 0 bass, 1 snare, 2 high,
// 3 click. Defined with Perspective (perspective.cpp); host tests define
// their own, so tempo effects build without the application.
int CurrentMetronomeMode();

// The metronome's sounds and the beat they and the tempo LED follow. An
// effect in tempo mode has one, and so does a chain with a tempo control and
// no such effect. Runs in the audio callback; nothing here allocates.
class Metronome {
public:
    void Init(float sampleRate);
    void SetLevel(float level) { level_ = level; }

    // The next sample of the click. The beat runs whether or not it is heard,
    // as the LED follows it.
    float Process(float bpm, bool audible);

    // Off the beat altogether: the LED goes dark
    void Silence() { pulse_ = 0.0f; }

    float GetPulseBrightness() const { return pulse_; }

private:
    static constexpr float kPulseSeconds = 0.12f;
    static constexpr float kClickSeconds = 0.02f;

    daisysp::AnalogBassDrum drum_;
    daisysp::AnalogSnareDrum snare_;
    daisysp::HiHat<> hiHat_;
    float sampleRate_ = 48000.0f;
    float level_ = 0.7f;
    float samplesUntilNextBeat_ = 0.0f;
    float pulse_ = 0.0f;
    float clickEnv_ = 0.0f;
    float clickDecay_ = 0.0f;
};

} // namespace perspective

#endif // PERSPECTIVE_METRONOME_H
