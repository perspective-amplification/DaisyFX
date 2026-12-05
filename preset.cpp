// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "preset.h"
#include "effects/effect.h"
#include <cstring>

using namespace perspective;

void perspective::ApplyPresetValues(const PresetData& preset, Effect* effect) {
    if (!effect) return;
    for (size_t i = 0; i < effect->GetParameterCount(); i++) {
        EffectParameter* p = effect->GetParameter(i);
        if (p) p->SetValue(p->GetDefault());
    }
    size_t count = preset.paramCount < PRESET_MAX_PARAMS ? preset.paramCount : PRESET_MAX_PARAMS;
    for (size_t i = 0; i < count; i++) {
        EffectParameter* p = effect->FindParameterById(preset.params[i].id);
        if (p) p->SetValue(preset.params[i].value);
    }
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
        p.params[i].id = paramIds[i];
        p.params[i].value = paramValues[i];
    }
}
