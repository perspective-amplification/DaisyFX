// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "cabconvolver.h"

#include <algorithm>
#include <cstring>

namespace perspective {

namespace {

// sum += a * b, for two packed spectra
void MultiplyAdd(const float* __restrict a, const float* __restrict b, float* __restrict sum) {
    // The two ends are real numbers
    const float dc = sum[0] + a[0] * b[0];
    const float top = sum[1] + a[1] * b[1];
    for (size_t k = 0; k < CabConvolver::kFft; k += 2) {
        const float ar = a[k], ai = a[k + 1], br = b[k], bi = b[k + 1];
        sum[k] += ar * br - ai * bi;
        sum[k + 1] += ar * bi + ai * br;
    }
    sum[0] = dc;
    sum[1] = top;
}

} // namespace

bool CabConvolver::Init(Spectrum* impulse, Spectrum* history, size_t maxPartitions) {
    impulse_ = impulse;
    history_ = history;
    maxPartitions_ = maxPartitions;
    partitions_ = 0;
    std::memset(impulse_, 0, maxPartitions_ * sizeof(Spectrum));
    // Named by size, so only this size's tables are linked
    const bool ok = arm_rfft_fast_init_128_f32(&fft_) == ARM_MATH_SUCCESS;
    if (!ok) maxPartitions_ = 0;
    Clear();
    return ok;
}

bool CabConvolver::SetImpulse(const float* samples, size_t count) {
    const size_t partitions = PartitionsFor(count);
    if (count == 0 || partitions > maxPartitions_) return false;
    for (size_t p = 0; p < partitions; p++) {
        const size_t start = p * kBlock;
        const size_t n = std::min(kBlock, count - start);
        std::memset(work_, 0, sizeof(work_));
        std::memcpy(work_, samples + start, n * sizeof(float));
        arm_rfft_fast_f32(&fft_, work_, impulse_[p], 0);
    }
    partitions_ = partitions;
    Clear();
    return true;
}

void CabConvolver::Clear() {
    if (history_) std::memset(history_, 0, maxPartitions_ * sizeof(Spectrum));
    std::memset(input_, 0, sizeof(input_));
    newest_ = 0;
}

void CabConvolver::Process(const float* in, float* out) {
    if (partitions_ == 0) {
        std::memset(out, 0, kBlock * sizeof(float));
        return;
    }
    std::memmove(input_, input_ + kBlock, (kFft - kBlock) * sizeof(float));
    std::memcpy(input_ + kFft - kBlock, in, kBlock * sizeof(float));

    // The FFT writes over its input
    newest_ = newest_ == 0 ? partitions_ - 1 : newest_ - 1;
    std::memcpy(work_, input_, sizeof(work_));
    arm_rfft_fast_f32(&fft_, work_, history_[newest_], 0);

    // Piece p of the IR meets the input p blocks old
    std::memset(sum_, 0, sizeof(sum_));
    const size_t untilWrap = partitions_ - newest_;
    for (size_t p = 0; p < untilWrap; p++) MultiplyAdd(impulse_[p], history_[newest_ + p], sum_);
    for (size_t p = untilWrap; p < partitions_; p++) MultiplyAdd(impulse_[p], history_[p - untilWrap], sum_);

    // Only the last block of the result is free of wrap-round
    arm_rfft_fast_f32(&fft_, sum_, work_, 1);
    std::memcpy(out, work_ + kFft - kBlock, kBlock * sizeof(float));
}

} // namespace perspective
