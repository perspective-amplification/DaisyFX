// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Stand-in for libDaisy's System in host tests: the time is whatever a test
// sets, starting at 0.
#ifndef PERSPECTIVE_TESTS_STUB_SYS_SYSTEM_H
#define PERSPECTIVE_TESTS_STUB_SYS_SYSTEM_H

#include <cstdint>

namespace daisy {

struct System {
    static inline uint32_t now = 0;  // Milliseconds
    static uint32_t GetNow() { return now; }
};

} // namespace daisy

#endif // PERSPECTIVE_TESTS_STUB_SYS_SYSTEM_H
