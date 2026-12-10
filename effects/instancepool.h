// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_INSTANCEPOOL_H
#define PERSPECTIVE_INSTANCEPOOL_H

#include <cstddef>
#include <cstring>

namespace perspective {

// Bytes of external RAM claimed by effect instances from their pools, so
// startup can report what each effect costs (EffectBuilder, pedal/effectbuilder.h)
inline size_t& ExternalBytesClaimed() {
    static size_t bytes = 0;
    return bytes;
}

// A fixed number of large DSP objects (delay lines, a reverb, a pitch
// shifter), for effects whose buffers are too big for the heap. Define the
// storage in external RAM:
//
//   static Thing DSY_SDRAM_BSS g_things[kCount];
//   static InstancePool<Thing, kCount> g_pool(g_things);
//
// Each effect instance claims one in Init() and keeps it until it is
// destroyed, so selecting an effect sets nothing up and switching never
// passes audio dry for long (docs/design/architecture.md). Claim() zeroes the
// object first: external RAM is not cleared at startup, and DSP objects whose
// Init() leaves members unset would otherwise start from garbage. The caller
// then calls the object's own Init().
//
// Foreground only, at startup or when an effect is destroyed.
template <typename T, size_t N>
class InstancePool {
public:
    explicit InstancePool(T* storage) : storage_(storage) {}

    // Returns a zeroed object, or nullptr if all N are claimed
    T* Claim() {
        for (size_t i = 0; i < N; ++i) {
            if (!used_[i]) {
                used_[i] = true;
                ExternalBytesClaimed() += sizeof(T);
                std::memset(static_cast<void*>(&storage_[i]), 0, sizeof(T));
                return &storage_[i];
            }
        }
        return nullptr;
    }

    void Release(T* object) {
        for (size_t i = 0; i < N; ++i) {
            if (object == &storage_[i] && used_[i]) {
                used_[i] = false;
                ExternalBytesClaimed() -= sizeof(T);
            }
        }
    }

    size_t Claimed() const {
        size_t count = 0;
        for (size_t i = 0; i < N; ++i) count += used_[i] ? 1 : 0;
        return count;
    }
    static constexpr size_t Capacity() { return N; }

private:
    T* storage_;
    bool used_[N] = {};
};

} // namespace perspective

#endif // PERSPECTIVE_INSTANCEPOOL_H
