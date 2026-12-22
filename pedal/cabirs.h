// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_CABIRS_H
#define PERSPECTIVE_PEDAL_CABIRS_H

// The cabinet impulse responses kept on the pedal (protocol version 23): what
// each slot holds, storing and deleting them, and their samples. Both builds
// keep them; only the amp build has a cab to play them through. Foreground
// only.

#include <cstddef>
#include <cstdint>

#include "../core/config/cabir.h"
#include "pedalstore.h"

namespace perspective {

class CabIrs {
public:
    static constexpr size_t kSlots = PedalStore::kCabIrSlots;

    explicit CabIrs(PedalStore& store) : store_(store) {}

    // Reads what each slot holds. A damaged or unreadable one counts as empty
    void Load();

    // Every slot, for CAB_IRS: samples is 0 for an empty one. data is null:
    // Samples() reads them
    const config::CabIr* Slots() const { return slots_; }
    bool Has(size_t slot) const { return slot < kSlots && slots_[slot].samples > 0; }
    // Changes when the slot's IR does
    uint16_t Version(size_t slot) const { return slot < kSlots ? versions_[slot] : 0; }

    // Stores a record DecodeCabIr() accepts, or empties a slot. False, with
    // the slot as it was, if the write failed. dry passes the FX path through
    // dry during the write
    bool Put(size_t slot, const uint8_t* record, size_t len, bool dry);
    bool Delete(size_t slot, bool dry);

    // The slot's samples with its gain applied, read from flash into a buffer
    // the next call uses again; nullptr if it is empty or cannot be read
    const float* Samples(size_t slot, size_t& count);

private:
    PedalStore& store_;
    config::CabIr slots_[kSlots];
    uint16_t versions_[kSlots] = {};
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_CABIRS_H
