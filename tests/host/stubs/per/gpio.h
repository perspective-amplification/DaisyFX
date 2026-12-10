// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Stand-in for libDaisy's GPIO in host tests: every pin reads the level a
// test sets.
#ifndef PERSPECTIVE_TESTS_STUB_PER_GPIO_H
#define PERSPECTIVE_TESTS_STUB_PER_GPIO_H

namespace daisy {

struct Pin {};

class GPIO {
public:
    enum class Mode { INPUT };
    enum class Pull { NOPULL, PULLUP, PULLDOWN };
    static inline bool level = true;  // High: an inverted switch at rest
    void Init(Pin, Mode, Pull) {}
    bool Read() const { return level; }
};

} // namespace daisy

#endif // PERSPECTIVE_TESTS_STUB_PER_GPIO_H
