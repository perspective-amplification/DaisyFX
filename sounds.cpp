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

const char* perspective::SoundCheckText(SoundCheck check) {
    switch (check) {
        case SoundCheck::Ok:             return "fits its chain";
        case SoundCheck::UnknownEffect:  return "no such chain";
        case SoundCheck::SchemaMismatch: return "saved with another schema version";
        case SoundCheck::BadValue:       return "a value the chain cannot take";
    }
    return "?";
}

bool perspective::SoundIsPlayable(const config::Sound& sound, const std::vector<Effect*>& effects) {
    return CheckSound(sound, effects) == SoundCheck::Ok;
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
    for (size_t i = 0; i < effect->GetParameterCount(); i++) {
        EffectParameter* p = effect->GetParameter(i);
        if (p && !p->IsInternal()) p->SetValue(p->GetDefault());
    }
    for (const config::SoundValue& v : sound.values) {
        if (v.node != 0) continue;
        EffectParameter* p = effect->FindParameterById(v.id);
        if (p && !p->IsInternal()) p->SetValue(v.value);
    }
    ForEachInnerParameter(effect, [&](uint8_t node, EffectParameter* p) {
        float value = p->GetDefault();
        for (const config::SoundValue& v : sound.values) {
            if (v.node == node && v.id == p->GetId()) {
                value = v.value;
                break;
            }
        }
        p->SetValue(value);
    });
}

SoundCheck perspective::CheckSound(const config::Sound& sound, const std::vector<Effect*>& effects) {
    int index = FindChainForSound(sound, effects);
    if (index < 0) return SoundCheck::UnknownEffect;
    if (sound.values.empty()) return SoundCheck::Ok;
    Effect* effect = effects[index];
    if (effect->GetSchemaVersion() != sound.schemaVersion) return SoundCheck::SchemaMismatch;
    if (sound.values.size() > config::kMaxValues) return SoundCheck::BadValue;
    for (size_t i = 0; i < sound.values.size(); i++) {
        const config::SoundValue& v = sound.values[i];
        EffectParameter* p = v.node == 0 ? effect->FindParameterById(v.id) : FindInnerParameter(effect, v.node, v.id);
        if (!p || p->IsInternal() || !std::isfinite(v.value)) return SoundCheck::BadValue;
        if (v.node != 0 && !IsEditableInner(p)) return SoundCheck::BadValue;  // The chain sets it
        if (v.value < p->GetMin() || v.value > p->GetMax()) return SoundCheck::BadValue;
        ParameterKind kind = p->GetKind();
        if ((kind == ParameterKind::ENUM || kind == ParameterKind::INTEGER) && v.value != std::floor(v.value)) {
            return SoundCheck::BadValue;
        }
        for (size_t j = 0; j < i; j++) {
            if (sound.values[j].node == v.node && sound.values[j].id == v.id) return SoundCheck::BadValue;
        }
    }
    return SoundCheck::Ok;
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

size_t perspective::WriteSoundsPage(const uint8_t* record, size_t size, uint16_t version, uint16_t start,
                                    uint8_t* buf, size_t cap) {
    const uint8_t header[] = {static_cast<uint8_t>(version), static_cast<uint8_t>(version >> 8)};
    return link::WritePage(header, sizeof(header), record, size, start, buf, cap);
}

int perspective::FindUnfitSound(const std::vector<config::Sound>& sounds, const std::vector<Effect*>& effects) {
    if (sounds.empty()) return 0;
    for (size_t i = 0; i < sounds.size(); i++) {
        SoundCheck check = CheckSound(sounds[i], effects);
        if (check != SoundCheck::Ok && check != SoundCheck::UnknownEffect && check != SoundCheck::SchemaMismatch) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool perspective::ConfigurationReplacesChangedList(const config::Configuration& configuration, uint16_t pageVersion,
                                      uint16_t currentVersion) {
    return !configuration.sounds.empty() && pageVersion != currentVersion;
}

uint16_t perspective::SoundListVersionStart(uint32_t random) {
    return random == 0 ? 1 : static_cast<uint16_t>(random & 0xFFFF);
}
