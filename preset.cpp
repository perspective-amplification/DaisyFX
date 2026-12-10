// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "preset.h"
#include "effects/effect.h"
#include "effects/innerparameters.h"
#include "parameters/effectparameter.h"
#include <cmath>
#include <cstring>

using namespace perspective;

void perspective::ApplyPresetValues(const PresetData& preset, Effect* effect) {
    if (!effect) return;
    for (size_t i = 0; i < effect->GetParameterCount(); i++) {
        EffectParameter* p = effect->GetParameter(i);
        if (p && !p->IsInternal()) p->SetValue(p->GetDefault());
    }
    size_t count = preset.paramCount < PRESET_MAX_PARAMS ? preset.paramCount : PRESET_MAX_PARAMS;
    for (size_t i = 0; i < count; i++) {
        if (preset.params[i].node != 0) continue;
        EffectParameter* p = effect->FindParameterById(preset.params[i].id);
        if (p && !p->IsInternal()) p->SetValue(preset.params[i].value);
    }
    // A chain's editable inner parameters: saved or default, so what one
    // sound set does not carry into the next
    ForEachInnerParameter(effect, [&](uint8_t node, EffectParameter* p) {
        float value = p->GetDefault();
        FindPresetValue(preset, node, p->GetId(), value);
        p->SetValue(value);
    });
    effect->OnPresetApplied(preset);
}

bool perspective::PresetHasValue(const PresetData& preset, uint8_t node, uint8_t id) {
    float value;
    return FindPresetValue(preset, node, id, value);
}

bool perspective::FindPresetValue(const PresetData& preset, uint8_t node, uint8_t id, float& value) {
    size_t count = preset.paramCount < PRESET_MAX_PARAMS ? preset.paramCount : PRESET_MAX_PARAMS;
    for (size_t i = 0; i < count; i++) {
        if (preset.params[i].node == node && preset.params[i].id == id) {
            value = preset.params[i].value;
            return true;
        }
    }
    return false;
}

namespace {

bool IsKeyChar(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

bool IsNameChar(uint8_t c) {
    return c >= 0x20 && c <= 0x7E;
}

} // namespace

size_t perspective::EncodePreset(const PresetData& preset, uint8_t* buf, size_t cap) {
    size_t keyLen = strnlen(preset.effectKey, PRESET_KEY_LEN - 1);
    size_t nameLen = strnlen(preset.name, PRESET_NAME_LEN - 1);
    size_t count = preset.paramCount < PRESET_MAX_PARAMS ? preset.paramCount : PRESET_MAX_PARAMS;
    size_t len = 1 + keyLen + 2 + 1 + nameLen + 1 + 6 * count;
    if (len > cap) return 0;

    size_t pos = 0;
    buf[pos++] = static_cast<uint8_t>(keyLen);
    std::memcpy(buf + pos, preset.effectKey, keyLen);
    pos += keyLen;
    buf[pos++] = static_cast<uint8_t>(preset.schemaVersion);
    buf[pos++] = static_cast<uint8_t>(preset.schemaVersion >> 8);
    buf[pos++] = static_cast<uint8_t>(nameLen);
    std::memcpy(buf + pos, preset.name, nameLen);
    pos += nameLen;
    buf[pos++] = static_cast<uint8_t>(count);
    for (size_t i = 0; i < count; i++) {
        buf[pos++] = preset.params[i].node;
        buf[pos++] = preset.params[i].id;
        uint32_t bits;
        std::memcpy(&bits, &preset.params[i].value, sizeof(bits));
        for (int b = 0; b < 4; b++) buf[pos++] = static_cast<uint8_t>(bits >> (8 * b));
    }
    return pos;
}

bool perspective::DecodePreset(const uint8_t* buf, size_t len, PresetData& preset) {
    std::memset(&preset, 0, sizeof(preset));
    size_t pos = 0;

    if (pos >= len) return false;
    size_t keyLen = buf[pos++];
    if (keyLen == 0 || keyLen > PRESET_KEY_LEN - 1 || pos + keyLen > len) return false;
    for (size_t i = 0; i < keyLen; i++) {
        if (!IsKeyChar(buf[pos + i])) return false;
        preset.effectKey[i] = static_cast<char>(buf[pos + i]);
    }
    pos += keyLen;

    if (pos + 3 > len) return false;
    preset.schemaVersion = static_cast<uint16_t>(buf[pos] | (buf[pos + 1] << 8));
    pos += 2;
    size_t nameLen = buf[pos++];
    if (nameLen > PRESET_NAME_LEN - 1 || pos + nameLen > len) return false;
    for (size_t i = 0; i < nameLen; i++) {
        if (!IsNameChar(buf[pos + i])) return false;
        preset.name[i] = static_cast<char>(buf[pos + i]);
    }
    pos += nameLen;

    if (pos + 1 > len) return false;
    size_t count = buf[pos++];
    if (count > PRESET_MAX_PARAMS || pos + 6 * count != len) return false;
    for (size_t i = 0; i < count; i++) {
        preset.params[i].node = buf[pos++];
        preset.params[i].id = buf[pos++];
        uint32_t bits = static_cast<uint32_t>(buf[pos]) | (static_cast<uint32_t>(buf[pos + 1]) << 8) |
                        (static_cast<uint32_t>(buf[pos + 2]) << 16) | (static_cast<uint32_t>(buf[pos + 3]) << 24);
        std::memcpy(&preset.params[i].value, &bits, sizeof(bits));
        pos += 4;
    }
    preset.paramCount = static_cast<uint8_t>(count);
    preset.occupied = true;
    return true;
}

PresetCheck perspective::CheckPreset(const PresetData& preset, const std::vector<Effect*>& effects,
                                     int* effectIndex, bool checkValues) {
    int index = -1;
    for (size_t i = 0; i < effects.size(); i++) {
        if (effects[i] && std::strncmp(effects[i]->GetTypeKey(), preset.effectKey, PRESET_KEY_LEN) == 0) {
            index = static_cast<int>(i);
            break;
        }
    }
    if (index < 0) return PresetCheck::UnknownEffect;
    Effect* effect = effects[index];
    if (effect->GetSchemaVersion() != preset.schemaVersion) return PresetCheck::SchemaMismatch;

    if (checkValues) {
        if (preset.paramCount > PRESET_MAX_PARAMS) return PresetCheck::BadValue;
        for (size_t i = 0; i < preset.paramCount; i++) {
            const PresetParamData& v = preset.params[i];
            EffectParameter* p = v.node == 0 ? effect->FindParameterById(v.id) : FindInnerParameter(effect, v.node, v.id);
            if (!p || p->IsInternal() || !std::isfinite(v.value)) return PresetCheck::BadValue;
            if (v.node != 0 && !IsEditableInner(p)) return PresetCheck::BadValue;  // The chain sets it
            if (v.value < p->GetMin() || v.value > p->GetMax()) return PresetCheck::BadValue;
            ParameterKind kind = p->GetKind();
            if ((kind == ParameterKind::ENUM || kind == ParameterKind::INTEGER) &&
                v.value != std::floor(v.value)) {
                return PresetCheck::BadValue;
            }
            for (size_t j = 0; j < i; j++) {
                if (preset.params[j].node == v.node && preset.params[j].id == v.id) return PresetCheck::BadValue;
            }
        }
    }
    if (effectIndex) *effectIndex = index;
    return PresetCheck::Ok;
}

PresetBank::PresetBank() {
    Clear();
}

void PresetBank::Clear() {
    for (size_t i = 0; i < PRESET_COUNT; i++) {
        ClearSlot(i);
    }
}

void PresetBank::ClearSlot(size_t slot) {
    if (slot >= PRESET_COUNT) return;
    // Zero the whole slot, padding included, so saved sectors are deterministic
    std::memset(&presets_[slot], 0, sizeof(PresetData));
}

bool PresetBank::IsOccupied(size_t slot) const {
    if (slot >= PRESET_COUNT) return false;
    return presets_[slot].occupied;
}

const PresetData& PresetBank::Get(size_t slot) const {
    return presets_[slot < PRESET_COUNT ? slot : 0];
}

void PresetBank::Set(size_t slot, const PresetData& preset) {
    if (slot >= PRESET_COUNT) return;
    presets_[slot] = preset;
}

void PresetBank::Save(size_t slot, const char* effectKey, uint16_t schemaVersion, const char* name,
                      const uint8_t* paramIds, const float* paramValues, size_t paramCount) {
    if (slot >= PRESET_COUNT) return;
    ClearSlot(slot);
    PresetData& p = presets_[slot];
    p.occupied = true;
    strncpy(p.effectKey, effectKey, PRESET_KEY_LEN - 1);
    p.schemaVersion = schemaVersion;
    strncpy(p.name, name, PRESET_NAME_LEN - 1);
    p.paramCount = static_cast<uint8_t>(paramCount < PRESET_MAX_PARAMS ? paramCount : PRESET_MAX_PARAMS);
    for (size_t i = 0; i < p.paramCount; i++) {
        p.params[i].node = 0;
        p.params[i].id = paramIds[i];
        p.params[i].value = paramValues[i];
    }
}

static_assert(PRESET_KEY_LEN == config::kKeyLen, "a sound names its chain as a preset its effect");

PresetCheck perspective::CheckSound(const config::Sound& sound, const std::vector<Effect*>& effects) {
    PresetData preset{};
    preset.occupied = true;
    std::memcpy(preset.effectKey, sound.chain, PRESET_KEY_LEN);  // Same length, NUL-terminated
    if (sound.values.size() > PRESET_MAX_PARAMS) return PresetCheck::BadValue;
    preset.paramCount = static_cast<uint8_t>(sound.values.size());
    for (size_t i = 0; i < sound.values.size(); i++) {
        preset.params[i] = {sound.values[i].node, sound.values[i].id, sound.values[i].value};
    }
    int index = -1;
    PresetCheck check = CheckPreset(preset, effects, &index, false);
    if (check == PresetCheck::UnknownEffect) return check;
    if (sound.values.empty()) return PresetCheck::Ok;
    preset.schemaVersion = sound.schemaVersion;
    return CheckPreset(preset, effects, nullptr, true);
}
