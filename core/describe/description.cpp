// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "description.h"

#include <cstring>

#include "../../controls.h"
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
    // A record's length byte, filled in by EndRecord()
    size_t BeginRecord(uint8_t tag) {
        U8(tag);
        size_t at = pos;
        U8(0);
        return at;
    }
    void EndRecord(size_t at) {
        if (!ok) return;
        size_t len = pos - at - 1;
        if (len > 0xFF) { ok = false; return; }  // Too long to describe; the host tests check every effect
        buf[at] = static_cast<uint8_t>(len);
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
    // By mode, not by children: a split's dry side is a series block with none
    switch (effect->GetRoutingMode()) {
        case RoutingMode::NONE:     return kRoutingNone;
        case RoutingMode::SERIES:   return kRoutingSeries;
        case RoutingMode::PARALLEL: return kRoutingParallel;
        case RoutingMode::SPLIT:    return kRoutingSplit;
    }
    return kRoutingNone;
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

// An effect's parameters are on a knob, the expression pedal or none;
// encoders and their pushes are settings' bindings (protocol version 13).
// The expression pedal is a knob inside the firmware (KNOB_EXP_IDX) but its
// own binding in the protocol: binding 4, control 0, the EP jack.
constexpr uint8_t kBindingExpression = 4;

uint8_t BindingCode(ControlBinding binding) {
    switch (binding) {
        case ControlBinding::NONE:          return 0;
        case ControlBinding::POTENTIOMETER: return 1;
        case ControlBinding::ENCODER:       return 2;
        case ControlBinding::BUTTON:        return 3;
    }
    return 0;
}

void WriteNodeRecord(Writer& w, const Tree& tree, uint8_t index) {
    const Node& node = tree.nodes[index];
    size_t at = w.BeginRecord(kRecordNode);
    w.U8(index);
    w.U8(node.parent);
    w.U8(RoutingCode(node.effect));
    w.U16(node.effect->GetSchemaVersion());
    w.Str(node.effect->GetTypeKey());
    w.Str(node.effect->GetName());
    w.EndRecord(at);
}

// asDefault writes the default in the value field: a type's description
// describes an instance at its defaults
void WriteParameterRecord(Writer& w, uint8_t nodeIndex, EffectParameter* p, bool asDefault = false) {
    ParameterKind kind = p->GetKind();

    uint8_t flags = 0;
    // Inside a chain, only what the chain sets is derived; the rest the app
    // can edit and sounds save (effects/innerparameters.h)
    if (nodeIndex != 0 && !p->IsInnerEditable()) flags |= kParamDerived;
    if (p->IsMacroPrimary() && p->GetMacroRole() != MacroRole::NONE) flags |= kParamPrimary;
    if (kind == ParameterKind::ENUM && static_cast<EnumParameter*>(p)->GetWrap()) flags |= kParamWrap;
    if (p->IsReversed()) flags |= kParamReversed;

    int display = p->GetDisplayIndex();
    int control = p->GetIndex();
    uint8_t binding = BindingCode(p->GetControlBinding());
    // A push is numbered by its encoder: E2's push (Start On) is control 1
    if (p->GetControlBinding() == ControlBinding::BUTTON) control = EncoderForButton(control);
    if (p->GetControlBinding() == ControlBinding::POTENTIOMETER && control == KNOB_EXP_IDX) {
        binding = kBindingExpression;
        control = 0;
    }

    size_t at = w.BeginRecord(kRecordParameter);
    w.U8(nodeIndex);
    w.U8(p->GetId());
    w.U8(KindCode(kind));
    w.U8(flags);
    w.U8(display >= 0 && display < 0xFF ? static_cast<uint8_t>(display) : kNoIndex);
    w.U8(binding);
    w.U8(control >= 0 && control < 0xFF ? static_cast<uint8_t>(control) : kNoIndex);
    w.U8(MacroCode(p->GetMacroRole()));
    w.F32(p->GetMin());
    w.F32(p->GetMax());
    w.F32(p->GetDefault());
    w.F32(asDefault ? p->GetDefault() : p->GetValue());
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
    w.EndRecord(at);
}

// Internal parameters (EffectParameter::SetInternal(), a chain's block
// settings) are how an effect is built, not settings: the description,
// values and change reports leave them out
bool Listed(const EffectParameter* p) {
    return p && !p->IsInternal();
}

size_t ListedParameters(Effect* effect) {
    size_t count = 0;
    for (size_t k = 0; k < effect->GetParameterCount(); ++k) {
        if (Listed(effect->GetParameter(k))) ++count;
    }
    return count;
}

size_t TotalParameters(const Tree& tree) {
    size_t total = 0;
    for (size_t i = 0; i < tree.count; ++i) total += ListedParameters(tree.nodes[i].effect);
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
        w.U8((effect->GetChildCount() > 0 ? kListCompound : 0) | (IsChain(effect) ? kListChain : 0));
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
        for (size_t k = 0; k <= node->GetParameterCount(); ++k) {
            if (k > 0 && !Listed(node->GetParameter(k - 1))) continue;
            if (record++ < start) continue;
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

size_t RoleKnobs(uint8_t* knobs, size_t cap) {
    // The knob the pedal's own effects put each role on (controls.h)
    struct Pair { MacroRole role; int knob; };
    static constexpr Pair kPairs[] = {
        {MacroRole::MIX, MACRO_KNOB_MIX_IDX},
        {MacroRole::DEPTH, MACRO_KNOB_DEPTH_IDX},
        {MacroRole::RATE, MACRO_KNOB_RATE_IDX},
        {MacroRole::FEEDBACK, MACRO_KNOB_FEEDBACK_IDX},
        {MacroRole::SUBDIVISION, MACRO_KNOB_SUBDIVISION_IDX},
    };
    static_assert(sizeof(kPairs) / sizeof(kPairs[0]) == kMacroRoles, "a knob for each role");
    static_assert(kMacroRoles == NUM_MACRO_KNOBS, "each macro knob has a role");
    size_t count = kMacroRoles < cap ? kMacroRoles : cap;
    for (size_t i = 0; i < count; i++) knobs[i] = kNoIndex;
    for (const Pair& p : kPairs) {
        size_t at = static_cast<size_t>(MacroCode(p.role)) - 1;  // Role 1 first
        if (at < count) knobs[at] = p.knob >= 0 && p.knob < NUM_PANEL_KNOBS ? static_cast<uint8_t>(p.knob) : kNoIndex;
    }
    return count;
}

void WriteState(const State& state, uint8_t* out) {
    out[0] = state.mode;
    out[1] = state.effect;
    out[2] = state.sound;
    out[3] = state.flags;
    out[4] = state.soundCount;
    out[5] = state.selectedRow;
    out[6] = state.pickup;
    out[7] = state.firstRow;
    out[8] = state.functions;
}

bool FunctionAllowed(const State& state, Function function, bool on) {
    const bool playing = state.mode == 0;
    const bool valid = (state.flags & kStateInvalid) == 0;
    switch (function) {
        case Function::Tuner:
            if (state.mode == 2) return true;
            return playing && (!on || (state.flags & kStateMenu) == 0);
        case Function::Metronome:
            return playing && valid;
        case Function::Volume:
            if (!playing) return false;
            if (!on || (state.flags & kStateVolume)) return true;
            return valid && (state.functions & kFunctionPedalIn) && !(state.functions & kFunctionPedalUsed);
    }
    return false;
}

void WriteTuner(const TunerReading& reading, uint8_t* out) {
    const bool note = reading.note != kNoIndex;
    out[0] = reading.note;
    out[1] = note ? static_cast<uint8_t>(reading.octave) : 0;
    const float values[] = {note ? reading.cents : 0.0f, note ? reading.frequency : 0.0f, reading.reference};
    static_assert(2 + sizeof(values) == kTunerSize, "note, octave, then three f32");
    std::memcpy(out + 2, values, sizeof(values));  // Little-endian, as the pedal is
}

uint8_t SelectedRow(Effect* effect, int selected) {
    if (!effect || selected < 0 || static_cast<size_t>(selected) >= effect->GetParameterCount()) return kNoIndex;
    const EffectParameter* p = effect->GetParameter(static_cast<size_t>(selected));
    int row = p ? p->GetDisplayIndex() : -1;
    return row >= 0 && row < NUM_PARAMETER_ROWS ? static_cast<uint8_t>(row) : kNoIndex;
}

uint8_t KnobsWaiting(Effect* effect, const KnobPickups& pickups) {
    static_assert(NUM_PANEL_KNOBS <= 8, "one bit a knob");
    uint8_t bits = 0;
    if (!effect) return 0;
    for (size_t i = 0; i < effect->GetParameterCount(); i++) {
        const EffectParameter* p = effect->GetParameter(i);
        if (!p || p->GetControlBinding() != ControlBinding::POTENTIOMETER) continue;
        int knob = p->GetIndex();
        if (knob >= 0 && knob < NUM_PANEL_KNOBS && pickups.Waiting(p)) bits |= static_cast<uint8_t>(1u << knob);
    }
    return bits;
}

size_t WriteSettings(const std::vector<EffectParameter*>& settings, uint8_t start,
                     uint8_t* buf, size_t cap) {
    size_t total = 0;
    for (EffectParameter* p : settings) total += Listed(p) ? 1 : 0;
    if (total > 0xFF || start > total) return 0;

    Writer w{buf, cap};
    w.U8(static_cast<uint8_t>(total));
    w.U8(start);
    size_t countPos = w.pos;
    w.U8(0);
    if (!w.ok) return 0;
    uint8_t count = 0;
    size_t record = 0;
    for (EffectParameter* p : settings) {
        if (!Listed(p) || record++ < start) continue;
        size_t mark = w.pos;
        WriteParameterRecord(w, 0, p);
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

bool IsChain(const Effect* effect) {
    size_t size = 0;
    return effect && effect->GetChainRecord(size) && size > 0;
}

size_t WriteChain(Effect* effect, uint8_t effectIndex, uint16_t start,
                  uint8_t* buf, size_t cap) {
    size_t size = 0;
    const uint8_t* record = effect ? effect->GetChainRecord(size) : nullptr;
    if (!record || size == 0 || size > 0xFFFF || start > size) return 0;

    Writer w{buf, cap};
    w.U8(effectIndex);
    w.U16(static_cast<uint16_t>(size));
    w.U16(start);
    size_t countPos = w.pos;
    w.U16(0);
    if (!w.ok) return 0;

    size_t count = size - start;
    if (count > cap - w.pos) count = cap - w.pos;
    std::memcpy(buf + w.pos, record + start, count);
    w.pos += count;
    buf[countPos] = static_cast<uint8_t>(count);
    buf[countPos + 1] = static_cast<uint8_t>(count >> 8);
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
        for (size_t k = 0; k < node->GetParameterCount(); ++k) {
            EffectParameter* p = node->GetParameter(k);
            if (!Listed(p)) continue;
            if (index++ < start) continue;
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

void TypeDescriptions::Reset(size_t types) {
    used_ = 0;
    entries_.assign(types, Entry{});
}

bool TypeDescriptions::Captured(size_t type) const {
    return type < entries_.size() && entries_[type].captured;
}

bool TypeDescriptions::Capture(size_t type, Effect* effect) {
    if (!effect || type >= entries_.size() || !arena_) return false;
    Tree tree;
    Collect(tree, effect, kNoIndex);

    // The records as EFFECT_DESCRIPTION writes them, one after another
    Writer w{arena_ + used_, cap_ - used_};
    size_t count = 0;
    for (size_t n = 0; n < tree.count && w.ok; ++n) {
        Effect* node = tree.nodes[n].effect;
        WriteNodeRecord(w, tree, static_cast<uint8_t>(n));
        ++count;
        for (size_t k = 0; k < node->GetParameterCount() && w.ok; ++k) {
            EffectParameter* p = node->GetParameter(k);
            if (!Listed(p)) continue;
            WriteParameterRecord(w, static_cast<uint8_t>(n), p, true);
            ++count;
        }
    }
    if (!w.ok || count > 0xFFFF) return false;
    Entry& e = entries_[type];
    e.offset = used_;
    e.size = w.pos;
    e.count = static_cast<uint16_t>(count);
    e.captured = true;
    used_ += w.pos;
    return true;
}

size_t TypeDescriptions::WritePage(size_t type, const char* key, uint16_t start, uint8_t* buf, size_t cap) const {
    if (!Captured(type)) return 0;
    const Entry& e = entries_[type];
    if (start > e.count) return 0;

    Writer w{buf, cap};
    w.Str(key);
    w.U16(e.count);
    w.U16(start);
    size_t countPos = w.pos;
    w.U8(0);
    if (!w.ok) return 0;

    // Each record is its tag, its length byte and that many bytes
    const uint8_t* records = arena_ + e.offset;
    size_t pos = 0;
    for (uint16_t r = 0; r < start; ++r) pos += 2 + records[pos + 1];
    uint8_t count = 0;
    for (size_t r = start; r < e.count && count < 0xFF; ++r) {
        size_t size = 2 + records[pos + 1];
        if (w.pos + size > cap) break;
        std::memcpy(buf + w.pos, records + pos, size);
        w.pos += size;
        pos += size;
        ++count;
    }
    if (count == 0 && start < e.count) return 0;  // A record that cannot fit
    buf[countPos] = count;
    return w.pos;
}

EffectParameter* FindParameter(Effect* effect, uint8_t node, uint8_t id) {
    if (!effect) return nullptr;
    Tree tree;
    Collect(tree, effect, kNoIndex);
    if (node >= tree.count) return nullptr;
    EffectParameter* p = tree.nodes[node].effect->FindParameterById(id);
    return Listed(p) ? p : nullptr;
}

void ValueTracker::Reset(Effect* effect) {
    effect_ = effect;
    count_ = 0;
    writtenCount_ = 0;
    if (!effect) return;

    Tree tree;
    Collect(tree, effect, kNoIndex);
    for (size_t n = 0; n < tree.count; ++n) {
        Effect* node = tree.nodes[n].effect;
        for (size_t k = 0; k < node->GetParameterCount() && count_ < kCapacity; ++k) {
            EffectParameter* p = node->GetParameter(k);
            if (!Listed(p)) continue;
            params_[count_] = p;
            nodes_[count_] = static_cast<uint8_t>(n);
            values_[count_] = p->GetValue();
            ++count_;
        }
    }
}

size_t ValueTracker::WriteChanges(uint8_t effectIndex, uint8_t* buf, size_t cap) {
    writtenCount_ = 0;
    if (!effect_ || cap < 2) return 0;

    Writer w{buf, cap};
    w.U8(effectIndex);
    size_t countPos = w.pos;
    w.U8(0);

    uint8_t count = 0;
    for (size_t i = 0; i < count_ && count < 0xFF; ++i) {
        float value = params_[i]->GetValue();
        if (value == values_[i]) continue;
        if (w.pos + 6 > cap) break;
        w.U8(nodes_[i]);
        w.U8(params_[i]->GetId());
        w.F32(value);
        written_[writtenCount_++] = static_cast<uint8_t>(i);
        ++count;
    }
    if (count == 0) return 0;
    buf[countPos] = count;
    return w.pos;
}

void ValueTracker::Commit() {
    for (size_t k = 0; k < writtenCount_; ++k) {
        uint8_t i = written_[k];
        values_[i] = params_[i]->GetValue();
    }
    writtenCount_ = 0;
}

void ValueTracker::Note(const EffectParameter* param) {
    for (size_t i = 0; i < count_; ++i) {
        if (params_[i] == param) {
            values_[i] = param->GetValue();
            return;
        }
    }
}

} // namespace describe
} // namespace perspective
