// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the play timing (pedal/runtiming.h), which the measurement
// check's step 7 reads from the Timing: lines: the callback's longest run,
// the runs longer than a block, and the foreground loop's longest pass, each
// started again at a sound change and surviving the tick counter wrapping;
// and the CPU levels (configlimits.h) of the normal build. Build and run on a
// PC from the repository root, for example:
//   g++ -std=c++20 -I. tests/host/timingtests.cpp -o timingtests && ./timingtests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. tests\host\timingtests.cpp /Fe:timingtests.exe && timingtests.exe
// Add /DPERSPECTIVE_CPU_LIMIT_TEST (-DPERSPECTIVE_CPU_LIMIT_TEST) to check
// the test build's levels instead.

#include <cstdint>
#include <cstdio>

#include "configlimits.h"
#include "pedal/runtiming.h"

using namespace perspective;

namespace {

int g_failures = 0;
int g_checks   = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(cond)) {                                                       \
            g_failures++;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

void TestCallback() {
    RunTiming t;
    t.blockTicks = 1000;
    t.RecordCallback(400);
    t.RecordCallback(900);
    t.RecordCallback(1000);  // A whole block, not over it
    CHECK(t.callbackMaxTicks == 1000);
    CHECK(t.overBlock == 0);
    t.RecordCallback(1001);
    t.RecordCallback(1500);
    t.RecordCallback(200);
    CHECK(t.callbackMaxTicks == 1500);
    CHECK(t.overBlock == 2);

    // Before the block is known, nothing is counted over it
    RunTiming unknown;
    unknown.RecordCallback(5000);
    CHECK(unknown.callbackMaxTicks == 5000);
    CHECK(unknown.overBlock == 0);
}

void TestLoop() {
    RunTiming t;
    t.RecordLoop(100);  // The first pass starts: nothing to measure yet
    CHECK(t.loopMaxTicks == 0);
    t.RecordLoop(150);
    t.RecordLoop(450);
    t.RecordLoop(460);
    CHECK(t.loopMaxTicks == 300);

    // The counter wraps between passes
    RunTiming w;
    w.RecordLoop(0xFFFFFF00u);
    w.RecordLoop(0x00000040u);
    CHECK(w.loopMaxTicks == 0x140u);
}

void TestReset() {
    RunTiming t;
    t.blockTicks = 1000;
    t.RecordLoop(0);
    t.RecordCallback(1200);
    t.RecordLoop(5000);  // A long pass before the sound changes
    CHECK(t.loopMaxTicks == 5000);
    CHECK(t.overBlock == 1);

    // The change happens late in a pass; that pass is not the new sound's
    t.Reset(9000);
    CHECK(t.callbackMaxTicks == 0);
    CHECK(t.overBlock == 0);
    CHECK(t.loopMaxTicks == 0);
    CHECK(t.blockTicks == 1000);
    t.RecordLoop(9100);
    CHECK(t.loopMaxTicks == 100);
}

void TestLevels() {
#if defined(PERSPECTIVE_CPU_LIMIT_TEST)
    CHECK(limits::kRefusePerMille == 960);
    CHECK(limits::kKeepPerMille == 960);
    CHECK(limits::CheckChainCpu(950, true) == limits::CpuCheck::Warn);
    CHECK(limits::CheckChainCpu(960, true) == limits::CpuCheck::LeftOut);
    CHECK(limits::CheckChainCpu(960, false) == limits::CpuCheck::LeftOut);
#elif defined(PERSPECTIVE_PLATFORM_AMP)
    // Room kept for the cab's impulse response (protocol version 23)
    CHECK(limits::kWarnPerMille == 570);
    CHECK(limits::kRefusePerMille == 720);
    CHECK(limits::kKeepPerMille == 790);
    CHECK(limits::CheckChainCpu(720, true) == limits::CpuCheck::LeftOut);
    CHECK(limits::CheckChainCpu(720, false) == limits::CpuCheck::KeptOverRefuse);
#else
    CHECK(limits::kWarnPerMille == 700);
    CHECK(limits::kRefusePerMille == 850);
    CHECK(limits::kKeepPerMille == 920);
    CHECK(limits::CheckChainCpu(849, true) == limits::CpuCheck::Warn);
    CHECK(limits::CheckChainCpu(850, true) == limits::CpuCheck::LeftOut);
    CHECK(limits::CheckChainCpu(850, false) == limits::CpuCheck::KeptOverRefuse);
#endif
    CHECK(limits::kKeepPerMille >= limits::kRefusePerMille);
    CHECK(limits::kRefusePerMille > limits::kWarnPerMille);
}

} // namespace

int main() {
    TestCallback();
    TestLoop();
    TestReset();
    TestLevels();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
