// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "description.h"

#include <cstring>

#include "../../parameters/enumparameter.h"
#include "../../parameters/timeparameter.h"

namespace perspective {
namespace describe {

namespace {

// Bounded little-endian writer. Once a write does not fit, ok is false and
// nothing further is written.
struct Writer {
    uint8_t* buf;
    size_t   cap;
    size_t   pos = 0;
    bool     ok  = true;

    void U8(uint8_t v) {
        if (pos + 1 > cap) { ok = false; return; }
        buf[pos++] = v;
    }
    void U16(uint16_t v) {
        U8(static_cast<uint8_t>(v));
        U8(static_cast<uint8_t>(v >> 8));
    }
    void F32(float v) {
        uint32_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        for (int i = 0; i < 4; ++i) U8(static_cast<uint8_t>(bits >> (8 * i)));
    }
    // Length-prefixed string, truncated to 255 bytes
    void Str(const char* s) {
        size_t len = s ? std::strlen(s) : 0;
        if (len > 255) len = 255;
        U8(static_cast<uint8_t>(len));
        if (!ok || pos + len > cap) { ok = false; return; }
        std::memcpy(buf + pos, s, len);
        pos += len;
    }
};

// Nodes in pre-order. Larger trees are cut off; the built-in compounds have
// at most a handful of children.
constexpr size_t kMaxNodes = 32;

struct Node {
    Effect* effect;
    uint8_t parent;
};

struct Tree {
    Node   nodes[kMaxNodes];
    size_t count = 0;
};

void Collect(Tree& tree, Effect* effect, uint8_t parent) {
    if (!effect || tree.count >= kMaxNodes) return;
    uint8_t index = static_cast<uint8_t>(tree.count);
    tree.nodes[tree.count++] = {effect, parent};
    for (size_t i = 0; i < effect->GetChildCount(); ++i) {
        Collect(tree, effect->GetChild(i), index);
    }
}

uint8_t RoutingCode(const Effect* effect) {
    if (effect->GetChildCount() == 0) return kRoutingNone;
    return effect->GetRoutingMode() == RoutingMode::PARALLEL ? kRoutingParallel : kRoutingSeries;
}

uint8_t KindCode(ParameterKind kind) {
    switch (kind) {
        case ParameterKind::VALUE:   return 0;
        case ParameterKind::ENUM:    return 1;
        case ParameterKind::TIME:    return 2;
        case ParameterKind::INTEGER: return 3;
    }
    return 0;
}

uint8_t BindingCode(ControlBinding binding) {
    switch (binding) {
        case ControlBinding::NONE:          return 0;
        case ControlBinding::POTENTIOMETER: return 1;
        case ControlBinding::ENCODER:       return 2;
        case ControlBinding::BUTTON:        return 3;
    }
    return 0;
}

uint8_t MacroCode(MacroRole role) {
    switch (role) {
        case MacroRole::NONE:        return 0;
        case MacroRole::MIX:         return 1;
        case MacroRole::DEPTH:       return 2;
        case MacroRole::RATE:        return 3;
        case MacroRole::FEEDBACK:    return 4;
        case MacroRole::SUBDIVISION: return 5;
    }
    return 0;
}

void WriteNodeRecord(Writer& w, const Tree& tree, uint8_t index) {
    const Node& node = tree.nodes[index];
    w.U8(kRecordNode);
    w.U8(index);
    w.U8(node.parent);
    w.U8(RoutingCode(node.effect));
    w.U16(node.effect->GetSchemaVersion());
    w.Str(node.effect->GetTypeKey());
    w.Str(node.effect->GetName());
}

void WriteParameterRecord(Writer& w, uint8_t nodeIndex, EffectParameter* p) {
    ParameterKind kind = p->GetKind();

    uint8_t flags = 0;
    if (nodeIndex != 0) flags |= kParamDerived;
    if (p->IsMacroPrimary() && p->GetMacroRole() != MacroRole::NONE) flags |= kParamPrimary;
    if (kind == ParameterKind::ENUM && static_cast<EnumParameter*>(p)->GetWrap()) flags |= kParamWrap;
    if (p->IsReversed()) flags |= kParamReversed;

    int display = p->GetDisplayIndex();
    int control = p->GetIndex();

    w.U8(kRecordParameter);
    w.U8(nodeIndex);
    w.U8(p->GetId());
    w.U8(KindCode(kind));
    w.U8(flags);
    w.U8(display >= 0 && display < 0xFF ? static_cast<uint8_t>(display) : kNoIndex);
    w.U8(BindingCode(p->GetControlBinding()));
    w.U8(control >= 0 && control < 0xFF ? static_cast<uint8_t>(control) : kNoIndex);
    w.U8(MacroCode(p->GetMacroRole()));
    w.F32(p->GetMin());
    w.F32(p->GetMax());
    w.F32(p->GetDefault());
    w.F32(p->GetValue());
    w.F32(p->GetStepSize());
    w.Str(p->GetPlainName());
    w.Str(p->GetName());

    if (kind == ParameterKind::ENUM) {
        auto* e = static_cast<EnumParameter*>(p);
        int count = e->GetOptionCount();
        if (count < 0) count = 0;
        if (count > 255) count = 255;
        w.U8(static_cast<uint8_t>(count));
        for (int i = 0; i < count; ++i) w.Str(e->GetOptionLabel(i));
    } else if (kind == ParameterKind::TIME) {
        EnumParameter* toggle = static_cast<TimeParameter*>(p)->GetModeToggle();
        w.U8(toggle ? toggle->GetId() : kNoIndex);
    }
}

size_t TotalParameters(const Tree& tree) {
    size_t total = 0;
    for (size_t i = 0; i < tree.count; ++i) total += tree.nodes[i].effect->GetParameterCount();
    return total;
}

} // namespace

size_t WriteEffectList(const std::vector<Effect*>& effects, uint8_t start,
                       uint8_t* buf, size_t cap) {
    size_t total = effects.size() < 0xFF ? effects.size() : 0xFF;
    if (start > total) return 0;

    Writer w{buf, cap};
    w.U8(static_cast<uint8_t>(total));
    w.U8(start);
    size_t countPos = w.pos;
    w.U8(0);
    if (!w.ok) return 0;

    uint8_t count = 0;
    for (size_t i = start; i < total; ++i) {
        Effect* effect = effects[i];
        size_t mark = w.pos;
        w.Str(effect->GetTypeKey());
        w.Str(effect->GetName());
        w.U8(effect->GetChildCount() > 0 ? 1 : 0);
        w.U16(effect->GetSchemaVersion());
        if (!w.ok) {
            if (count == 0) return 0;
            w.pos = mark;
            break;
        }
        ++count;
    }
    buf[countPos] = count;
    return w.pos;
}

size_t WriteDescription(Effect* effect, uint8_t effectIndex, uint16_t start,
                        uint8_t* buf, size_t cap) {
    if (!effect) return 0;
    Tree tree;
    Collect(tree, effect, kNoIndex);

    size_t total = tree.count + TotalParameters(tree);
    if (total > 0xFFFF || start > total) return 0;

    Writer w{buf, cap};
    w.U8(effectIndex);
    w.U16(static_cast<uint16_t>(total));
    w.U16(start);
    size_t countPos = w.pos;
    w.U8(0);
    if (!w.ok) return 0;

    uint8_t count = 0;
    size_t record = 0;
    for (size_t n = 0; n < tree.count; ++n) {
        Effect* node = tree.nodes[n].effect;
        // The node record, then each of its parameters
        for (size_t k = 0; k <= node->GetParameterCount(); ++k, ++record) {
            if (record < start) continue;
            if (count == 0xFF) goto done;
            size_t mark = w.pos;
            if (k == 0) {
                WriteNodeRecord(w, tree, static_cast<uint8_t>(n));
            } else {
                EffectParameter* p = node->GetParameter(k - 1);
                if (p) {
                    WriteParameterRecord(w, static_cast<uint8_t>(n), p);
                } else {
                    w.U8(0);  // Cannot happen: parameters are never null
                }
            }
            if (!w.ok) {
                if (count == 0) return 0;
                w.pos = mark;
                goto done;
            }
            ++count;
        }
    }
done:
    buf[countPos] = count;
    return w.pos;
}

size_t WriteValues(Effect* effect, uint8_t effectIndex, uint16_t start,
                   uint8_t* buf, size_t cap) {
    if (!effect) return 0;
    Tree tree;
    Collect(tree, effect, kNoIndex);

    size_t total = TotalParameters(tree);
    if (total > 0xFFFF || start > total) return 0;

    Writer w{buf, cap};
    w.U8(effectIndex);
    w.U16(static_cast<uint16_t>(total));
    w.U16(start);
    size_t countPos = w.pos;
    w.U8(0);
    if (!w.ok) return 0;

    uint8_t count = 0;
    size_t index = 0;
    for (size_t n = 0; n < tree.count; ++n) {
        Effect* node = tree.nodes[n].effect;
        for (size_t k = 0; k < node->GetParameterCount(); ++k, ++index) {
            if (index < start) continue;
            EffectParameter* p = node->GetParameter(k);
            if (count == 0xFF || w.pos + 6 > cap) goto done;
            w.U8(static_cast<uint8_t>(n));
            w.U8(p ? p->GetId() : 0);
            w.F32(p ? p->GetValue() : 0.0f);
            ++count;
        }
    }
done:
    buf[countPos] = count;
    return w.pos;
}

} // namespace describe
} // namespace perspective
