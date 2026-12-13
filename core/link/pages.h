// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_PAGES_H
#define PERSPECTIVE_CORE_LINK_PAGES_H

// Records longer than a message travel in pages (docs/protocol.md): the
// pedal sends them with a few header bytes then a slice of the record, and
// collects them from the app in order. Used by GET_SOUNDS and PUT_SOUNDS,
// GET_CONFIGURATION and PUT_CONFIGURATION.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace perspective {
namespace link {

// Writes header (headerLen bytes), then total u16, start u16, count u16 and
// the record's bytes from start, as many as fit in cap. 0 if start is past
// the end or the record is too long to page.
inline size_t WritePage(const uint8_t* header, size_t headerLen, const uint8_t* record, size_t size,
                        uint16_t start, uint8_t* buf, size_t cap) {
    const size_t fixed = headerLen + 6;
    if (!record || size > 0xFFFF || start > size || cap < fixed) return 0;
    size_t count = size - start;
    if (count > cap - fixed) count = cap - fixed;
    if (headerLen > 0) std::memcpy(buf, header, headerLen);
    const uint16_t fields[] = {static_cast<uint16_t>(size), start, static_cast<uint16_t>(count)};
    for (size_t i = 0; i < 3; i++) {
        buf[headerLen + 2 * i] = static_cast<uint8_t>(fields[i]);
        buf[headerLen + 2 * i + 1] = static_cast<uint8_t>(fields[i] >> 8);
    }
    std::memcpy(buf + fixed, record + start, count);
    return fixed + count;
}

// Collects pages, in order, into a buffer the caller owns. A page starting
// at 0 begins a new record, discarding one in progress; any other page must
// continue it, with the same total.
class PagedUpload {
public:
    // Changed: only from AcceptVersioned()
    enum class Result { Bad, More, Complete, Changed };

    PagedUpload(uint8_t* buffer, size_t capacity) : buffer_(buffer), capacity_(capacity) {}

    // Bad discards the record in progress
    Result Accept(uint16_t start, uint16_t total, const uint8_t* bytes, size_t count) {
        if (start == 0) {
            Reset();
            if (total == 0 || total > capacity_) return Result::Bad;
            total_ = total;
        } else if (total_ == 0 || start != received_ || total != total_) {
            Reset();
            return Result::Bad;
        }
        if (count == 0 || count > total_ - received_) {
            Reset();
            return Result::Bad;
        }
        std::memcpy(buffer_ + received_, bytes, count);
        received_ += count;
        return received_ == total_ ? Result::Complete : Result::More;
    }

    // A page that starts with the version of what it replaces, then start,
    // total and the bytes (PUT_SOUNDS, protocol version 15). A version other
    // than current gets Changed and discards the record in progress, so
    // nothing is written; the check cannot be skipped.
    Result AcceptVersioned(uint16_t current, const uint8_t* payload, size_t len) {
        if (len < 7) {
            Reset();
            return Result::Bad;
        }
        if (ReadVersion(payload) != current) {
            Reset();
            return Result::Changed;
        }
        return AcceptAfterVersion(payload, len);
    }

    // The same page layout, with the version not compared here but kept, as
    // PageVersion(), for the caller to compare once the record is complete
    // (PUT_CONFIGURATION, protocol version 16: only a configuration with
    // sounds is compared). A page shorter than version, start, total and
    // one byte is Bad.
    Result AcceptKeepingVersion(const uint8_t* payload, size_t len) {
        if (len < 7) {
            Reset();
            return Result::Bad;
        }
        pageVersion_ = ReadVersion(payload);
        return AcceptAfterVersion(payload, len);
    }
    // The version on the last page AcceptKeepingVersion() took
    uint16_t PageVersion() const { return pageVersion_; }

    void Reset() { total_ = received_ = 0; }
    const uint8_t* Data() const { return buffer_; }
    size_t Size() const { return received_; }

private:
    static uint16_t ReadVersion(const uint8_t* payload) {
        return static_cast<uint16_t>(payload[0] | (payload[1] << 8));
    }
    Result AcceptAfterVersion(const uint8_t* payload, size_t len) {
        return Accept(static_cast<uint16_t>(payload[2] | (payload[3] << 8)),
                      static_cast<uint16_t>(payload[4] | (payload[5] << 8)), payload + 6, len - 6);
    }

    uint8_t* buffer_;
    size_t capacity_;
    size_t total_ = 0;
    size_t received_ = 0;
    uint16_t pageVersion_ = 0;
};

} // namespace link
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_PAGES_H
