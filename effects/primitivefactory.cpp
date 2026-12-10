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

#include <cstring>

namespace perspective {

namespace {

template <typename T>
Effect* Make() {
    return new T();
}

struct Entry {
    const char* key;
    Effect* (*make)();
};

// Keys are the effects' own type keys (the first Effect constructor argument)
const Entry kPrimitives[] = {
    {"autowah", Make<AutowahEffect>},
    {"autowah_v2", Make<AutowahV2Effect>},
    {"chorus", Make<ChorusEffect>},
    {"compressor", Make<CompressorEffect>},
    {"delay", Make<DelayEffect>},
    {"drive", Make<DriveEffect>},
    {"flanger", Make<FlangerEffect>},
    {"mod_delay", Make<ModDelayEffect>},
    {"motor_wah", Make<MotorWahEffect>},
    {"noise_gate", Make<NoiseGateEffect>},
    {"phaser", Make<PhaserEffect>},
    {"reverb", Make<ReverbEffect>},
    {"slapback", Make<SlapbackDelayEffect>},
    {"tone_stack", Make<ToneStackEffect>},
    {"tremolo", Make<TremoloEffect>},
    {"twelve_string", Make<TwelveStringEffect>},
    {"wah", Make<WahEffect>},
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
