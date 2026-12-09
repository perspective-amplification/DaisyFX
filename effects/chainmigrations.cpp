// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "chainmigrations.h"

#include "chaineffect.h"
#include "../preset.h"

#include <cstring>

namespace perspective {

namespace {

void Set(ChainEffect& chain, uint8_t id, float value) {
    if (EffectParameter* p = chain.FindParameterById(id)) p->SetValue(value);
}

// Streets, before it became a chain: Time (6) held the beat in ms in both
// modes, and in time mode Delay 1 played Time x K5's note (2); in tempo mode
// the note was forced to 3/16. Perc (7) was Delay 2's time in ms, apart from
// the tempo. Now a Tempo control (9) holds the BPM, Delay 1 plays Time alone
// in time mode and K5's note in tempo mode, and Perc is Delay 2's ratio to
// the beat. A preset without Tempo is converted so it sounds as it did.
void MigrateStreets(ChainEffect& chain, const PresetData& preset) {
    constexpr uint8_t kNote = 2, kTime = 6, kPerc = 7, kMode = 8, kTempo = 9;
    if (PresetHasValue(preset, 0, kTempo)) return;
    float beatMs;
    if (!FindPresetValue(preset, 0, kTime, beatMs) || beatMs <= 0.0f) return;
    float mode = 1.0f, note = 2.0f, percMs;
    FindPresetValue(preset, 0, kMode, mode);
    FindPresetValue(preset, 0, kNote, note);

    Set(chain, kTempo, 60000.0f / beatMs);
    if (FindPresetValue(preset, 0, kPerc, percMs)) Set(chain, kPerc, percMs / beatMs);
    if (mode >= 0.5f) {
        Set(chain, kNote, 2.0f);
    } else {
        // A note's length in quarters, as TempoEffect::SubdivisionMultiplier()
        int index = static_cast<int>(note + 0.5f);
        float quarters = index >= 0 && index <= 7 ? static_cast<float>(index + 1) * 0.25f : 1.0f;
        Set(chain, kTime, beatMs * quarters);
    }
}

} // namespace

void MigrateChainPreset(ChainEffect& chain, const PresetData& preset) {
    if (std::strcmp(chain.GetTypeKey(), "streets") == 0) MigrateStreets(chain, preset);
}

} // namespace perspective
