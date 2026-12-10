// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_PRESET_H
#define PERSPECTIVE_PRESET_H

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/config/config.h"

namespace perspective {

class Effect;

static constexpr size_t PRESET_COUNT = 16;
static constexpr size_t PRESET_MAX_PARAMS = 64; // Stored values per preset
static constexpr size_t PRESET_NAME_LEN = 24;   // Name, NUL-terminated
static constexpr size_t PRESET_KEY_LEN = 16;    // Effect type key, NUL-terminated

// One stored parameter value, identified by the node it belongs to in the
// effect's tree (0 is the effect itself; see core/describe) and the
// parameter's stable ID (Effect::AddParameter), not by its position.
struct PresetParamData {
    uint8_t node;
    uint8_t id;
    float value;
};

// A preset names its effect by type key and records the effect's schema
// version. This is the RAM model; in flash and over the control link a
// preset is a record (EncodePreset()).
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
// effect does not have are ignored. Only node 0 values are applied: a
// compound sets its children from its own parameters. The caller checks the
// effect key and schema version first.
void ApplyPresetValues(const PresetData& preset, Effect* effect);

// Whether a preset stores a value for (node, parameter ID)
bool PresetHasValue(const PresetData& preset, uint8_t node, uint8_t id);

// The value a preset stores for (node, parameter ID), as saved (not clamped
// to the parameter's range); false if it has none
bool FindPresetValue(const PresetData& preset, uint8_t node, uint8_t id, float& value);

// The preset record, used in flash and in the control protocol
// (docs/protocol.md): key length u8, key, schema version u16, name length u8,
// name, value count u8, then count times node u8, ID u8, value f32.
// Little-endian. At most kPresetRecordMax bytes.
static constexpr size_t kPresetRecordMax =
    1 + (PRESET_KEY_LEN - 1) + 2 + 1 + (PRESET_NAME_LEN - 1) + 1 + 6 * PRESET_MAX_PARAMS;

// Writes an occupied preset's record. Returns its length, or 0 if it does
// not fit in cap.
size_t EncodePreset(const PresetData& preset, uint8_t* buf, size_t cap);

// Reads a record of exactly len bytes into an occupied preset. Returns false
// if it is malformed: lengths out of range or not matching len, a key other
// than lower-case letters, digits and underscores, or a name with characters
// other than printable ASCII.
bool DecodePreset(const uint8_t* buf, size_t len, PresetData& preset);

enum class PresetCheck {
    Ok,
    UnknownEffect,   // No effect has the key
    SchemaMismatch,  // The effect's schema version differs
    BadValue,        // A node other than 0, an unknown or repeated ID, or a
                     // value that is not finite, out of range, or not whole
                     // for an enum or integer
};

// Checks a preset against the selectable effects. With Ok, sets
// *effectIndex if given. CheckPreset(..., false) checks only the key and
// schema version, as when loading.
PresetCheck CheckPreset(const PresetData& preset, const std::vector<Effect*>& effects,
                        int* effectIndex = nullptr, bool checkValues = true);

// Checks a configuration's sound against the effects built from it, as
// CheckPreset() does a preset. A sound with no values matches any schema
// version.
PresetCheck CheckSound(const config::Sound& sound, const std::vector<Effect*>& effects);

class PresetBank {
public:
    PresetBank();

    void Clear();
    void ClearSlot(size_t slot);
    bool IsOccupied(size_t slot) const;
    const PresetData& Get(size_t slot) const;
    // Copies a whole preset into a slot
    void Set(size_t slot, const PresetData& preset);
    void Save(size_t slot, const char* effectKey, uint16_t schemaVersion, const char* name,
              const uint8_t* paramIds, const float* paramValues, size_t paramCount);

private:
    PresetData presets_[PRESET_COUNT];
};

} // namespace perspective

#endif // PERSPECTIVE_PRESET_H
