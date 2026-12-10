// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "config.h"

#include <cmath>
#include <cstring>

#include "../chain/chain.h"

namespace perspective {
namespace config {

// Layout, little-endian (tools/chains/chainc.py writes the same):
//
//   u8 format, str name
//   u8 chain count, then each: u8 kind, str key, and for a chain u16 length
//      and the chain record
//   u8 sound count, then each: str chain key, str name, u8 flags,
//      u16 schema version, u8 value count, then each value: u8 node, u8 id,
//      f32 value
//
// A str is a u8 length then that many bytes, without a NUL.

namespace {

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
    void Bytes(const uint8_t* data, size_t n) {
        if (Room(n)) {
            std::memcpy(buf_ + pos_, data, n);
            pos_ += n;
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
    // Points at the next n bytes and skips them; nullptr if there are fewer
    const uint8_t* Take(size_t n) {
        if (pos_ + n > len_) return nullptr;
        const uint8_t* p = buf_ + pos_;
        pos_ += n;
        return p;
    }
    bool AtEnd() const { return pos_ == len_; }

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

// Printable ASCII, possibly empty
bool IsText(const char* s) {
    size_t n = strnlen(s, kNameLen);
    if (n >= kNameLen) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

Error DecodeChain(Reader& r, ChainEntry& entry) {
    uint8_t kind;
    if (!r.U8(kind)) return Error::Truncated;
    if (kind > static_cast<uint8_t>(ChainKind::Chain)) return Error::BadFormat;
    entry.kind = static_cast<ChainKind>(kind);
    if (Error e = r.Str(entry.key, kKeyLen); e != Error::None) return e;
    if (!IsKey(entry.key)) return Error::BadString;
    if (entry.kind == ChainKind::Effect) return Error::None;

    uint16_t size;
    if (!r.U16(size)) return Error::Truncated;
    const uint8_t* record = r.Take(size);
    if (!record) return Error::Truncated;
    chain::Spec spec;
    if (chain::Decode(record, size, spec) != chain::Error::None) return Error::BadChain;
    if (std::strcmp(spec.key, entry.key) != 0) return Error::BadChain;
    entry.record = record;
    entry.recordSize = size;
    return Error::None;
}

Error DecodeSound(Reader& r, Sound& sound) {
    if (Error e = r.Str(sound.chain, kKeyLen); e != Error::None) return e;
    if (!IsKey(sound.chain)) return Error::BadString;
    if (Error e = r.Str(sound.name, kNameLen); e != Error::None) return e;
    if (!IsText(sound.name)) return Error::BadString;
    uint8_t count;
    if (!r.U8(sound.flags) || !r.U16(sound.schemaVersion) || !r.U8(count)) return Error::Truncated;
    if (count > kMaxValues) return Error::TooMany;
    sound.values.resize(count);
    for (size_t i = 0; i < count; i++) {
        SoundValue& v = sound.values[i];
        if (!r.U8(v.node) || !r.U8(v.id) || !r.F32(v.value)) return Error::Truncated;
        if (!std::isfinite(v.value)) return Error::BadValue;
        for (size_t j = 0; j < i; j++) {
            if (sound.values[j].node == v.node && sound.values[j].id == v.id) return Error::BadValue;
        }
    }
    return Error::None;
}

void EncodeSound(Writer& w, const Sound& sound) {
    w.Str(sound.chain, kKeyLen);
    w.Str(sound.name, kNameLen);
    w.U8(sound.flags);
    w.U16(sound.schemaVersion);
    w.U8(static_cast<uint8_t>(sound.values.size()));
    for (const SoundValue& v : sound.values) {
        w.U8(v.node);
        w.U8(v.id);
        w.F32(v.value);
    }
}

} // namespace

int Configuration::FindChain(const char* key) const {
    for (size_t i = 0; i < chains.size(); i++) {
        if (std::strcmp(chains[i].key, key) == 0) return static_cast<int>(i);
    }
    return -1;
}

const char* ErrorName(Error error) {
    switch (error) {
        case Error::None: return "none";
        case Error::Truncated: return "truncated";
        case Error::BadFormat: return "bad format";
        case Error::BadString: return "bad string";
        case Error::TooMany: return "too many entries";
        case Error::DuplicateKey: return "two chains with one key";
        case Error::BadChain: return "bad chain record";
        case Error::BadReference: return "sound names a missing chain";
        case Error::BadValue: return "bad value";
    }
    return "unknown";
}

Error Decode(const uint8_t* buf, size_t len, Configuration& configuration) {
    Reader r(buf, len);
    uint8_t format;
    if (!r.U8(format)) return Error::Truncated;
    if (format != kFormat) return Error::BadFormat;
    if (Error e = r.Str(configuration.name, kNameLen); e != Error::None) return e;
    if (!IsText(configuration.name)) return Error::BadString;

    uint8_t count;
    if (!r.U8(count)) return Error::Truncated;
    if (count > kMaxChains) return Error::TooMany;
    configuration.chains.assign(count, ChainEntry{});
    for (size_t i = 0; i < count; i++) {
        if (Error e = DecodeChain(r, configuration.chains[i]); e != Error::None) return e;
        for (size_t j = 0; j < i; j++) {
            if (std::strcmp(configuration.chains[j].key, configuration.chains[i].key) == 0) {
                return Error::DuplicateKey;
            }
        }
    }

    if (!r.U8(count)) return Error::Truncated;
    if (count > kMaxSounds) return Error::TooMany;
    configuration.sounds.assign(count, Sound{});
    for (size_t i = 0; i < count; i++) {
        if (Error e = DecodeSound(r, configuration.sounds[i]); e != Error::None) return e;
        if (configuration.FindChain(configuration.sounds[i].chain) < 0) return Error::BadReference;
    }
    return r.AtEnd() ? Error::None : Error::Truncated;
}

size_t Encode(const Configuration& configuration, uint8_t* buf, size_t cap) {
    if (configuration.chains.size() > kMaxChains || configuration.sounds.size() > kMaxSounds) return 0;
    Writer w(buf, cap);
    w.U8(kFormat);
    w.Str(configuration.name, kNameLen);
    w.U8(static_cast<uint8_t>(configuration.chains.size()));
    for (const ChainEntry& entry : configuration.chains) {
        w.U8(static_cast<uint8_t>(entry.kind));
        w.Str(entry.key, kKeyLen);
        if (entry.kind == ChainKind::Chain) {
            if (entry.recordSize > 0xFFFF) return 0;
            w.U16(static_cast<uint16_t>(entry.recordSize));
            w.Bytes(entry.record, entry.recordSize);
        }
    }
    w.U8(static_cast<uint8_t>(configuration.sounds.size()));
    for (const Sound& sound : configuration.sounds) {
        if (sound.values.size() > kMaxValues) return 0;
        EncodeSound(w, sound);
    }
    return w.Ok() ? w.Pos() : 0;
}

Error DecodeSoundList(const uint8_t* buf, size_t len, std::vector<Sound>& sounds) {
    Reader r(buf, len);
    uint8_t format, count;
    if (!r.U8(format)) return Error::Truncated;
    if (format != kSoundListFormat) return Error::BadFormat;
    if (!r.U8(count)) return Error::Truncated;
    if (count > kMaxSounds) return Error::TooMany;
    sounds.assign(count, Sound{});
    for (size_t i = 0; i < count; i++) {
        if (Error e = DecodeSound(r, sounds[i]); e != Error::None) return e;
    }
    return r.AtEnd() ? Error::None : Error::Truncated;
}

size_t EncodeSoundList(const std::vector<Sound>& sounds, uint8_t* buf, size_t cap) {
    if (sounds.size() > kMaxSounds) return 0;
    Writer w(buf, cap);
    w.U8(kSoundListFormat);
    w.U8(static_cast<uint8_t>(sounds.size()));
    for (const Sound& sound : sounds) {
        if (sound.values.size() > kMaxValues) return 0;
        EncodeSound(w, sound);
    }
    return w.Ok() ? w.Pos() : 0;
}

} // namespace config
} // namespace perspective
