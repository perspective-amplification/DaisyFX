// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_GLOBALSETTINGS_H
#define PERSPECTIVE_GLOBALSETTINGS_H

// The settings menu's values, kept in flash across restarts
// (docs/design/presets-and-storage.md). The record is a format byte, a
// count, then (ID u8, value f32) pairs, using each setting's stable ID
// (EffectParameter::GetId()), so a setting added later needs no migration
// and a record from the other build loads: an unknown ID is ignored, a
// missing one keeps its default, and a value is clamped to its range.
// Pure, so the host tests can run it.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace perspective {

class EffectParameter;

namespace settings {

constexpr uint8_t kFormat = 1;

// Stable IDs. Never renumber one; a new setting takes the next. 4-6 and 11
// are the amp's cab settings, absent on the stereo build.
constexpr uint8_t kIdTuningReference = 0;
constexpr uint8_t kIdMetronomeLevel  = 1;
constexpr uint8_t kIdMetronomeMode   = 2;
constexpr uint8_t kIdBypassType      = 3;
constexpr uint8_t kIdCabRolloff      = 4;
constexpr uint8_t kIdCabPresence     = 5;
constexpr uint8_t kIdCabLevel        = 6;
constexpr uint8_t kIdStartOn         = 7;   // 0 the first sound, 1 the last one used
constexpr uint8_t kIdLastSound       = 8;   // Internal: the sound to start on
constexpr uint8_t kIdExpHeel         = 9;   // Expression pedal heel, as a fraction of the input
constexpr uint8_t kIdExpToe          = 10;  // ...and toe
constexpr uint8_t kIdCabSource       = 11;  // 0 the filters, else a cab IR's slot, from 1

// The setting with this ID, or nullptr
EffectParameter* Find(const std::vector<EffectParameter*>& settings, uint8_t id);

// The record for these settings. 0 if cap is too small.
size_t Encode(const std::vector<EffectParameter*>& settings, uint8_t* buf, size_t cap);

// Sets each setting the record has to its value. False, changing nothing,
// if the record is not one this firmware reads.
bool Apply(const uint8_t* buf, size_t len, const std::vector<EffectParameter*>& settings);

// Expression pedal calibration: heel and toe readings, as fractions of the
// input's range. A pair is usable if the toe is at least kMinExpSpan above
// the heel.
constexpr float kDefaultExpHeel = 0.30f;  // The sweep measured on the first pedal
constexpr float kDefaultExpToe  = 0.95f;
constexpr float kMinExpSpan     = 0.20f;
constexpr float kExpMargin      = 0.02f;  // Trimmed off each end of a sweep
bool ExpRangeUsable(float heel, float toe);

// Collects the readings of a sweep from heel to toe
class ExpSweep {
public:
    void Reset() { lo_ = 1.0f; hi_ = 0.0f; }
    void Add(float reading);
    float Low() const { return lo_; }
    float High() const { return hi_ < lo_ ? lo_ : hi_; }
    // The heel and toe the sweep gives, with kExpMargin trimmed off each end
    // so the ends are reached reliably. False if they are not usable.
    bool Result(float& heel, float& toe) const;

private:
    float lo_ = 1.0f;
    float hi_ = 0.0f;
};

// When to write to flash without being heard: a write passes the audio
// through dry, so it waits until the pedal has been quiet (input and
// output below kQuietLevel, about -60 dBFS) for kQuietMs. A deferred write
// is wanted from a time on (Want()); Ready() says when it may go.
constexpr float    kQuietLevel = 0.001f;
constexpr uint32_t kQuietMs    = 1000;

class QuietWrite {
public:
    // Note the loudest level since the last call (the audio callback's peak)
    void Listen(uint32_t nowMs, float peak);
    // A write is wanted once nowMs reaches notBeforeMs; a later call moves it
    void Want(uint32_t notBeforeMs);
    void Cancel() { wanted_ = false; }
    bool Wanted() const { return wanted_; }
    // True once, when the write is wanted, due and the pedal is quiet; the
    // caller writes then
    bool Ready(uint32_t nowMs);

private:
    bool wanted_ = false;
    uint32_t notBefore_ = 0;
    uint32_t quietSince_ = 0;
    bool quiet_ = false;
};

}  // namespace settings
}  // namespace perspective

#endif  // PERSPECTIVE_GLOBALSETTINGS_H
