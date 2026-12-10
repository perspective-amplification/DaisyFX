// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for footswitch and encoder-button debouncing (ui/switch.cpp):
// a press or release is accepted once the input has read the same for
// Switch::kDebounceMs, however often Process() runs, and contact bounce
// raises no extra edges. tests/host/stubs stands in for libDaisy, with a pin
// and clock the tests set. Build and run on a PC, for example:
//   g++ -std=c++20 -I. -Itests/host/stubs tests/host/switchtests.cpp ui/switch.cpp -o switchtests && ./switchtests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\switchtests.cpp ui\switch.cpp /Fe:switchtests.exe && switchtests.exe

#include <cstdio>
#include <initializer_list>

#include "ui/switch.h"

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

struct Edges {
    int rising  = 0;
    int falling = 0;
};

// Runs Process() passesPerMs times a millisecond for ms milliseconds with the
// switch pressed or not (the pin reads low when pressed: inverted polarity)
void Run(Switch& sw, bool pressed, uint32_t ms, int passesPerMs, Edges& edges) {
    daisy::GPIO::level = !pressed;
    for (uint32_t t = 0; t < ms; t++) {
        for (int i = 0; i < passesPerMs; i++) {
            sw.Process();
            edges.rising += sw.RisingEdge() ? 1 : 0;
            edges.falling += sw.FallingEdge() ? 1 : 0;
        }
        daisy::System::now++;
    }
}

Switch Fresh() {
    daisy::System::now = 1000;
    daisy::GPIO::level = true;
    Switch sw;
    sw.Init(daisy::Pin{}, 1000.0f, Switch::TYPE_MOMENTARY, Switch::POLARITY_INVERTED);
    return sw;
}

void TestCleanPress() {
    // The loop's speed makes no difference: once a millisecond, or 200 times
    for (int passes : {1, 200}) {
        Switch sw = Fresh();
        Edges e;
        Run(sw, false, 50, passes, e);
        CHECK(e.rising == 0 && e.falling == 0 && !sw.IsDown());

        Run(sw, true, Switch::kDebounceMs, passes, e);
        CHECK(e.rising == 0);  // Not yet settled for long enough
        Run(sw, true, 2, passes, e);
        CHECK(e.rising == 1 && sw.IsDown() && sw.Pressed());

        Run(sw, true, 1000, passes, e);
        CHECK(e.rising == 1);
        CHECK(sw.TimeHeld() >= 1000);  // From when the input settled pressed

        Run(sw, false, Switch::kDebounceMs + 2, passes, e);
        CHECK(e.falling == 1 && !sw.IsDown() && !sw.Pressed());
        CHECK(sw.TimeHeld() == 0);
    }
}

void TestBounce() {
    // Contacts bouncing for 8 ms on press and on release: one press, one release
    for (int passes : {1, 200}) {
        Switch sw = Fresh();
        Edges e;
        for (int i = 0; i < 4; i++) {
            Run(sw, true, 1, passes, e);
            Run(sw, false, 1, passes, e);
        }
        Run(sw, true, 100, passes, e);
        for (int i = 0; i < 4; i++) {
            Run(sw, false, 1, passes, e);
            Run(sw, true, 1, passes, e);
        }
        Run(sw, false, 100, passes, e);
        CHECK(e.rising == 1 && e.falling == 1);
    }
}

void TestShortGlitchIgnored() {
    // A blip shorter than the debounce time is not a press
    Switch sw = Fresh();
    Edges e;
    Run(sw, true, Switch::kDebounceMs - 5, 50, e);
    Run(sw, false, 100, 50, e);
    CHECK(e.rising == 0 && e.falling == 0);
}

void TestShortPress() {
    // A quick tap, 60 ms down, is still one press and one release
    Switch sw = Fresh();
    Edges e;
    Run(sw, true, 60, 50, e);
    Run(sw, false, 60, 50, e);
    CHECK(e.rising == 1 && e.falling == 1);
}

void TestClockWraps() {
    Switch sw = Fresh();
    daisy::System::now = 0xFFFFFFF0u;
    Edges e;
    Run(sw, false, 5, 10, e);
    Run(sw, true, Switch::kDebounceMs + 10, 10, e);  // Passes through 0
    CHECK(e.rising == 1);
}

} // namespace

int main() {
    TestCleanPress();
    TestBounce();
    TestShortGlitchIgnored();
    TestShortPress();
    TestClockWraps();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
