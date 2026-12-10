// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_EFFECTFACTORY_H
#define PERSPECTIVE_EFFECTFACTORY_H

#include <vector>
#include "effect.h"
#include "../core/link/log.h"

#include "chaineffect.h"
#include "effectcost.h"
#include "instancepool.h"
#include "primitivefactory.h"
#include "../core/config/config.h"

namespace perspective {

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

    // Builds a configuration's chain: a single effect, or a chain from its
    // record, which must outlive it. One that cannot be made is left out,
    // with an error; one that is made but cannot be built (ChainEffect::
    // IsValid()) is listed, passes audio through and shows the fault, so
    // sounds that name it still resolve.
    void Add(const config::ChainEntry& entry) {
        if (!Begin()) return;
        Effect* effect = nullptr;
        if (entry.kind == config::ChainKind::Effect) {
            effect = CreatePrimitiveEffect(entry.key);
            if (!effect) logging::Error("Configuration: no effect %s", entry.key);
        } else {
            ChainEffect* chain = CreateChain(entry.record, entry.recordSize);
            if (!chain) logging::Error("Chain %s: the record does not decode", entry.key);
            effect = chain;
        }
        if (!effect) return;
        effect->Init(sampleRate_);
        if (entry.kind == config::ChainKind::Chain) {
            auto* chain = static_cast<ChainEffect*>(effect);
            if (!chain->IsValid()) logging::Error("Chain %s: %s", entry.key, chain->GetError());
        }
        effects_->push_back(effect);
        End();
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

// Builds the chains of a configuration, in order. costs, if given, gets one
// entry per effect, in the same order.
inline void PopulateEffects(std::vector<Effect*>* effects, float sampleRate,
                            const config::Configuration& configuration,
                            std::vector<EffectCost>* costs = nullptr, HeapFree heap = nullptr) {
    if (!effects) return;
    // Reserved so growing the list does not count against an effect's heap
    effects->reserve(configuration.chains.size());
    if (costs) costs->reserve(configuration.chains.size());
    EffectListBuilder builder(effects, sampleRate, costs, heap);
    logging::Info("Building configuration %s: %u chains", configuration.name,
                  static_cast<unsigned>(configuration.chains.size()));
    for (const config::ChainEntry& entry : configuration.chains) builder.Add(entry);
}

} // namespace perspective

#endif // PERSPECTIVE_EFFECTFACTORY_H
