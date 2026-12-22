// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "cabirs.h"

#include "daisy_seed.h"  // DSY_SDRAM_BSS

#include "../core/link/log.h"

namespace perspective {

namespace {

// Staging only, in external RAM. Loading needs room for a whole slot, which
// is more than the longest record.
uint8_t DSY_SDRAM_BSS g_record[PedalStore::kMaxCabIrBytes];
float DSY_SDRAM_BSS g_samples[config::kCabIrMaxSamples];
static_assert(PedalStore::kMaxCabIrBytes >= config::kCabIrMaxBytes, "a slot holds the longest record");

} // namespace

void CabIrs::Load() {
    unsigned count = 0;
    for (size_t i = 0; i < kSlots; i++) {
        size_t len = 0;
        slots_[i] = config::CabIr{};
        if (store_.LoadCabIr(i, g_record, len) != PedalStore::LoadResult::Loaded) continue;
        if (!config::DecodeCabIr(g_record, len, slots_[i])) {
            logging::Warn("Cab IR %u: the stored record is not one this firmware reads", static_cast<unsigned>(i + 1));
            continue;
        }
        slots_[i].data = nullptr;  // The buffer is used again
        count++;
    }
    if (count > 0) logging::Info("Cab IRs: %u stored", count);
}

bool CabIrs::Put(size_t slot, const uint8_t* record, size_t len, bool dry) {
    config::CabIr incoming;
    if (slot >= kSlots || !config::DecodeCabIr(record, len, incoming)) return false;
    if (!store_.SaveCabIr(slot, record, len, dry)) {
        logging::Error("Cab IR %u: storing it failed", static_cast<unsigned>(slot + 1));
        return false;
    }
    incoming.data = nullptr;
    slots_[slot] = incoming;
    versions_[slot]++;
    logging::Info("Cab IR %u: stored %s, %u samples", static_cast<unsigned>(slot + 1), incoming.name,
                  static_cast<unsigned>(incoming.samples));
    return true;
}

bool CabIrs::Delete(size_t slot, bool dry) {
    if (slot >= kSlots) return false;
    if (!Has(slot)) return true;  // Nothing to write
    if (!store_.DeleteCabIr(slot, dry)) {
        logging::Error("Cab IR %u: deleting it failed", static_cast<unsigned>(slot + 1));
        return false;
    }
    slots_[slot] = config::CabIr{};
    versions_[slot]++;
    logging::Info("Cab IR %u: deleted", static_cast<unsigned>(slot + 1));
    return true;
}

const float* CabIrs::Samples(size_t slot, size_t& count) {
    count = 0;
    if (!Has(slot)) return nullptr;
    size_t len = 0;
    config::CabIr ir;
    if (store_.LoadCabIr(slot, g_record, len) != PedalStore::LoadResult::Loaded
        || !config::DecodeCabIr(g_record, len, ir)) {
        logging::Error("Cab IR %u: it can no longer be read", static_cast<unsigned>(slot + 1));
        return nullptr;
    }
    for (size_t i = 0; i < ir.samples; i++) g_samples[i] = config::CabIrSample(ir, i) * ir.gain;
    count = ir.samples;
    return g_samples;
}

} // namespace perspective
