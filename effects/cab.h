// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CAB_H
#define PERSPECTIVE_CAB_H

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "cabconvolver.h"
#include "cabsimeffect.h"

namespace perspective {

// The amp build's cabinet: the filters (CabSimEffect) or an impulse response
// (CabConvolver), one at a time, with the filters' level setting on both.
//
// To switch without a click, the audio callback fades the cab out, the
// foreground changes what it plays while it is silent, and the callback fades
// it in again. The callback touches neither the convolver nor the filters
// while silent, so the foreground can work on them without holding it off.
class Cab {
public:
    using Memory = CabConvolver::Memory<CabConvolver::kMaxSamples>;
    // One fade: 5 ms at 48 kHz. A switch is two and the time to set up
    static constexpr size_t kFadeSamples = 240;

    // Silent until UseFilters() or UseIr(). Both must outlive this. memory
    // belongs in the processor's own RAM: all of it is read on every block
    void Init(CabSimEffect& filters, Memory& memory);

    // Foreground: true once the cab is silent and may be switched. Until
    // then each call asks for the fade; call it again later
    bool ReadyToSwitch();
    // Only when ReadyToSwitch(): what to play from now on. UseIr() is false,
    // and still silent, if the samples do not fit
    void UseFilters();
    bool UseIr(const float* samples, size_t count);

    // Audio callback; in and out may be the same. An IR needs blocks of
    // CabConvolver::kBlock, the pedal's; others get the filters
    void Process(const float* in, float* out, size_t size);

private:
    enum class State : uint8_t { Silent, FadingIn, Playing, FadingOut };

    void Start();

    CabSimEffect* filters_ = nullptr;
    CabConvolver convolver_;
    std::atomic<State> state_{State::Silent};
    bool useIr_ = false;   // Changed only while silent, as is what follows
    // Samples into the fade, up to kFadeSamples when playing: whole numbers, so
    // it ends exactly
    size_t fade_ = 0;
    float level_ = 1.0f;   // The IR's level, followed so a change does not click
};

} // namespace perspective

#endif // PERSPECTIVE_CAB_H
