// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "globalsettings.h"

#include <cmath>
#include <cstring>

#include "parameters/effectparameter.h"

namespace perspective {
namespace settings {

namespace {
constexpr size_t kEntryBytes = 5;
}

size_t Encode(const std::vector<EffectParameter*>& settings, uint8_t* buf, size_t cap) {
    size_t count = 0;
    for (const EffectParameter* p : settings) count += p ? 1 : 0;
    if (count > 0xFF || cap < 2 + count * kEntryBytes) return 0;
    size_t pos = 0;
    buf[pos++] = kFormat;
    buf[pos++] = static_cast<uint8_t>(count);
    for (const EffectParameter* p : settings) {
        if (!p) continue;
        float value = p->GetValue();
        buf[pos++] = p->GetId();
        std::memcpy(buf + pos, &value, sizeof(value));  // Little-endian, as the target and the host are
        pos += sizeof(value);
    }
    return pos;
}

bool Apply(const uint8_t* buf, size_t len, const std::vector<EffectParameter*>& settings) {
    if (!buf || len < 2 || buf[0] != kFormat || len != 2 + buf[1] * kEntryBytes) return false;
    for (size_t i = 0; i < buf[1]; i++) {
        const uint8_t* entry = buf + 2 + i * kEntryBytes;
        float value;
        std::memcpy(&value, entry + 1, sizeof(value));
        if (!std::isfinite(value)) continue;
        for (EffectParameter* p : settings) {
            if (!p || p->GetId() != entry[0]) continue;
            if (p->GetKind() == ParameterKind::ENUM || p->GetKind() == ParameterKind::INTEGER) {
                value = std::round(value);
            }
            p->SetValue(value);  // Clamped to its range
            break;
        }
    }
    return true;
}

EffectParameter* Find(const std::vector<EffectParameter*>& settings, uint8_t id) {
    for (EffectParameter* p : settings) {
        if (p && p->GetId() == id) return p;
    }
    return nullptr;
}

bool ExpRangeUsable(float heel, float toe) {
    return std::isfinite(heel) && std::isfinite(toe) && heel >= 0.0f && toe <= 1.0f &&
           toe - heel >= kMinExpSpan;
}

void ExpSweep::Add(float reading) {
    if (!std::isfinite(reading)) return;
    if (reading < lo_) lo_ = reading;
    if (reading > hi_) hi_ = reading;
}

bool ExpSweep::Result(float& heel, float& toe) const {
    float h = lo_ + kExpMargin;
    float t = hi_ - kExpMargin;
    if (hi_ < lo_ || !ExpRangeUsable(h, t)) return false;
    heel = h;
    toe = t;
    return true;
}

void QuietWrite::Listen(uint32_t nowMs, float peak) {
    if (peak >= kQuietLevel) {
        quiet_ = false;
    } else if (!quiet_) {
        quiet_ = true;
        quietSince_ = nowMs;
    }
}

void QuietWrite::Want(uint32_t notBeforeMs) {
    wanted_ = true;
    notBefore_ = notBeforeMs;
}

bool QuietWrite::Ready(uint32_t nowMs) {
    if (!wanted_ || static_cast<int32_t>(nowMs - notBefore_) < 0) return false;
    if (!quiet_ || nowMs - quietSince_ < kQuietMs) return false;
    wanted_ = false;
    return true;
}

}  // namespace settings
}  // namespace perspective
