// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_PRESET_H
#define PERSPECTIVE_PRESET_H

#include <cstddef>
#include <cstdint>

namespace perspective {

class Effect;

static constexpr size_t PRESET_COUNT = 16;
static constexpr size_t PRESET_MAX_PARAMS = 16;
static constexpr size_t PRESET_NAME_LEN = 24;
static constexpr size_t PRESET_KEY_LEN = 16;   // Effect type key, NUL-terminated

// One stored parameter value, identified by the parameter's stable ID
// (Effect::AddParameter), not by its position.
struct PresetParamData {
    uint8_t id;
    float value;
};

// A preset names its effect by type key and records the effect's schema
// version. This struct is also the flash layout (see kPresetVersion in
// perspective.cpp): change it only together with that version.
struct PresetData {
    bool occupied;
    char effectKey[PRESET_KEY_LEN];
    uint16_t schemaVersion;
    char name[PRESET_NAME_LEN];
    uint8_t paramCount;
    PresetParamData params[PRESET_MAX_PARAMS];
};

// Sets an effect's parameters from a preset, by ID. A parameter the preset
// does not mention (added after it was saved) takes its default; IDs the
// effect does not have are ignored. The caller checks the effect key and
// schema version first.
void ApplyPresetValues(const PresetData& preset, Effect* effect);

class PresetBank {
public:
    PresetBank();

    void Clear();
    void ClearSlot(size_t slot);
    bool IsOccupied(size_t slot) const;
    const PresetData& Get(size_t slot) const;
    void Save(size_t slot, const char* effectKey, uint16_t schemaVersion, const char* name,
              const uint8_t* paramIds, const float* paramValues, size_t paramCount);

private:
    PresetData presets_[PRESET_COUNT];
};

} // namespace perspective

#endif // PERSPECTIVE_PRESET_H
