// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "sounds.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/link/log.h"
#include "core/link/pages.h"
#include "effects/effect.h"
#include "effects/innerparameters.h"
#include "parameters/effectparameter.h"

using namespace perspective;

namespace {

static_assert(PRESET_KEY_LEN == config::kKeyLen && PRESET_NAME_LEN == config::kNameLen &&
                  PRESET_MAX_PARAMS == config::kMaxValues,
              "a sound holds what a preset holds");

PresetData ToPreset(const config::Sound& sound) {
    PresetData preset{};
    preset.occupied = true;
    std::memcpy(preset.effectKey, sound.chain, PRESET_KEY_LEN);
    std::memcpy(preset.name, sound.name, PRESET_NAME_LEN);
    preset.schemaVersion = sound.schemaVersion;
    size_t count = sound.values.size() < PRESET_MAX_PARAMS ? sound.values.size() : PRESET_MAX_PARAMS;
    preset.paramCount = static_cast<uint8_t>(count);
    for (size_t i = 0; i < count; i++) {
        preset.params[i] = {sound.values[i].node, sound.values[i].id, sound.values[i].value};
    }
    return preset;
}

bool Same(float a, float b, const EffectParameter* p) {
    // Values are stored and applied as floats, so a saved value comes back
    // exactly; the tolerance only absorbs a knob's last bit of noise
    return std::fabs(a - b) <= 1e-6f * (p->GetMax() - p->GetMin());
}

// Whether a parameter's value differs from what the sound sets it to: its
// saved value, or its default
bool Differs(const config::Sound& sound, uint8_t node, const EffectParameter* p) {
    float saved = p->GetDefault();
    for (const config::SoundValue& v : sound.values) {
        if (v.node == node && v.id == p->GetId()) {
            saved = v.value;
            break;
        }
    }
    // As applied: the parameter clamps what it is given
    saved = saved < p->GetMin() ? p->GetMin() : saved > p->GetMax() ? p->GetMax() : saved;
    return !Same(p->GetValue(), saved, p);
}

} // namespace

int perspective::FindChainForSound(const config::Sound& sound, const std::vector<Effect*>& effects) {
    for (size_t i = 0; i < effects.size(); i++) {
        if (effects[i] && std::strncmp(effects[i]->GetTypeKey(), sound.chain, config::kKeyLen) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool perspective::SoundIsPlayable(const config::Sound& sound, const std::vector<Effect*>& effects) {
    int index = FindChainForSound(sound, effects);
    if (index < 0) return false;
    return sound.values.empty() || effects[index]->GetSchemaVersion() == sound.schemaVersion;
}

size_t perspective::CaptureSound(Effect* effect, config::Sound& sound) {
    std::strncpy(sound.chain, effect->GetTypeKey(), config::kKeyLen - 1);
    sound.chain[config::kKeyLen - 1] = '\0';
    sound.schemaVersion = effect->GetSchemaVersion();
    sound.values.clear();
    for (size_t i = 0; i < effect->GetParameterCount() && sound.values.size() < config::kMaxValues; i++) {
        EffectParameter* p = effect->GetParameter(i);
        if (!p || p->IsInternal()) continue;
        sound.values.push_back({0, p->GetId(), p->GetValue()});
    }
    // A chain's editable inner parameters, only where changed: most stay at
    // their defaults, and a sound holds at most kMaxValues
    size_t dropped = 0;
    ForEachInnerParameter(effect, [&](uint8_t node, EffectParameter* p) {
        if (Same(p->GetValue(), p->GetDefault(), p)) return;
        if (sound.values.size() < config::kMaxValues) {
            sound.values.push_back({node, p->GetId(), p->GetValue()});
        } else {
            dropped++;
        }
    });
    if (dropped > 0) {
        logging::Warn("Sound %s: %u changed inner values not saved; a sound holds %u", sound.chain,
                      static_cast<unsigned>(dropped), static_cast<unsigned>(config::kMaxValues));
    }
    return dropped;
}

void perspective::ApplySound(const config::Sound& sound, Effect* effect) {
    if (!effect) return;
    static PresetData preset;  // About 430 bytes: not on the stack
    preset = ToPreset(sound);
    ApplyPresetValues(preset, effect);
}

bool perspective::SoundDiffers(const config::Sound& sound, Effect* effect, const EffectParameter* ignore) {
    if (!effect) return false;
    for (size_t i = 0; i < effect->GetParameterCount(); i++) {
        EffectParameter* p = effect->GetParameter(i);
        if (!p || p->IsInternal() || p == ignore) continue;
        if (Differs(sound, 0, p)) return true;
    }
    bool differs = false;
    ForEachInnerParameter(effect, [&](uint8_t node, EffectParameter* p) {
        if (!differs && p != ignore && Differs(sound, node, p)) differs = true;
    });
    return differs;
}

const char* perspective::SoundDisplayName(const config::Sound& sound, const std::vector<Effect*>& effects) {
    if (sound.name[0] != '\0') return sound.name;
    int index = FindChainForSound(sound, effects);
    return index >= 0 ? effects[index]->GetName() : sound.chain;
}

void perspective::NameForCopy(const char* base, const std::vector<config::Sound>& sounds, char* out, size_t cap) {
    if (cap == 0) return;
    // A copy of "Sandman 2" is "Sandman 3", not "Sandman 2 2"
    char stem[config::kNameLen];
    std::snprintf(stem, sizeof(stem), "%s", base);
    size_t len = std::strlen(stem);
    size_t digits = len;
    while (digits > 0 && stem[digits - 1] >= '0' && stem[digits - 1] <= '9') digits--;
    if (digits < len && digits > 1 && stem[digits - 1] == ' ') stem[digits - 1] = '\0';

    for (int n = 2; n < 1000; n++) {
        char suffix[8];
        std::snprintf(suffix, sizeof(suffix), " %d", n);
        size_t room = cap - 1 < config::kNameLen - 1 ? cap - 1 : config::kNameLen - 1;
        size_t keep = std::strlen(stem);
        if (keep + std::strlen(suffix) > room) keep = room - std::strlen(suffix);
        std::snprintf(out, cap, "%.*s%s", static_cast<int>(keep), stem, suffix);
        bool used = false;
        for (const config::Sound& s : sounds) {
            if (std::strncmp(s.name, out, config::kNameLen) == 0) {
                used = true;
                break;
            }
        }
        if (!used) return;
    }
}

std::vector<config::Sound> perspective::ConvertPresets(const PresetBank& bank,
                                                       const std::vector<config::Sound>& defaults,
                                                       const std::vector<Effect*>& effects) {
    std::vector<config::Sound> sounds;
    for (size_t slot = 0; slot < PRESET_COUNT; slot++) {
        if (!bank.IsOccupied(slot)) continue;
        const PresetData& preset = bank.Get(slot);
        config::Sound sound;
        std::memcpy(sound.chain, preset.effectKey, config::kKeyLen);
        sound.chain[config::kKeyLen - 1] = '\0';
        std::memcpy(sound.name, preset.name, config::kNameLen);
        sound.name[config::kNameLen - 1] = '\0';
        sound.schemaVersion = preset.schemaVersion;
        size_t count = preset.paramCount < PRESET_MAX_PARAMS ? preset.paramCount : PRESET_MAX_PARAMS;
        for (size_t i = 0; i < count; i++) {
            sound.values.push_back({preset.params[i].node, preset.params[i].id, preset.params[i].value});
        }

        // Left out if it plays exactly as the chain's defaults
        int index = FindChainForSound(sound, effects);
        if (index >= 0 && effects[index]->GetSchemaVersion() == sound.schemaVersion) {
            config::Sound defaultsOnly;
            std::memcpy(defaultsOnly.chain, sound.chain, config::kKeyLen);
            bool atDefaults = true;
            for (const config::SoundValue& v : sound.values) {
                EffectParameter* p = v.node == 0 ? effects[index]->FindParameterById(v.id) : nullptr;
                if (p && !p->IsInternal() && !Same(v.value, p->GetDefault(), p)) {
                    atDefaults = false;
                    break;
                }
            }
            if (atDefaults) continue;
        }
        sounds.push_back(sound);
    }
    for (const config::Sound& sound : defaults) {
        if (sounds.size() >= config::kMaxSounds) break;
        sounds.push_back(sound);
    }
    return sounds;
}

size_t perspective::WriteSoundsPage(const uint8_t* record, size_t size, uint16_t version, uint16_t start,
                                    uint8_t* buf, size_t cap) {
    const uint8_t header[] = {static_cast<uint8_t>(version), static_cast<uint8_t>(version >> 8)};
    return link::WritePage(header, sizeof(header), record, size, start, buf, cap);
}

int perspective::FindUnfitSound(const std::vector<config::Sound>& sounds, const std::vector<Effect*>& effects) {
    if (sounds.empty()) return 0;
    for (size_t i = 0; i < sounds.size(); i++) {
        PresetCheck check = CheckSound(sounds[i], effects);
        if (check != PresetCheck::Ok && check != PresetCheck::UnknownEffect && check != PresetCheck::SchemaMismatch) {
            return static_cast<int>(i);
        }
    }
    return -1;
}
