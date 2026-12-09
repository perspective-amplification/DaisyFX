// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Minimal stand-in for libDaisy's daisy_seed.h, so the parameter and effect
// base classes compile in host tests (tests/host). Provides only what those
// classes use.
#ifndef PERSPECTIVE_TESTS_STUB_DAISY_SEED_H
#define PERSPECTIVE_TESTS_STUB_DAISY_SEED_H

#include <cstdint>

// Effects place their delay pools in SDRAM; on the host it is ordinary memory
#define DSY_SDRAM_BSS

namespace daisy {

struct System {
    static uint32_t GetNow() { return 0; }
};

} // namespace daisy

#endif // PERSPECTIVE_TESTS_STUB_DAISY_SEED_H
