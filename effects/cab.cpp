// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "cab.h"

#include <cstring>

namespace perspective {

void Cab::Init(CabSimEffect& filters, Memory& memory) {
    filters_ = &filters;
    convolver_.Init(memory);
}

bool Cab::ReadyToSwitch() {
    const State state = state_.load(std::memory_order_acquire);
    if (state == State::Silent) return true;
    // The callback may end a fade in between the two lines: it fades out from
    // there just the same
    if (state != State::FadingOut) state_.store(State::FadingOut, std::memory_order_release);
    return false;
}

void Cab::Start() {
    fade_ = 0;
    level_ = filters_->LevelGain();
    state_.store(State::FadingIn, std::memory_order_release);
}

void Cab::UseFilters() {
    useIr_ = false;
    filters_->Reset();
    Start();
}

bool Cab::UseIr(const float* samples, size_t count) {
    if (!samples || count > CabConvolver::kMaxSamples || !convolver_.SetImpulse(samples, count)) return false;
    useIr_ = true;
    Start();
    return true;
}

void Cab::Process(const float* in, float* out, size_t size) {
    const State state = state_.load(std::memory_order_acquire);
    if (state == State::Silent) {
        std::memset(out, 0, size * sizeof(float));
        return;
    }

    if (useIr_ && size == CabConvolver::kBlock) {
        convolver_.Process(in, out);
        const float target = filters_->LevelGain();
        const float step = (target - level_) / static_cast<float>(size);
        for (size_t i = 0; i < size; i++) {
            level_ += step;
            out[i] *= level_;
        }
        level_ = target;
    } else {
        filters_->Process(in, out, size);
    }

    if (state == State::Playing) return;
    constexpr float kStep = 1.0f / static_cast<float>(kFadeSamples);
    for (size_t i = 0; i < size; i++) {
        if (state == State::FadingIn) {
            if (fade_ < kFadeSamples) fade_++;
        } else if (fade_ > 0) {
            fade_--;
        }
        out[i] *= static_cast<float>(fade_) * kStep;
    }
    if (state == State::FadingIn && fade_ == kFadeSamples) state_.store(State::Playing, std::memory_order_release);
    if (state == State::FadingOut && fade_ == 0) state_.store(State::Silent, std::memory_order_release);
}

} // namespace perspective
