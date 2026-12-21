// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "chain.h"

#include <cmath>
#include <cstring>

#include "../../controls.h"

namespace perspective {
namespace chain {

namespace {

// ---- Writing ---------------------------------------------------------------

class Writer {
public:
    Writer(uint8_t* buf, size_t cap) : buf_(buf), cap_(cap) {}
    void U8(uint8_t v) { if (Room(1)) buf_[pos_++] = v; }
    void U16(uint16_t v) { U8(static_cast<uint8_t>(v)); U8(static_cast<uint8_t>(v >> 8)); }
    void F32(float f) {
        uint32_t bits;
        std::memcpy(&bits, &f, sizeof(bits));
        for (int i = 0; i < 4; i++) U8(static_cast<uint8_t>(bits >> (8 * i)));
    }
    void Str(const char* s, size_t maxLen) {
        size_t n = strnlen(s, maxLen - 1);
        U8(static_cast<uint8_t>(n));
        for (size_t i = 0; i < n; i++) U8(static_cast<uint8_t>(s[i]));
    }
    void PatchU16(size_t at, uint16_t v) {
        if (at + 2 <= pos_) {
            buf_[at] = static_cast<uint8_t>(v);
            buf_[at + 1] = static_cast<uint8_t>(v >> 8);
        }
    }
    size_t Pos() const { return pos_; }
    bool Ok() const { return ok_; }

private:
    bool Room(size_t n) {
        if (pos_ + n > cap_) ok_ = false;
        return ok_;
    }
    uint8_t* buf_;
    size_t cap_;
    size_t pos_ = 0;
    bool ok_ = true;
};

// ---- Reading ---------------------------------------------------------------

class Reader {
public:
    Reader(const uint8_t* buf, size_t len) : buf_(buf), len_(len) {}
    bool U8(uint8_t& v) {
        if (pos_ + 1 > len_) return false;
        v = buf_[pos_++];
        return true;
    }
    bool U16(uint16_t& v) {
        if (pos_ + 2 > len_) return false;
        v = static_cast<uint16_t>(buf_[pos_] | (buf_[pos_ + 1] << 8));
        pos_ += 2;
        return true;
    }
    bool F32(float& f) {
        if (pos_ + 4 > len_) return false;
        uint32_t bits = static_cast<uint32_t>(buf_[pos_]) | (static_cast<uint32_t>(buf_[pos_ + 1]) << 8) |
                        (static_cast<uint32_t>(buf_[pos_ + 2]) << 16) | (static_cast<uint32_t>(buf_[pos_ + 3]) << 24);
        std::memcpy(&f, &bits, sizeof(f));
        pos_ += 4;
        return true;
    }
    // Reads a string into a NUL-terminated buffer of cap bytes. Returns
    // Truncated or BadString on failure.
    Error Str(char* out, size_t cap) {
        uint8_t n;
        if (!U8(n)) return Error::Truncated;
        if (n > cap - 1) return Error::BadString;
        if (pos_ + n > len_) return Error::Truncated;
        std::memcpy(out, buf_ + pos_, n);
        out[n] = '\0';
        pos_ += n;
        return Error::None;
    }
    size_t Pos() const { return pos_; }
    size_t Len() const { return len_; }
    void Seek(size_t pos) { pos_ = pos; }

private:
    const uint8_t* buf_;
    size_t len_;
    size_t pos_ = 0;
};

bool IsKey(const char* s) {
    size_t n = strnlen(s, kKeyLen);
    if (n == 0 || n >= kKeyLen) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

// Printable ASCII; display strings may use any printable character (the
// display font maps some to glyphs)
bool IsText(const char* s, size_t cap, bool allowEmpty) {
    size_t n = strnlen(s, cap);
    if (n >= cap) return false;
    if (n == 0) return allowEmpty;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

bool Finite(float f) { return std::isfinite(f); }

} // namespace

const Control* Spec::FindControl(uint8_t id) const {
    for (const Control& c : controls) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

const char* ErrorName(Error error) {
    switch (error) {
        case Error::None: return "none";
        case Error::Truncated: return "truncated";
        case Error::BadFormat: return "bad format";
        case Error::BadString: return "bad string";
        case Error::BadTree: return "bad tree";
        case Error::TooMany: return "too many entries";
        case Error::BadControl: return "bad control";
        case Error::BadReference: return "bad reference";
    }
    return "unknown";
}

size_t NodeDepth(const Spec& spec, size_t node) {
    size_t depth = 0;
    while (node < spec.nodes.size() && spec.nodes[node].parent != kNone && depth <= kMaxNodes) {
        node = spec.nodes[node].parent;
        depth++;
    }
    return depth;
}

Error Validate(const Spec& spec) {
    if (!IsKey(spec.key) || !IsText(spec.name, kNameLen, false)) return Error::BadString;

    // Tree: node 0 a block with no parent; every other node's parent is a
    // block on the path from node 0 to the previous node (pre-order)
    const size_t n = spec.nodes.size();
    if (n == 0 || n > kMaxNodes) return n == 0 ? Error::BadTree : Error::TooMany;
    uint8_t path[kMaxNodes];
    size_t pathLen = 0;
    for (size_t i = 0; i < n; i++) {
        const Node& node = spec.nodes[i];
        if (node.kind != NodeKind::Effect && node.kind != NodeKind::Series &&
            node.kind != NodeKind::Parallel && node.kind != NodeKind::Split) {
            return Error::BadTree;
        }
        if (i == 0) {
            if (node.parent != kNone || node.kind == NodeKind::Effect) return Error::BadTree;
        } else {
            while (pathLen > 0 && path[pathLen - 1] != node.parent) pathLen--;
            if (pathLen == 0 || spec.nodes[node.parent].kind == NodeKind::Effect) return Error::BadTree;
        }
        if (pathLen > kMaxDepth) return Error::BadTree;
        if (node.kind == NodeKind::Effect) {
            if (!IsKey(node.key)) return Error::BadString;
        } else if (node.key[0] != '\0') {
            return Error::BadString;
        }
        path[pathLen++] = static_cast<uint8_t>(i);
    }
    // A split has exactly two children and stands in no other split's side.
    // Any other block needs at least one child, but a series block that is a
    // split's side may be empty: that side is dry
    bool inSplit[kMaxNodes] = {};
    for (size_t i = 0; i < n; i++) {
        const Node& node = spec.nodes[i];
        const bool side = i > 0 && spec.nodes[node.parent].kind == NodeKind::Split;
        inSplit[i] = side || (i > 0 && inSplit[node.parent]);
        if (node.kind == NodeKind::Effect) continue;
        size_t children = 0;
        for (size_t j = i + 1; j < n; j++) children += spec.nodes[j].parent == i;
        if (node.kind == NodeKind::Split) {
            if (children != 2 || inSplit[i]) return Error::BadTree;
        } else if (children == 0 && !(side && node.kind == NodeKind::Series)) {
            return Error::BadTree;
        }
    }

    if (spec.fixed.size() > kMaxFixed || spec.controls.size() > kMaxControls ||
        spec.mappings.size() > kMaxMappings || spec.starts.size() > kMaxStarts) {
        return Error::TooMany;
    }
    for (const Fixed& f : spec.fixed) {
        if (f.node >= n) return Error::BadReference;
        if (!Finite(f.value)) return Error::BadControl;
    }

    for (size_t i = 0; i < spec.controls.size(); i++) {
        const Control& c = spec.controls[i];
        if (c.id > kMaxControlId) return Error::BadControl;
        for (size_t j = 0; j < i; j++) {
            if (spec.controls[j].id == c.id) return Error::BadControl;
        }
        // A control is on a knob the panel has, or on none (protocol version
        // 13): not an encoder (2), a push (3) or the expression pedal (4)
        if (c.kind > 3 || c.binding > 1 || c.macroRole > 5 || c.curve > 6) return Error::BadControl;
        if (c.binding == 1 && c.control >= NUM_PANEL_KNOBS) return Error::BadControl;
        // A row below the row limit (protocol version 17; the display scrolls
        // through them), the next free one (hidden if none is) or hidden
        if (c.displayRow >= NUM_PARAMETER_ROWS && c.displayRow != kRowAuto && c.displayRow != kRowHidden) {
            return Error::BadControl;
        }
        if (!Finite(c.min) || !Finite(c.max) || !Finite(c.def) || !Finite(c.step) || !Finite(c.scale)) {
            return Error::BadControl;
        }
        if (c.min > c.max || c.def < c.min || c.def > c.max) return Error::BadControl;
        if (!IsText(c.name, kNameLen, false) || !IsText(c.altName, kNameLen, true)) return Error::BadString;
        if ((c.binding == 0) != (c.control == kNone)) return Error::BadControl;
        if (c.kind == 1) {
            if (c.optionCount == 0 || c.optionCount > kMaxOptions) return Error::BadControl;
            if (c.min != 0.0f || c.max != static_cast<float>(c.optionCount - 1)) return Error::BadControl;
            if (c.def != std::floor(c.def)) return Error::BadControl;
            for (size_t o = 0; o < c.optionCount; o++) {
                if (!IsText(c.options[o].display, kOptionLen, false) ||
                    !IsText(c.options[o].label, kNameLen, true)) {
                    return Error::BadString;
                }
            }
        } else if (c.optionCount != 0) {
            return Error::BadControl;
        }
        if (c.kind == 3 && (c.min != std::floor(c.min) || c.max != std::floor(c.max) || c.def != std::floor(c.def))) {
            return Error::BadControl;
        }
        if (c.kind != 2 && (c.modeToggle != kNone || c.tempoLink != kNone || c.altName[0] != '\0')) {
            return Error::BadControl;
        }
    }
    for (const Control& c : spec.controls) {
        if (c.modeToggle != kNone) {
            const Control* t = spec.FindControl(c.modeToggle);
            if (!t || t->kind != 1 || t->optionCount != 2) return Error::BadReference;
        }
        if (c.tempoLink != kNone) {
            const Control* t = spec.FindControl(c.tempoLink);
            if (!t || t->kind != 0 || c.modeToggle == kNone) return Error::BadReference;
        }
    }

    for (const Mapping& m : spec.mappings) {
        if (!spec.FindControl(m.control) || m.node >= n) return Error::BadReference;
        if (m.kind != MappingKind::Linear && m.kind != MappingKind::Reciprocal) return Error::BadControl;
        if (!Finite(m.scale) || !Finite(m.offset)) return Error::BadControl;
        if (m.condControl != kNone) {
            const Control* c = spec.FindControl(m.condControl);
            if (!c || c->kind != 1 || m.condOption >= c->optionCount) return Error::BadReference;
        }
    }

    for (size_t i = 0; i < spec.starts.size(); i++) {
        const Fixed& s = spec.starts[i];
        if (s.node == 0 || s.node >= n) return Error::BadReference;  // A control's default is its own
        if (!Finite(s.value)) return Error::BadControl;
        for (size_t j = 0; j < i; j++) {
            if (spec.starts[j].node == s.node && spec.starts[j].id == s.id) return Error::BadControl;
        }
        for (const Fixed& f : spec.fixed) {
            if (f.node == s.node && f.id == s.id) return Error::BadControl;  // Fixed, so not editable
        }
    }

    if (spec.tempoControl != kNone) {
        const Control* t = spec.FindControl(spec.tempoControl);
        if (!t || t->kind != 0) return Error::BadReference;
    }
    if ((spec.envelopeNode != kNone && spec.envelopeNode >= n) ||
        (spec.pulseNode != kNone && spec.pulseNode >= n)) {
        return Error::BadReference;
    }
    return Error::None;
}

size_t Encode(const Spec& spec, uint8_t* buf, size_t cap) {
    Writer w(buf, cap);
    w.U8(spec.starts.empty() ? kFormatPlain : kFormat);  // So a chain without starts reads on older firmware
    w.Str(spec.key, kKeyLen);
    w.Str(spec.name, kNameLen);
    w.U16(spec.schemaVersion);
    w.U8(spec.flags);
    w.U8(spec.tempoControl);
    w.U8(spec.envelopeNode);
    w.U8(spec.pulseNode);

    w.U8(static_cast<uint8_t>(spec.nodes.size()));
    for (const Node& node : spec.nodes) {
        w.U8(static_cast<uint8_t>(node.kind));
        w.U8(node.parent);
        if (node.kind == NodeKind::Effect) w.Str(node.key, kKeyLen);
    }

    w.U8(static_cast<uint8_t>(spec.fixed.size()));
    for (const Fixed& f : spec.fixed) {
        w.U8(f.node);
        w.U8(f.id);
        w.F32(f.value);
    }

    w.U8(static_cast<uint8_t>(spec.controls.size()));
    for (const Control& c : spec.controls) {
        size_t lengthAt = w.Pos();
        w.U16(0);  // Length of what follows, patched below
        size_t start = w.Pos();
        w.U8(c.id);
        w.U8(c.kind);
        w.U8(c.flags);
        w.U8(c.binding);
        w.U8(c.control);
        w.U8(c.curve);
        w.U8(c.macroRole);
        w.U8(c.displayRow);
        w.F32(c.min);
        w.F32(c.max);
        w.F32(c.def);
        w.F32(c.step);
        w.F32(c.scale);
        w.Str(c.name, kNameLen);
        w.Str(c.altName, kNameLen);
        w.U8(c.modeToggle);
        w.U8(c.tempoLink);
        w.U8(c.optionCount);
        for (size_t o = 0; o < c.optionCount && o < kMaxOptions; o++) {
            w.Str(c.options[o].display, kOptionLen);
            w.Str(c.options[o].label, kNameLen);
        }
        w.PatchU16(lengthAt, static_cast<uint16_t>(w.Pos() - start));
    }

    w.U8(static_cast<uint8_t>(spec.mappings.size()));
    for (const Mapping& m : spec.mappings) {
        w.U8(m.control);
        w.U8(m.node);
        w.U8(m.id);
        w.U8(static_cast<uint8_t>(m.kind));
        w.F32(m.scale);
        w.F32(m.offset);
        w.U8(m.condControl);
        w.U8(m.condOption);
    }
    if (!spec.starts.empty()) {
        w.U8(static_cast<uint8_t>(spec.starts.size()));
        for (const Fixed& s : spec.starts) {
            w.U8(s.node);
            w.U8(s.id);
            w.F32(s.value);
        }
    }
    return w.Ok() ? w.Pos() : 0;
}

Error Decode(const uint8_t* buf, size_t len, Spec& spec) {
    spec = Spec();
    Reader r(buf, len);
    Error e;
    uint8_t format;
    if (!r.U8(format)) return Error::Truncated;
    if (format != kFormat && format != kFormatPlain) return Error::BadFormat;
    if ((e = r.Str(spec.key, kKeyLen)) != Error::None) return e;
    if ((e = r.Str(spec.name, kNameLen)) != Error::None) return e;
    if (!r.U16(spec.schemaVersion) || !r.U8(spec.flags) || !r.U8(spec.tempoControl) ||
        !r.U8(spec.envelopeNode) || !r.U8(spec.pulseNode)) {
        return Error::Truncated;
    }

    uint8_t count;
    if (!r.U8(count)) return Error::Truncated;
    if (count > kMaxNodes) return Error::TooMany;
    spec.nodes.resize(count);
    for (Node& node : spec.nodes) {
        uint8_t kind;
        if (!r.U8(kind) || !r.U8(node.parent)) return Error::Truncated;
        if (kind > static_cast<uint8_t>(NodeKind::Split)) return Error::BadTree;
        node.kind = static_cast<NodeKind>(kind);
        if (node.kind == NodeKind::Effect && (e = r.Str(node.key, kKeyLen)) != Error::None) return e;
    }

    if (!r.U8(count)) return Error::Truncated;
    if (count > kMaxFixed) return Error::TooMany;
    spec.fixed.resize(count);
    for (Fixed& f : spec.fixed) {
        if (!r.U8(f.node) || !r.U8(f.id) || !r.F32(f.value)) return Error::Truncated;
    }

    if (!r.U8(count)) return Error::Truncated;
    if (count > kMaxControls) return Error::TooMany;
    spec.controls.resize(count);
    for (Control& c : spec.controls) {
        uint16_t length;
        if (!r.U16(length)) return Error::Truncated;
        size_t end = r.Pos() + length;
        if (end > r.Len()) return Error::Truncated;
        if (!r.U8(c.id) || !r.U8(c.kind) || !r.U8(c.flags) || !r.U8(c.binding) || !r.U8(c.control) ||
            !r.U8(c.curve) || !r.U8(c.macroRole) || !r.U8(c.displayRow) || !r.F32(c.min) || !r.F32(c.max) ||
            !r.F32(c.def) || !r.F32(c.step) || !r.F32(c.scale)) {
            return Error::Truncated;
        }
        if ((e = r.Str(c.name, kNameLen)) != Error::None) return e;
        if ((e = r.Str(c.altName, kNameLen)) != Error::None) return e;
        if (!r.U8(c.modeToggle) || !r.U8(c.tempoLink) || !r.U8(c.optionCount)) return Error::Truncated;
        if (c.optionCount > kMaxOptions) return Error::TooMany;
        for (size_t o = 0; o < c.optionCount; o++) {
            if ((e = r.Str(c.options[o].display, kOptionLen)) != Error::None) return e;
            if ((e = r.Str(c.options[o].label, kNameLen)) != Error::None) return e;
        }
        if (r.Pos() > end) return Error::Truncated;
        r.Seek(end);  // Fields added by a later version are skipped
    }

    if (!r.U8(count)) return Error::Truncated;
    if (count > kMaxMappings) return Error::TooMany;
    spec.mappings.resize(count);
    for (Mapping& m : spec.mappings) {
        uint8_t kind;
        if (!r.U8(m.control) || !r.U8(m.node) || !r.U8(m.id) || !r.U8(kind) || !r.F32(m.scale) ||
            !r.F32(m.offset) || !r.U8(m.condControl) || !r.U8(m.condOption)) {
            return Error::Truncated;
        }
        if (kind > 1) return Error::BadControl;
        m.kind = static_cast<MappingKind>(kind);
    }
    if (format >= 2) {
        if (!r.U8(count)) return Error::Truncated;
        if (count > kMaxStarts) return Error::TooMany;
        spec.starts.resize(count);
        for (Fixed& s : spec.starts) {
            if (!r.U8(s.node) || !r.U8(s.id) || !r.F32(s.value)) return Error::Truncated;
        }
    }
    if (r.Pos() != len) return Error::Truncated;
    return Validate(spec);
}

} // namespace chain
} // namespace perspective
