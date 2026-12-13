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

namespace perspective {

class Effect;
class EffectParameter;

enum class SoundCheck {
    Ok,
    UnknownEffect,   // No effect has the chain's key
    SchemaMismatch,  // The chain's schema version differs
    BadValue,        // An unknown or repeated (node, ID), a parameter the
                     // chain sets itself, or a value that is not finite, out
                     // of range, or not whole for an enum or integer
};

// Checks a sound against the effects built from the configuration. A sound
// with no values matches any schema version.
SoundCheck CheckSound(const config::Sound& sound, const std::vector<Effect*>& effects);

// The effect a sound's chain names, or -1
int FindChainForSound(const config::Sound& sound, const std::vector<Effect*>& effects);

// Why a sound cannot be played, for the log: "no such chain", and so on
const char* SoundCheckText(SoundCheck check);

// Whether the sound can be applied: CheckSound() finds nothing wrong. Its
// chain exists and, if it has values, they were saved with the chain's
// schema version and fit it (protocol version 15: a configuration can
// store a sound whose values do not). A sound that cannot be applied shows
// as invalid and passes audio through.
bool SoundIsPlayable(const config::Sound& sound, const std::vector<Effect*>& effects);

// Stores the effect's current values in the sound, with its chain key and
// schema version; name and flags are kept. Every parameter of node 0 but
// internal ones, then a chain's editable inner parameters
// (effects/innerparameters.h) that differ from their defaults, while the
// sound has room. Returns how many inner values did not fit, which it logs.
size_t CaptureSound(Effect* effect, config::Sound& sound);

// Sets every parameter to its default, then the sound's values, by ID: a
// value for an ID the effect does not have is ignored. Node 0's parameters
// but internal ones, then a chain's editable inner parameters, so what one
// sound set does not carry into the next. The caller checks the sound
// first (CheckSound()) and runs Update().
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

// Protocol version 6 (docs/protocol.md#sounds)

// A SOUNDS reply: list version, total, start, count, then the bytes of the
// list record from start, as many as fit. 0 if start is past the end. The
// list arrives in pages too, collected by link::PagedUpload.
size_t WriteSoundsPage(const uint8_t* record, size_t size, uint16_t version, uint16_t start,
                       uint8_t* buf, size_t cap);

// Whether an uploaded list can replace the pedal's: it has at least one
// sound, and every sound whose chain is built with the same schema version
// fits it (CheckSound()). A sound on a chain this pedal does not build, or
// saved with another schema version, is kept and shows as invalid, as at
// startup. Returns the position of the first that does not fit, or -1.
int FindUnfitSound(const std::vector<config::Sound>& sounds, const std::vector<Effect*>& effects);

// Whether an uploaded configuration would replace a sound list that changed
// after the app read it (PUT_CONFIGURATION, protocol version 16): it has
// sounds, and the list version its pages named is not the current one. A
// configuration without sounds leaves the list alone, so is never refused.
bool ConfigurationReplacesChangedList(const config::Configuration& configuration, uint16_t pageVersion,
                                      uint16_t currentVersion);

// The sound list version to start at (protocol version 16): the low 16 bits
// of a random value, so a version read before a restart says nothing about
// the list after it, or 1 if the random value is 0 (the RNG failed).
uint16_t SoundListVersionStart(uint32_t random);

} // namespace perspective

#endif // PERSPECTIVE_SOUNDS_H
