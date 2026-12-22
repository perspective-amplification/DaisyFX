// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_DESCRIBE_DESCRIPTION_H
#define PERSPECTIVE_CORE_DESCRIBE_DESCRIPTION_H

// Serialises effects for the control protocol: the list of selectable
// effects, an effect's description tree and its current values. The byte
// layouts are specified in docs/protocol.md; keep the two in step.
//
// Each function writes one reply payload into buf, starting at a record or
// entry index so the app can page through data larger than one message. It
// writes as many whole records as fit and returns the payload length, or 0
// if the request is out of range or a single record cannot fit.
//
// Nodes are the effect and its children in pre-order: node 0 is the effect
// itself, then each child and its own children in turn. Parameter records
// follow the same order, a node's parameters after its node record.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../../effects/effect.h"
#include "../../ui/knobpickup.h"

namespace perspective {
namespace describe {

// EFFECT_LIST entry flags
constexpr uint8_t kListCompound = 0x01;  // Has children
constexpr uint8_t kListChain    = 0x02;  // Built from a chain record (GET_CHAIN)

// Record tags in an effect description. Each record is the tag, a length
// byte (the bytes after it), then the fields (protocol version 5).
constexpr uint8_t kRecordNode      = 1;
constexpr uint8_t kRecordParameter = 2;

// Node routing
constexpr uint8_t kRoutingNone     = 0;   // Primitive effect, no children
constexpr uint8_t kRoutingSeries   = 1;
constexpr uint8_t kRoutingParallel = 2;
constexpr uint8_t kRoutingSplit    = 3;   // Protocol version 20

// Parameter flags
constexpr uint8_t kParamDerived  = 0x01;  // Set by the parent compound; edits are overwritten
constexpr uint8_t kParamPrimary  = 0x02;  // Primary instance of its macro role
constexpr uint8_t kParamWrap     = 0x04;  // Enum wraps at the ends
constexpr uint8_t kParamReversed = 0x08;  // E2 edits it the other way

constexpr uint8_t kNoIndex = 0xFF;

// EFFECT_LIST payload: selectable effects from start.
size_t WriteEffectList(const std::vector<Effect*>& effects, uint8_t start,
                       uint8_t* buf, size_t cap);

// EFFECT_DESCRIPTION payload: records of one effect from start.
size_t WriteDescription(Effect* effect, uint8_t effectIndex, uint16_t start,
                        uint8_t* buf, size_t cap);

// CHAIN payload: the bytes of the chain record an effect was built from,
// from byte start. Returns 0 if the effect is not a chain (see
// IsChain()) or start is past the end.
size_t WriteChain(Effect* effect, uint8_t effectIndex, uint16_t start,
                  uint8_t* buf, size_t cap);
bool IsChain(const Effect* effect);

// VALUES payload: current parameter values of one effect from start, in
// parameter record order.
size_t WriteValues(Effect* effect, uint8_t effectIndex, uint16_t start,
                   uint8_t* buf, size_t cap);

// SETTINGS payload: the pedal's settings from start, as parameter records
// of node 0 (internal ones left out): total u8, start u8, count u8, then the
// records. 0 if start is past the end.
size_t WriteSettings(const std::vector<EffectParameter*>& settings, uint8_t start,
                     uint8_t* buf, size_t cap);

// Effect types described by type key (protocol version 12: DESCRIBE_TYPE).
// Each type's records are captured once, from an instance at its defaults,
// into an arena the caller provides, so a request builds nothing and claims
// no buffer pool. EffectBuilder captures them at startup, as it measures
// each type.
//
// Foreground only.
//
// The arena EffectBuilder gives it, in external RAM. The host tests check
// that every effect type fits, with room to spare.
constexpr size_t kTypeDescriptionBytes = 32 * 1024;

class TypeDescriptions {
public:
    TypeDescriptions(uint8_t* arena, size_t cap) : arena_(arena), cap_(cap) {}

    // Forgets every capture and makes room for types entries
    void Reset(size_t types);
    // Captures the records of type (an index below Reset()'s count) from
    // effect, which must be at its defaults: each value is written as the
    // parameter's default. False if the arena is full or a record does not
    // fit; the type then stays uncaptured.
    bool Capture(size_t type, Effect* effect);
    bool Captured(size_t type) const;
    // Arena bytes in use
    size_t Used() const { return used_; }

    // TYPE_DESCRIPTION payload: key, total u16, start u16, count u8, then
    // the captured records from start, as many as fit. 0 if the type is not
    // captured or start is past the end.
    size_t WritePage(size_t type, const char* key, uint16_t start, uint8_t* buf, size_t cap) const;

private:
    struct Entry {
        size_t offset = 0;
        size_t size = 0;
        uint16_t count = 0;
        bool captured = false;
    };

    uint8_t* arena_;
    size_t cap_;
    size_t used_ = 0;
    std::vector<Entry> entries_;
};

// A macro role's code in the protocol: 0 none, 1 mix, 2 depth, 3 rate,
// 4 feedback, 5 subdivision
constexpr size_t kMacroRoles = 5;
uint8_t MacroCode(MacroRole role);

// INFO's role knobs (protocol version 14): the knob for each macro role,
// from role 1, kNoIndex for none. Writes min(kMacroRoles, cap); returns it.
size_t RoleKnobs(uint8_t* knobs, size_t cap);

// STATE payload (protocol version 13: 7 bytes; 17: 8, the first row; 21: 9,
// the functions)
constexpr size_t kStateSize = 9;
constexpr uint8_t kStateBypassed = 0x01;
constexpr uint8_t kStateInvalid  = 0x02;  // An invalid sound: audio passes through
constexpr uint8_t kStateMetronome = 0x04;
constexpr uint8_t kStateVolume   = 0x08;  // Expression pedal controls volume
constexpr uint8_t kStateEdited   = 0x10;  // Differs from the saved sound: the title shows *
constexpr uint8_t kStateEditing  = 0x20;  // E2 is editing the selected row
constexpr uint8_t kStateMenu     = 0x40;  // The sound menu is open (version 15)
// STATE's functions byte (version 21)
constexpr uint8_t kFunctionClick          = 0x01;  // The sound can make the metronome's click
constexpr uint8_t kFunctionPedalIn        = 0x02;  // An expression pedal is plugged in
constexpr uint8_t kFunctionPedalUsed      = 0x04;  // The sound uses the expression pedal itself

struct State {
    uint8_t mode        = 0;        // 0 playing, 2 tuner, 3 settings
    uint8_t effect      = kNoIndex; // The current sound's chain, or kNoIndex
    uint8_t sound       = 0;
    uint8_t flags       = 0;
    uint8_t soundCount  = 0;
    uint8_t selectedRow = kNoIndex; // The display row E1 has selected
    uint8_t pickup      = 0;        // Bit k: knob k waits to be picked up
    uint8_t firstRow    = 0;        // The row at the top of the view (version 17)
    uint8_t functions   = 0;        // kFunction bits (version 21)
};

// SET_FUNCTION's functions (version 21)
enum class Function : uint8_t { Tuner = 0, Metronome = 1, Volume = 2 };
constexpr uint8_t kFunctionCount = 3;

// Whether SET_FUNCTION is carried out in this state, as docs/protocol.md
// says: where the footswitch hold would work, or where it is already so.
bool FunctionAllowed(const State& state, Function function, bool on);

// TUNER payload (version 21). A note of kNoIndex is none: the octave, cents
// and frequency are then sent as 0.
constexpr size_t kTunerSize = 14;
struct TunerReading {
    uint8_t note    = kNoIndex;  // 0 C to 11 B
    int8_t octave   = 0;
    float cents     = 0.0f;
    float frequency = 0.0f;
    float reference = 440.0f;
};
void WriteTuner(const TunerReading& reading, uint8_t* out);

// Writes kStateSize bytes. A subscribed app is sent STATE whenever these
// bytes change, so selection, edit mode and pickup all notify.
void WriteState(const State& state, uint8_t* out);

// The display row of the current effect's parameter at index selected (in
// GetParameter() order), or kNoIndex if none or not shown
uint8_t SelectedRow(Effect* effect, int selected);

// STATE's pickup bits: knob k's bit is set if any parameter of the effect on
// panel knob k waits to be picked up. The expression pedal has no pickup.
uint8_t KnobsWaiting(Effect* effect, const KnobPickups& pickups);

// Finds a node's parameter by ID. Returns nullptr if the node or ID does not
// exist.
EffectParameter* FindParameter(Effect* effect, uint8_t node, uint8_t id);

// Finds which changed parameter values to report, whatever changed them:
// controls, the app, or a compound setting its children. Keeps a copy of
// every value of one effect, all nodes, and compares against it.
//
// Foreground only. Values past kCapacity are not tracked.
class ValueTracker {
public:
    static constexpr size_t kCapacity = 128;

    // Starts tracking effect (nullptr to stop) from its current values.
    void Reset(Effect* effect);
    Effect* GetEffect() const { return effect_; }

    // VALUES_CHANGED payload: changed values, as many as fit. Returns the
    // payload length, or 0 if nothing changed. The values written count as
    // reported only after Commit(), so a message that could not be sent is
    // written again next time.
    size_t WriteChanges(uint8_t effectIndex, uint8_t* buf, size_t cap);
    void Commit();

    // Marks a parameter's current value as reported, so a change the app
    // made itself is not echoed back.
    void Note(const EffectParameter* param);

private:
    Effect*          effect_ = nullptr;
    size_t           count_  = 0;
    EffectParameter* params_[kCapacity] = {};
    uint8_t          nodes_[kCapacity]  = {};
    float            values_[kCapacity] = {};

    // Entries written by the last WriteChanges()
    uint8_t written_[kCapacity] = {};
    size_t  writtenCount_       = 0;
};

} // namespace describe
} // namespace perspective

#endif // PERSPECTIVE_CORE_DESCRIBE_DESCRIPTION_H
