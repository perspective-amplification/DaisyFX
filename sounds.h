// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_SOUNDS_H
#define PERSPECTIVE_SOUNDS_H

// Sounds (docs/design/sounds.md): a chain with the values to apply to it.
// The pedal steps through one list of them. These helpers know effects but
// not the hardware, so the host tests can run them.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/config/config.h"
#include "preset.h"

namespace perspective {

class Effect;
class EffectParameter;

// The effect a sound's chain names, or -1
int FindChainForSound(const config::Sound& sound, const std::vector<Effect*>& effects);

// Whether the sound can be applied: its chain exists and, if it has
// values, they were saved with the chain's schema version. A sound that
// cannot be applied shows as invalid and passes audio through.
bool SoundIsPlayable(const config::Sound& sound, const std::vector<Effect*>& effects);

// Stores the effect's current values (all but internal parameters) in the
// sound, with its chain key and schema version; name and flags are kept
void CaptureSound(Effect* effect, config::Sound& sound);

// Sets every parameter to its default, then the sound's values, as a preset
// is applied (ApplyPresetValues()). The caller runs Update().
void ApplySound(const config::Sound& sound, Effect* effect);

// Whether the effect's values differ from the sound's saved ones (its
// values, defaults for the rest), ignoring ignore if given (the tempo,
// which carries over between sounds)
bool SoundDiffers(const config::Sound& sound, Effect* effect, const EffectParameter* ignore);

// The name to show: the sound's, or its chain's when it has none
const char* SoundDisplayName(const config::Sound& sound, const std::vector<Effect*>& effects);

// A name for a copy of base not used by another sound: "Sandman 2", then
// "Sandman 3", shortened to fit if need be
void NameForCopy(const char* base, const std::vector<config::Sound>& sounds, char* out, size_t cap);

// The list a pedal starts with when none is stored: its presets, in slot
// order, then the configuration's sounds. A preset whose values all equal
// its chain's defaults is left out, as the configuration's own sound for
// that chain plays the same (the factory Sandman preset). At most
// config::kMaxSounds; the configuration's last sounds are dropped first.
std::vector<config::Sound> ConvertPresets(const PresetBank& bank, const std::vector<config::Sound>& defaults,
                                          const std::vector<Effect*>& effects);

// Protocol version 6 (docs/protocol.md#sounds)

// A SOUNDS reply: list version, total, start, count, then the bytes of the
// list record from start, as many as fit. 0 if start is past the end.
size_t WriteSoundsPage(const uint8_t* record, size_t size, uint16_t version, uint16_t start,
                       uint8_t* buf, size_t cap);

// Collects PUT_SOUNDS pages, in order, into a buffer the caller owns. A page
// starting at 0 begins a new list, discarding one in progress; any other
// page must continue it, with the same total.
class SoundListUpload {
public:
    enum class Result { Bad, More, Complete };

    SoundListUpload(uint8_t* buffer, size_t capacity) : buffer_(buffer), capacity_(capacity) {}

    // Bad discards the list in progress
    Result Accept(uint16_t start, uint16_t total, const uint8_t* bytes, size_t count);
    void Reset() { total_ = received_ = 0; }
    const uint8_t* Data() const { return buffer_; }
    size_t Size() const { return received_; }

private:
    uint8_t* buffer_;
    size_t capacity_;
    size_t total_ = 0;
    size_t received_ = 0;
};

// Whether an uploaded list can replace the pedal's: it has at least one
// sound, and every sound whose chain is built with the same schema version
// fits it (CheckSound()). A sound on a chain this pedal does not build, or
// saved with another schema version, is kept and shows as invalid, as at
// startup. Returns the position of the first that does not fit, or -1.
int FindUnfitSound(const std::vector<config::Sound>& sounds, const std::vector<Effect*>& effects);

} // namespace perspective

#endif // PERSPECTIVE_SOUNDS_H
