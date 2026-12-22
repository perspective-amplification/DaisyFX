// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_CABIRTEST_H
#define PERSPECTIVE_PEDAL_CABIRTEST_H

// The cab IR test build only (make PLATFORM=amp CAB_IR_TEST=1): measures what
// convolving with a cabinet's impulse response costs on the pedal
// (docs/measurement-check.md, step 9). Never released, and nothing here is in
// the normal firmware.
//
// At startup it times the convolver for two lengths in three memories. Then
// it plays the longest in the cab simulator's place, with an IR made from the
// simulator's own filters, so the DI should sound as it does with them.

#include <cstddef>
#include <cstdint>

#include "../effects/cabconvolver.h"

namespace perspective {

class CabSimEffect;

class CabIrTest {
public:
    // Before audio starts, with the cab settings applied
    void Init(CabSimEffect& cab, uint32_t ticksPerUs);

    // The cab's channel, from the audio callback, timing itself. False if it
    // cannot run (a block of another size, or no Init()): use the filters.
    bool Process(const float* in, float* out, size_t size);

    // From the main loop: the start-up figures, each time the log level is
    // set to Debug, as EffectBuilder::LogCosts() does
    void LogCosts(bool debug, uint32_t nowMs);

    // At a sound change: what it took while the sound before played
    void LogPlay(const char* sound);
    void ResetPlay();

private:
    struct Result {
        const char* memory = "";
        uint16_t samples = 0;
        uint32_t meanTicks = 0;
        uint32_t maxTicks = 0;
    };

    void Measure(CabConvolver& convolver, const char* memory, size_t samples);

    CabConvolver player_;
    volatile bool ready_ = false;
    uint32_t ticksPerUs_ = 1;
    Result results_[6];
    size_t resultCount_ = 0;
    size_t line_ = 0;
    uint32_t lastLogMs_ = 0;

    // Written by the audio callback; ResetPlay() may race it and lose one
    volatile uint32_t playMax_ = 0;
    volatile uint32_t playSum_ = 0;
    volatile uint32_t playBlocks_ = 0;
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_CABIRTEST_H
