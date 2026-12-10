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

}  // namespace settings
}  // namespace perspective
