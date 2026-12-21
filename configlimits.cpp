// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "configlimits.h"

#include <cstring>

namespace perspective {
namespace limits {

namespace {

struct Writer {
    uint8_t* buf;
    size_t cap;
    size_t pos = 0;
    bool ok = true;

    void U8(uint8_t v) {
        if (pos + 1 > cap) {
            ok = false;
            return;
        }
        buf[pos++] = v;
    }
    void U16(uint16_t v) {
        U8(static_cast<uint8_t>(v));
        U8(static_cast<uint8_t>(v >> 8));
    }
    void U32(uint32_t v) {
        U16(static_cast<uint16_t>(v));
        U16(static_cast<uint16_t>(v >> 16));
    }
    void Str(const char* s) {
        size_t len = s ? std::strlen(s) : 0;
        if (len > 255) len = 255;
        U8(static_cast<uint8_t>(len));
        if (!ok || pos + len > cap) {
            ok = false;
            return;
        }
        std::memcpy(buf + pos, s, len);
        pos += len;
    }
};

void WriteEntry(Writer& w, Table table, const CostEntry& e) {
    if (table == Table::EffectTypes) {
        w.Str(e.key);
        w.U8(e.limit);
        w.U8(e.used);
    }
    w.U32(e.heapBytes);
    w.U32(e.externalBytes);
    w.U16(e.defaultPerMille);
    w.U16(e.maxPerMille);
    if (table == Table::EffectTypes) {
        w.U16(e.monoDefaultPerMille);
        w.U16(e.monoMaxPerMille);
    }
}

}  // namespace

size_t WriteLimits(const Limits& l, uint8_t* buf, size_t cap) {
    Writer w{buf, cap};
    w.U16(l.blockUs);
    w.U16(l.warnPerMille);
    w.U16(l.refusePerMille);
    w.U32(l.heapFree);
    w.U32(l.heapReserve);
    w.U8(l.maxChains);
    w.U8(l.maxSounds);
    w.U8(l.maxValues);
    w.U8(l.maxNodes);
    w.U8(l.maxMappings);
    w.U16(l.maxConfigBytes);
    w.U16(l.keepPerMille);  // Protocol version 18
    return w.ok ? w.pos : 0;
}

uint16_t PerMille(uint32_t ticks, float blockTicks) {
    if (blockTicks <= 0.0f) return kUnknown;
    float v = 1000.0f * static_cast<float>(ticks) / blockTicks + 0.5f;
    return v >= static_cast<float>(kUnknown - 1) ? static_cast<uint16_t>(kUnknown - 1) : static_cast<uint16_t>(v);
}

size_t WriteCostsPage(Table table, const CostEntry* entries, size_t total, size_t start,
                      uint8_t* buf, size_t cap) {
    if (total > 0xFF || start > total || cap < 4) return 0;
    Writer w{buf, cap};
    w.U8(static_cast<uint8_t>(table));
    w.U8(static_cast<uint8_t>(total));
    w.U8(static_cast<uint8_t>(start));
    w.U8(0);  // count, filled in below
    size_t count = 0;
    for (size_t i = start; i < total; i++) {
        size_t before = w.pos;
        WriteEntry(w, table, entries[i]);
        if (!w.ok) {
            w.pos = before;  // Does not fit: the next page starts with it
            break;
        }
        count++;
    }
    if (count == 0 && start < total) return 0;
    buf[3] = static_cast<uint8_t>(count);
    return w.pos;
}

}  // namespace limits
}  // namespace perspective
