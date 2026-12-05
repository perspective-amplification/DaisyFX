// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_BYTEFIFO_H
#define PERSPECTIVE_CORE_LINK_BYTEFIFO_H

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace perspective {
namespace link {

// Fixed-capacity byte queue for use from one context only.
template <size_t Capacity>
class ByteFifo {
public:
    size_t Size() const { return count_; }
    size_t Free() const { return Capacity - count_; }
    bool   Empty() const { return count_ == 0; }
    void   Clear() { head_ = tail_ = count_ = 0; }

    // Appends all len bytes, or nothing if they do not fit.
    bool Push(const uint8_t* data, size_t len) {
        if (len > Free()) {
            return false;
        }
        for (size_t i = 0; i < len; i++) {
            buffer_[head_] = data[i];
            head_          = (head_ + 1) % Capacity;
        }
        count_ += len;
        return true;
    }

    // Removes up to maxLen bytes into out and returns how many were removed.
    size_t Pop(uint8_t* out, size_t maxLen) {
        size_t n = maxLen < count_ ? maxLen : count_;
        for (size_t i = 0; i < n; i++) {
            out[i] = buffer_[tail_];
            tail_  = (tail_ + 1) % Capacity;
        }
        count_ -= n;
        return n;
    }

private:
    uint8_t buffer_[Capacity] = {};
    size_t  head_  = 0;
    size_t  tail_  = 0;
    size_t  count_ = 0;
};

// Single-producer, single-consumer byte ring. The producer may be an interrupt
// handler and the consumer the foreground loop. Capacity must be a power of
// two. Bytes that do not fit are dropped and counted.
template <size_t Capacity>
class SpscByteRing {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

public:
    // Producer side.
    void Write(const uint8_t* data, size_t len) {
        uint32_t head = head_.load(std::memory_order_relaxed);
        uint32_t tail = tail_.load(std::memory_order_acquire);
        size_t   free = Capacity - static_cast<size_t>(head - tail);
        size_t   n    = len < free ? len : free;
        for (size_t i = 0; i < n; i++) {
            buffer_[(head + i) & (Capacity - 1)] = data[i];
        }
        head_.store(head + static_cast<uint32_t>(n), std::memory_order_release);
        if (n < len) {
            dropped_.fetch_add(static_cast<uint32_t>(len - n), std::memory_order_relaxed);
        }
    }

    // Consumer side. Returns false when empty.
    bool Read(uint8_t& byte) {
        uint32_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) {
            return false;
        }
        byte = buffer_[tail & (Capacity - 1)];
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    uint32_t Dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    uint8_t               buffer_[Capacity] = {};
    std::atomic<uint32_t> head_{0};
    std::atomic<uint32_t> tail_{0};
    std::atomic<uint32_t> dropped_{0};
};

} // namespace link
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_BYTEFIFO_H
