// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_EFFECTFACTORY_H
#define PERSPECTIVE_EFFECTFACTORY_H

#include <vector>
#include "../platform.h"
#include "effect.h"
#include "../core/link/log.h"

// Include all effect types
#include "autowaheffect.h"
#include "autowahv2effect.h"
#include "choruseffect.h"
#include "compoundeffect.h"
#include "compressoreffect.h"
#include "delayeffect.h"
#include "driveeffect.h"
#include "noisegateeffect.h"
#include "tonestackeffect.h"
#include "flangereffect.h"
#include "motorwaheffect.h"
#include "moddelayeffect.h"
#include "phasereffect.h"
#include "tremoloeffect.h"
#include "reverbeffect.h"
#include "slapbackdelayeffect.h"
#include "tunereffect.h"
#include "twelvestringeffect.h"
#include "waheffect.h"
#include "chaineffect.h"
#include "primitivefactory.h"
#include "effectcost.h"
#include "instancepool.h"

namespace perspective {

/**
 * @brief Populates a vector with all available effects
 * @param effects Pointer to vector to populate with effect instances
 * @param sampleRate Sample rate to initialize effects with
 */
// Adds a factory chain (chains/*.json) to the list, or logs why it cannot
inline void AddFactoryChain(std::vector<Effect*>* effects, const char* key, float sampleRate) {
    ChainEffect* chain = CreateFactoryChain(key);
    if (!chain) {
        logging::Error("Chain %s: no record, or it does not decode", key);
        return;
    }
    chain->Init(sampleRate);
    if (!chain->IsValid()) logging::Error("Chain %s: %s", key, chain->GetError());
    // Listed even if invalid (it passes audio through), so presets that name
    // it still resolve and the fault shows
    effects->push_back(chain);
}

// Returns the bytes of heap still free; nullptr to skip measuring
using HeapFree = size_t (*)();

// Heap kept free for the rest of startup and for the foreground. Nothing
// stops the heap growing past the end of its RAM, so an effect is not built
// once less than this is free.
constexpr size_t kHeapReserveBytes = 32 * 1024;

// Builds the list, recording each effect's cost if asked
class EffectListBuilder {
public:
    EffectListBuilder(std::vector<Effect*>* effects, float sampleRate,
                      std::vector<EffectCost>* costs, HeapFree heap)
        : effects_(effects), sampleRate_(sampleRate), costs_(costs), heap_(heap) {}

    template <typename T>
    void Add() {
        if (!Begin()) return;
        T* effect = new T();
        effect->Init(sampleRate_);
        effects_->push_back(effect);
        End();
    }

    void AddChain(const char* key) {
        size_t before = effects_->size();
        if (!Begin()) return;
        AddFactoryChain(effects_, key, sampleRate_);
        if (effects_->size() > before) End();
    }

private:
    // False, with an error, if too little heap is left to build another
    bool Begin() {
        heapBefore_     = heap_ ? heap_() : 0;
        externalBefore_ = ExternalBytesClaimed();
        if (heap_ && heapBefore_ < kHeapReserveBytes) {
            logging::Error("Effects: only %u KB of heap free; effect %u and later are not built",
                           static_cast<unsigned>(heapBefore_ / 1024), static_cast<unsigned>(effects_->size() + 1));
            heap_ = nullptr;  // Report once; build nothing more
            refused_ = true;
        }
        return !refused_;
    }
    void End() {
        if (!costs_) return;
        EffectCost cost;
        size_t heapAfter   = heap_ ? heap_() : heapBefore_;
        cost.heapBytes     = heapBefore_ > heapAfter ? static_cast<uint32_t>(heapBefore_ - heapAfter) : 0;
        cost.externalBytes = static_cast<uint32_t>(ExternalBytesClaimed() - externalBefore_);
        costs_->push_back(cost);
    }

    std::vector<Effect*>* effects_;
    float sampleRate_;
    std::vector<EffectCost>* costs_;
    HeapFree heap_;
    bool refused_ = false;
    size_t heapBefore_ = 0;
    size_t externalBefore_ = 0;
};

// costs, if given, gets one entry per effect, in the same order
inline void PopulateEffects(std::vector<Effect*>* effects, float sampleRate,
                            std::vector<EffectCost>* costs = nullptr, HeapFree heap = nullptr) {
    if (!effects) return;
    // Reserved so growing the list does not count against an effect's heap
    effects->reserve(32);
    if (costs) costs->reserve(32);
    EffectListBuilder builder(effects, sampleRate, costs, heap);

    logging::Info("Populating effects...");
    
    // Add delay effect
    builder.Add<DelayEffect>();
    
    // Add mod delay effect
    builder.Add<ModDelayEffect>();
    
    // Add slapback delay effect
    builder.Add<SlapbackDelayEffect>();

    // Add reverb effect
    builder.Add<ReverbEffect>();
    
    // Parallel Delay: two delays in parallel (factory chain)
    builder.AddChain("parallel_delay");
    
    // Add chorus effect
    builder.Add<ChorusEffect>();
    
    // Add flanger effect
    builder.Add<FlangerEffect>();
    
    // Add phaser effect
    builder.Add<PhaserEffect>();

    // Add tremolo effect
    builder.Add<TremoloEffect>();
    
    // Add autowah effect
    builder.Add<AutowahEffect>();

    // Add improved autowah effect
    builder.Add<AutowahV2Effect>();

    // Add LFO-driven autowah effect
    builder.Add<MotorWahEffect>();
    
    // Add wah effect
    builder.Add<WahEffect>();

    // Add 12-string guitar emulation effect
    builder.Add<TwelveStringEffect>();

    // Add drive effect (cascaded asymmetric stages, 2x oversampled)
    builder.Add<DriveEffect>();

    // Add compressor effect
    builder.Add<CompressorEffect>();

    // Add noise gate effect
    builder.Add<NoiseGateEffect>();

    // Add tone stack effect
    builder.Add<ToneStackEffect>();

    // --- Compound effects and factory chains (chains/*.json) below this line ---

    // Streets: two delays in parallel, then a slapback
    builder.AddChain("streets");

    // Fly: autowah V2 -> delay at 3/16 (factory chain)
    builder.AddChain("fly");

    // Mysterious: compressor -> twelve string -> autowah V2 -> flanger -> delay -> reverb
    builder.AddChain("mysterious");

    // Sandman: drive -> tone stack -> gate
    builder.AddChain("sandman");

    logging::Info("Done populating effects.");
}

} // namespace perspective

#endif // PERSPECTIVE_EFFECTFACTORY_H
