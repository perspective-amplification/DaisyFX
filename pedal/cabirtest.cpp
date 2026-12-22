// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "cabirtest.h"

#include <memory>
#include <new>

#include "daisy_seed.h"

#include "../core/link/log.h"
#include "../effects/cabsimeffect.h"

using daisy::System;

namespace perspective {

namespace {

constexpr size_t kLong = CabConvolver::kMaxSamples;
constexpr size_t kShort = 1024;
constexpr size_t kBlock = CabConvolver::kBlock;

using Memory = CabConvolver::Memory<kLong>;

// The processor's own memory (.bss), which needs no cache, and external RAM.
// The third, the heap's (RAM_D2), is only borrowed while measuring.
Memory g_fast;
Memory DSY_SDRAM_BSS g_external;
float DSY_SDRAM_BSS g_impulse[kLong + kBlock];

// Tenths of a microsecond
unsigned Tenths(uint32_t ticks, uint32_t ticksPerUs) {
    return static_cast<unsigned>(static_cast<uint64_t>(ticks) * 10u / ticksPerUs);
}

} // namespace

void CabIrTest::Measure(CabConvolver& convolver, const char* memory, size_t samples) {
    if (resultCount_ >= sizeof(results_) / sizeof(results_[0])) return;
    if (!convolver.SetImpulse(g_impulse, samples)) return;

    // Noise, not silence. Once through first, so the history is full; then
    // the caches hold only what they can of it, as in play.
    constexpr uint32_t kBlocks = 200;
    float in[kBlock], out[kBlock];
    uint32_t noise = 1, sum = 0, longest = 0;
    for (uint32_t b = 0; b < kBlocks + convolver.Partitions(); b++) {
        for (float& v : in) {
            noise = noise * 1664525u + 1013904223u;
            v = static_cast<float>(static_cast<int32_t>(noise)) / 4294967296.0f;
        }
        const uint32_t start = System::GetTick();
        convolver.Process(in, out);
        const uint32_t elapsed = System::GetTick() - start;
        if (b < convolver.Partitions()) continue;
        sum += elapsed;
        if (elapsed > longest) longest = elapsed;
    }
    Result& r = results_[resultCount_++];
    r.memory = memory;
    r.samples = static_cast<uint16_t>(samples);
    r.meanTicks = sum / kBlocks;
    r.maxTicks = longest;
}

void CabIrTest::Init(CabSimEffect& cab, uint32_t ticksPerUs) {
    ticksPerUs_ = ticksPerUs > 0 ? ticksPerUs : 1;

    // The filters' answer to one sample of 1, and then silence through them
    // so that nothing of it is left
    for (float& v : g_impulse) v = 0.0f;
    g_impulse[0] = 1.0f;
    for (size_t pos = 0; pos < kLong + kBlock; pos += kBlock) cab.Process(g_impulse + pos, g_impulse + pos, kBlock);

    CabConvolver convolver;
    if (convolver.Init(g_external)) {
        Measure(convolver, "external RAM", kShort);
        Measure(convolver, "external RAM", kLong);
    }
    if (std::unique_ptr<Memory> heap{new (std::nothrow) Memory}) {
        if (convolver.Init(*heap)) {
            Measure(convolver, "RAM_D2", kShort);
            Measure(convolver, "RAM_D2", kLong);
        }
    }
    if (player_.Init(g_fast)) {
        Measure(player_, "DTCM", kShort);
        Measure(player_, "DTCM", kLong);
        player_.Clear();
        ready_ = player_.Partitions() > 0;
    }
    logging::Warn("Cab IR test build: the DI plays through a %u-sample IR; for measuring, not for playing",
                  static_cast<unsigned>(kLong));
}

bool CabIrTest::Process(const float* in, float* out, size_t size) {
    if (!ready_ || size != kBlock) return false;
    const uint32_t start = System::GetTick();
    player_.Process(in, out);
    const uint32_t elapsed = System::GetTick() - start;
    if (elapsed > playMax_) playMax_ = elapsed;
    // About 40 s of blocks at most, so the sum cannot overflow
    if (playBlocks_ < 40000) {
        playSum_ = playSum_ + elapsed;
        playBlocks_ = playBlocks_ + 1;
    }
    return true;
}

void CabIrTest::LogCosts(bool debug, uint32_t nowMs) {
    if (!debug) {
        line_ = 0;
        return;
    }
    if (line_ >= resultCount_ || nowMs - lastLogMs_ < 20) return;
    lastLogMs_ = nowMs;
    const Result& r = results_[line_++];
    const unsigned mean = Tenths(r.meanTicks, ticksPerUs_), longest = Tenths(r.maxTicks, ticksPerUs_);
    logging::Debug("Cab IR: %u samples in %s: mean %u.%u us, longest %u.%u us of a 1000 us block",
                   static_cast<unsigned>(r.samples), r.memory, mean / 10, mean % 10, longest / 10, longest % 10);
}

void CabIrTest::LogPlay(const char* sound) {
    const uint32_t blocks = playBlocks_;
    if (blocks == 0) return;
    const unsigned mean = Tenths(playSum_ / blocks, ticksPerUs_), longest = Tenths(playMax_, ticksPerUs_);
    logging::Debug("Cab IR: with %s in play: mean %u.%u us, longest %u.%u us", sound, mean / 10, mean % 10,
                   longest / 10, longest % 10);
}

void CabIrTest::ResetPlay() {
    playMax_ = 0;
    playSum_ = 0;
    playBlocks_ = 0;
}

} // namespace perspective
