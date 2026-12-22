// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CABCONVOLVER_H
#define PERSPECTIVE_CABCONVOLVER_H

#include <cstddef>

#include "arm_math.h"

namespace perspective {

// Convolves one channel with a cabinet's impulse response (IR), a block at a
// time and with no added delay (roadmap, "Cab impulse responses").
//
// Uniformly partitioned overlap-save: the IR is cut into pieces of one block,
// each kept as the spectrum of a 128-point FFT. Each block of input is
// transformed once, multiplied by every piece against the block of input as
// many blocks old, and the sum transformed back once. So a longer IR adds
// only multiplications, and all of its spectra are read on every block: they
// belong in fast memory, which the caller chooses.
//
// SetImpulse() must not run while Process() can (it is not for the audio
// callback). Process() allocates nothing.
class CabConvolver {
public:
    static constexpr size_t kBlock = 48;
    static constexpr size_t kFft = 128;  // At least two blocks, less one
    static constexpr size_t kMaxSamples = 2048;

    static constexpr size_t PartitionsFor(size_t samples) { return (samples + kBlock - 1) / kBlock; }

    // CMSIS's packing of a real spectrum: [0] is DC, [1] the highest
    // frequency, then real and imaginary parts
    using Spectrum = float[kFft];

    // For an IR of up to MaxSamples. Not cleared here: Init() does it.
    template <size_t MaxSamples>
    struct Memory {
        static constexpr size_t kPartitions = PartitionsFor(MaxSamples);
        alignas(32) Spectrum impulse[kPartitions];
        alignas(32) Spectrum history[kPartitions];
    };

    template <size_t MaxSamples>
    bool Init(Memory<MaxSamples>& memory) {
        return Init(memory.impulse, memory.history, Memory<MaxSamples>::kPartitions);
    }

    // The IR at the sample rate in use. False, keeping the one before, if it
    // is empty or longer than the memory allows.
    bool SetImpulse(const float* samples, size_t count);

    // Forgets the input so far, so nothing old is played
    void Clear();

    // One block of kBlock samples; in and out may be the same. Silence before
    // Init() and SetImpulse().
    void Process(const float* in, float* out);

    size_t Partitions() const { return partitions_; }

private:
    bool Init(Spectrum* impulse, Spectrum* history, size_t maxPartitions);

    arm_rfft_fast_instance_f32 fft_ = {};
    Spectrum* impulse_ = nullptr;
    Spectrum* history_ = nullptr;
    size_t maxPartitions_ = 0;
    size_t partitions_ = 0;
    size_t newest_ = 0;  // Where the latest input's spectrum is in history_

    float input_[kFft] = {};  // The last kFft samples of input
    float work_[kFft] = {};
    float sum_[kFft] = {};
};

} // namespace perspective

#endif // PERSPECTIVE_CABCONVOLVER_H
