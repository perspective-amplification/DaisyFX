// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "primitivefactory.h"

#include "chaineffect.h"
#include "factorychains.h"

#include "autowaheffect.h"
#include "autowahv2effect.h"
#include "choruseffect.h"
#include "compressoreffect.h"
#include "delayeffect.h"
#include "driveeffect.h"
#include "flangereffect.h"
#include "moddelayeffect.h"
#include "motorwaheffect.h"
#include "noisegateeffect.h"
#include "phasereffect.h"
#include "reverbeffect.h"
#include "slapbackdelayeffect.h"
#include "tonestackeffect.h"
#include "tremoloeffect.h"
#include "twelvestringeffect.h"
#include "waheffect.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "../core/chain/chain.h"
#include "../core/config/config.h"

namespace perspective {

namespace {

template <typename T>
Effect* Make() {
    return new T();
}

constexpr size_t kNoPool = SIZE_MAX;

struct Entry {
    const char* key;
    Effect* (*make)();
    size_t limit;  // The instance pool's size (each effect's .cpp); the host tests check them
};

// Keys are the effects' own type keys (the first Effect constructor argument)
const Entry kPrimitives[] = {
    {"autowah", Make<AutowahEffect>, kNoPool},
    {"autowah_v2", Make<AutowahV2Effect>, kNoPool},
    {"chorus", Make<ChorusEffect>, 8},
    {"compressor", Make<CompressorEffect>, kNoPool},
    {"delay", Make<DelayEffect>, MAX_DELAY_INSTANCES},
    {"drive", Make<DriveEffect>, kNoPool},
    {"flanger", Make<FlangerEffect>, 8},
    {"mod_delay", Make<ModDelayEffect>, 2},
    {"motor_wah", Make<MotorWahEffect>, kNoPool},
    {"noise_gate", Make<NoiseGateEffect>, kNoPool},
    {"phaser", Make<PhaserEffect>, kNoPool},
    {"reverb", Make<ReverbEffect>, 4},
    {"slapback", Make<SlapbackDelayEffect>, 4},
    {"tone_stack", Make<ToneStackEffect>, kNoPool},
    {"tremolo", Make<TremoloEffect>, kNoPool},
    {"twelve_string", Make<TwelveStringEffect>, 4},
    {"wah", Make<WahEffect>, kNoPool},
};

} // namespace

Effect* CreatePrimitiveEffect(const char* key) {
    if (!key) return nullptr;
    for (const Entry& e : kPrimitives) {
        if (std::strcmp(e.key, key) == 0) {
            Effect* effect = e.make();
            // Guard against a table entry whose key differs from the class's
            if (std::strcmp(effect->GetTypeKey(), key) != 0) {
                delete effect;
                return nullptr;
            }
            return effect;
        }
    }
    return nullptr;
}

size_t PrimitiveInstanceLimit(const char* key) {
    if (!key) return 0;
    for (const Entry& e : kPrimitives) {
        if (std::strcmp(e.key, key) == 0) return e.limit;
    }
    return 0;
}

constexpr size_t kTypes = sizeof(kPrimitives) / sizeof(kPrimitives[0]);

size_t PrimitiveCount() { return kTypes; }

const char* PrimitiveKey(size_t index) { return index < kTypes ? kPrimitives[index].key : nullptr; }

bool CountPrimitiveUses(const config::Configuration& configuration, size_t* uses, char* why, size_t cap) {
    for (size_t t = 0; t < kTypes; t++) uses[t] = 0;
    auto use = [&](const char* key, const char* where) {
        for (size_t t = 0; t < kTypes; t++) {
            if (std::strcmp(kPrimitives[t].key, key) == 0) {
                uses[t]++;
                return true;
            }
        }
        std::snprintf(why, cap, "%s: no effect %s", where, key);
        return false;
    };

    static chain::Spec spec;  // Large: not on the stack
    for (const config::ChainEntry& entry : configuration.chains) {
        if (entry.kind == config::ChainKind::Effect) {
            if (!use(entry.key, entry.key)) return false;
            continue;
        }
        if (chain::Decode(entry.record, entry.recordSize, spec) != chain::Error::None) {
            std::snprintf(why, cap, "chain %s: the record does not decode", entry.key);
            return false;
        }
        for (const chain::Node& node : spec.nodes) {
            if (node.kind == chain::NodeKind::Effect && !use(node.key, entry.key)) return false;
        }
    }
    return true;
}

bool ConfigurationFits(const config::Configuration& configuration, char* why, size_t cap) {
    if (configuration.chains.empty()) {
        std::snprintf(why, cap, "it has no chains");
        return false;
    }
    size_t uses[kTypes];
    if (!CountPrimitiveUses(configuration, uses, why, cap)) return false;
    for (size_t t = 0; t < kTypes; t++) {
        if (uses[t] > kPrimitives[t].limit) {
            std::snprintf(why, cap, "%u uses of %s, more than its %u", static_cast<unsigned>(uses[t]),
                          kPrimitives[t].key, static_cast<unsigned>(kPrimitives[t].limit));
            return false;
        }
    }
    return true;
}

ChainEffect* CreateChain(const uint8_t* data, size_t size) {
    chain::Spec spec;
    if (chain::Decode(data, size, spec) != chain::Error::None) return nullptr;
    ChainEffect* chain = new ChainEffect(spec, CreatePrimitiveEffect);
    chain->SetRecord(data, size);
    return chain;
}

ChainEffect* CreateFactoryChain(const char* key) {
    if (!key) return nullptr;
    for (const factory_chains::Record& r : factory_chains::kAll) {
        if (std::strcmp(r.key, key) == 0) return CreateChain(r.data, r.size);
    }
    return nullptr;
}

} // namespace perspective
