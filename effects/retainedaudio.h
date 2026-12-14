// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_RETAINEDAUDIO_H
#define PERSPECTIVE_RETAINEDAUDIO_H

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace perspective {

// The audio an effect keeps between selections: the sample arrays of its
// delay lines and reverb tank, claimed at Init() and kept for the instance's
// lifetime (instancepool.h). An effect that has been left still holds what it
// last played, and would play it out when selected again, however long ago
// that was. So once it is left its retained audio is stale, and the
// foreground clears it a piece at a time (Effect::ClearStaleAudio()); if it is
// selected again first, the rest is cleared then, while the audio passes
// through dry (docs/design/audio-and-effects.md#leaving-an-effect).
//
// Only the samples are listed, never a DSP object's other members (its write
// position, delay time, pointers into its buffer), which stay as they are.
// Foreground only, and only while the effect is not the current one: the
// audio callback must not be processing it.
class RetainedAudio {
public:
    static constexpr size_t kMaxRegions = 3;  // Kept small: one per effect instance, on the heap

    // Lists a region of samples, at Init(). Returns false, and lists nothing,
    // if kMaxRegions are already listed.
    bool Add(void* start, size_t bytes) {
        if (!start || bytes == 0) return true;
        if (count_ >= kMaxRegions) return false;
        regions_[count_++] = {static_cast<uint8_t*>(start), bytes};
        return true;
    }

    // The effect was left: everything listed is to be cleared, from the start
    void MarkStale() {
        region_ = 0;
        offset_ = 0;
        stale_  = count_ > 0;
    }

    // Bytes still to clear; 0 when nothing is stale
    size_t StaleBytes() const {
        if (!stale_) return 0;
        size_t bytes = regions_[region_].bytes - offset_;
        for (size_t r = region_ + 1; r < count_; ++r) bytes += regions_[r].bytes;
        return bytes;
    }

    // Clears up to budget bytes, continuing where the last call stopped.
    // Returns the bytes cleared.
    size_t Clear(size_t budget) {
        size_t cleared = 0;
        while (stale_ && cleared < budget) {
            Region& r      = regions_[region_];
            size_t  piece  = r.bytes - offset_;
            if (piece > budget - cleared) piece = budget - cleared;
            std::memset(r.start + offset_, 0, piece);
            cleared += piece;
            offset_ += piece;
            if (offset_ == r.bytes) {
                offset_ = 0;
                if (++region_ == count_) {
                    region_ = 0;
                    stale_  = false;
                }
            }
        }
        return cleared;
    }

    size_t RegionCount() const { return count_; }
    size_t TotalBytes() const {
        size_t bytes = 0;
        for (size_t r = 0; r < count_; ++r) bytes += regions_[r].bytes;
        return bytes;
    }

private:
    struct Region {
        uint8_t* start;
        size_t   bytes;
    };
    Region regions_[kMaxRegions] = {};
    size_t count_  = 0;
    size_t region_ = 0;   // The region being cleared
    size_t offset_ = 0;   // Bytes of it already cleared
    bool   stale_  = false;
};

// The sample array of a daisysp::DelayLine, which is its last member, after
// frac_, write_ptr_ and delay_ (dependencies/DaisySP/Source/Utility/
// delayline.h). The members are private, so the layout is mirrored here and
// checked against the class's size; a DaisySP update that changes the class
// fails this check rather than clearing the wrong bytes.
template <typename Line, typename T, size_t N>
struct DelayLineLayout {
    struct Mirror {
        float  frac;
        size_t writePtr;
        size_t delay;
        T      line[N];
    };
    static_assert(sizeof(Line) == sizeof(Mirror), "DelayLine layout changed: update retainedaudio.h");
    static constexpr size_t kSamplesOffset = offsetof(Mirror, line);
    static constexpr size_t kSamplesBytes  = sizeof(T) * N;
};

// Lists a DelayLine's samples
template <template <typename, size_t> class Line, typename T, size_t N>
bool AddDelayLine(RetainedAudio& retained, Line<T, N>& line) {
    using Layout = DelayLineLayout<Line<T, N>, T, N>;
    return retained.Add(reinterpret_cast<uint8_t*>(&line) + Layout::kSamplesOffset, Layout::kSamplesBytes);
}

} // namespace perspective

#endif // PERSPECTIVE_RETAINEDAUDIO_H
