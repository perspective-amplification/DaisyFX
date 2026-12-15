// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_RUNTIMING_H
#define PERSPECTIVE_PEDAL_RUNTIMING_H

// Timing of the audio callback and the foreground loop while a sound plays,
// for the processor limits (docs/measurement-check.md, step 7): the
// callback's longest run, how many runs took longer than a block (each one
// a block whose output came late, so a click or dropout), and the longest
// pass of the foreground loop, which knobs, the display and the control
// link wait on. Times are in System::GetTick() ticks; differences survive
// the 32-bit counter wrapping. Pure, so the host tests can run it.
//
// The audio callback calls RecordCallback() and is the only writer of the
// callback fields (aligned 32-bit stores); the foreground reads them and
// calls Reset() between sounds, which may race a callback and lose one
// count, as the existing maximum always could.

#include <cstdint>

namespace perspective {

struct RunTiming {
    // Set before audio starts: a block's length in ticks; 0 counts nothing
    uint32_t blockTicks = 0;

    volatile uint32_t callbackMaxTicks = 0;
    volatile uint32_t overBlock = 0;

    uint32_t loopMaxTicks = 0;
    uint32_t loopStartTick = 0;
    bool loopStarted = false;

    // From the audio callback, with how long it ran
    void RecordCallback(uint32_t elapsed) {
        if (elapsed > callbackMaxTicks) callbackMaxTicks = elapsed;
        if (blockTicks != 0 && elapsed > blockTicks) overBlock = overBlock + 1;
    }

    // At the top of each foreground loop pass, with the time now: the
    // pass before ended here
    void RecordLoop(uint32_t now) {
        if (loopStarted) {
            uint32_t pass = now - loopStartTick;
            if (pass > loopMaxTicks) loopMaxTicks = pass;
        }
        loopStartTick = now;
        loopStarted = true;
    }

    // At a sound change: each sound gets its own figures. The pass under
    // way, which made the change, is not counted.
    void Reset(uint32_t now) {
        callbackMaxTicks = 0;
        overBlock = 0;
        loopMaxTicks = 0;
        loopStartTick = now;
        loopStarted = true;
    }
};

} // namespace perspective

#endif
