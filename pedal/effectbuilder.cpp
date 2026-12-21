// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "effectbuilder.h"

#include <malloc.h>

#include "../configlimits.h"
#include "../hardware.h"
#include "../sounds.h"
#include "../core/config/uploadmarker.h"
#include "../core/link/log.h"
#include "../effects/defaultconfiguration.h"
#include "../effects/effect.h"
#include "../effects/effectfactory.h"
#include "../effects/primitivefactory.h"
#include "pedalstore.h"
#include "uploadmarkerram.h"

namespace perspective {

namespace {

// The heap is RAM_D2 from the end symbol (STM32H750IB_sram.lds); nothing
// stops it growing past the end of that RAM, so watch the headroom
constexpr size_t kHeapRegionBytes = 256 * 1024;

// The stored configuration the effects were built from: their chain
// entries point into it, so it lives as long as they do
uint8_t DSY_SDRAM_BSS g_configRecord[PedalStore::kMaxConfigBytes];

// Each effect type's description, captured at startup (DESCRIBE_TYPE)
uint8_t DSY_SDRAM_BSS g_typeDescriptions[describe::kTypeDescriptionBytes];

} // namespace

size_t HeapFreeBytes() {
    struct mallinfo info = mallinfo();
    size_t arena = static_cast<size_t>(info.arena);
    size_t unused = arena < kHeapRegionBytes ? kHeapRegionBytes - arena : 0;
    return unused + static_cast<size_t>(info.fordblks);
}

EffectBuilder::EffectBuilder(Hardware& hardware, PedalStore& store)
    : hardware_(hardware), store_(store), typeDescriptions_(g_typeDescriptions, sizeof(g_typeDescriptions)) {}

void EffectBuilder::Build(uint32_t ticksPerUs) {
    ticksPerUs_ = ticksPerUs;
    // The stored configuration, then the copy before it, then the built-in
    // one: a stored configuration that cannot be built in full is not used
    MeasurePrimitiveCosts();
    // The first startup after an upload leaves out a chain at the refuse
    // level, any other at keep (protocol version 18): the marker, taken now
    // so no later startup sees it, names the copy the upload wrote
    uint32_t markedSequence = 0;
    const bool marked = config::TakeUploadMarker(UploadMarkerWords(), markedSequence);
    if (marked) {
        logging::Info("Configuration: first startup after an upload (copy %lu)",
                      static_cast<unsigned long>(markedSequence));
    }
    size_t len = 0;
    uint32_t sequence = 0;
    if (store_.LoadConfiguration(g_configRecord, len, &sequence) == PedalStore::LoadResult::Loaded) {
        if (BuildConfiguration(g_configRecord, len, "stored", true,
                               config::FirstBuildAfterUpload(marked, markedSequence, sequence))) {
            source_ = Source::Stored;
        } else if (store_.LoadPreviousConfiguration(g_configRecord, len, &sequence) == PedalStore::LoadResult::Loaded
                   && BuildConfiguration(g_configRecord, len, "previous", true,
                                         config::FirstBuildAfterUpload(marked, markedSequence, sequence))) {
            source_ = Source::PreviousAfterRefusal;
            logging::Warn("Configuration: using the one stored before");
        } else {
            source_ = Source::BuiltInAfterRefusal;
            logging::Warn("Configuration: using the built-in one");
        }
    }
    if (source_ == Source::BuiltIn || source_ == Source::BuiltInAfterRefusal) {
        // The host tests decode and build it, so a failure means a broken build
        BuildConfiguration(kDefaultConfiguration, sizeof(kDefaultConfiguration), "built-in", false, false);
    }
    primitiveUses_.assign(PrimitiveCount(), 0);
    {
        std::vector<size_t> uses(PrimitiveCount());
        char why[64];
        if (CountPrimitiveUses(configuration_, uses.data(), why, sizeof(why))) {
            for (size_t t = 0; t < uses.size(); t++) primitiveUses_[t] = static_cast<uint8_t>(uses[t] < 0xFF ? uses[t] : 0xFF);
        }
    }
    CheckSounds();
}

float EffectBuilder::BlockTicks() const {
    // libDaisy's default block: 48 samples, 1 ms at 48 kHz
    float sampleRate = hardware_.AudioSampleRate();
    return sampleRate > 0.0f ? 48.0f / sampleRate * 1e6f * static_cast<float>(ticksPerUs_) : 0.0f;
}

bool EffectBuilder::BuildConfiguration(const uint8_t* record, size_t size, const char* what, bool strict,
                                      bool firstAfterUpload) {
    config::Error error = config::Decode(record, size, configuration_);
    if (error != config::Error::None) {
        logging::Error("Configuration: the %s one does not decode (%s)", what, config::ErrorName(error));
        configuration_ = config::Configuration{};
        return false;
    }
    char why[64];
    if (strict && !ConfigurationFits(configuration_, why, sizeof(why))) {
        logging::Error("Configuration %s (%s): %s", configuration_.name, what, why);
        return false;
    }
    PopulateEffects(&effects_, hardware_.AudioSampleRate(), configuration_, &effectCosts_, HeapFreeBytes);
    for (size_t i = 0; i < effects_.size() && i < effectCosts_.size(); ++i) {
        MeasureCost(effects_[i], effectCosts_[i], false);  // A chain is only ever run whole: no mono figures
    }
    ApplyCpuLimits(firstAfterUpload);
    if (strict && effects_.size() != configuration_.chains.size()) {
        logging::Error("Configuration %s (%s): %u of %u chains could be built; not used", configuration_.name, what,
                       static_cast<unsigned>(effects_.size()), static_cast<unsigned>(configuration_.chains.size()));
        ClearEffects();
        return false;
    }
    return true;
}

void EffectBuilder::ClearEffects() {
    for (Effect* effect : effects_) delete effect;  // Each releases its pooled buffers
    effects_.clear();
    effectCosts_.clear();
    costLogLine_ = 0;
}

void EffectBuilder::MeasurePrimitiveCosts() {
    // Before the configuration: every pool is free and the heap unused, and
    // each is deleted, releasing its buffers, before the next
    primitiveCosts_.assign(PrimitiveCount(), EffectCost{});
    typeDescriptions_.Reset(PrimitiveCount());
    float sampleRate = hardware_.AudioSampleRate();
    uint32_t startMs = System::GetNow();
    size_t measured = 0;
    for (size_t t = 0; t < primitiveCosts_.size(); t++) {
        size_t heapBefore = HeapFreeBytes();
        if (heapBefore < kHeapReserveBytes) break;
        size_t externalBefore = ExternalBytesClaimed();
        Effect* effect = CreatePrimitiveEffect(PrimitiveKey(t));
        if (!effect) continue;
        effect->Init(sampleRate);
        // At its defaults, before MeasureCost() moves its values
        if (!typeDescriptions_.Capture(t, effect)) {
            logging::Error("Describe: no room for %s's description", PrimitiveKey(t));
        }
        EffectCost& cost = primitiveCosts_[t];
        size_t heapAfter = HeapFreeBytes();
        cost.heapBytes = heapBefore > heapAfter ? static_cast<uint32_t>(heapBefore - heapAfter) : 0;
        cost.externalBytes = static_cast<uint32_t>(ExternalBytesClaimed() - externalBefore);
        MeasureCost(effect, cost, true);
        delete effect;
        measured++;
    }
    logging::Info("Costs: measured %u effect types in %u ms; descriptions %u bytes", static_cast<unsigned>(measured),
                  static_cast<unsigned>(System::GetNow() - startMs), static_cast<unsigned>(typeDescriptions_.Used()));
}

void EffectBuilder::MeasureCost(Effect* effect, EffectCost& cost, bool mono) {
    // libDaisy's default block: 48 samples, 1 ms at 48 kHz
    constexpr size_t kBlock  = 48;
    constexpr int    kBlocks = 16;
    static float silence[kBlock] = {};
    static float outL[kBlock];
#if !defined(PERSPECTIVE_PLATFORM_AMP)
    static float outR[kBlock];
#endif

    // Longest block of kBlocks, after one to warm the caches. Silence leaves
    // every buffer as Init() left it, so nothing is heard later; an effect
    // that does more work on a signal (an open gate) can cost more in play,
    // which the Update() timing line's callback maximum shows.
    auto longestBlock = [&](Effect* effect, bool oneChannel) {
        uint32_t longest = 0;
        for (int b = 0; b <= kBlocks; ++b) {
            uint32_t start = System::GetTick();
            if (oneChannel) {
                effect->Process(silence, outL, kBlock);
            }
#if !defined(PERSPECTIVE_PLATFORM_AMP)
            else {
                effect->ProcessStereo(silence, silence, outL, outR, kBlock);
            }
#endif
            uint32_t elapsed = System::GetTick() - start;
            if (b > 0 && elapsed > longest) longest = elapsed;
        }
        return longest;
    };

#if defined(PERSPECTIVE_PLATFORM_AMP)
    constexpr bool kOneChannel = true;  // The amp build's path is mono
#else
    constexpr bool kOneChannel = false;
#endif

    static std::vector<float> saved;
    {
        effect->OnSelected();
        cost.defaultTicks = longestBlock(effect, kOneChannel);

        // Every parameter at its maximum (an enum at its last option), then
        // back to what it was
        size_t count = effect->GetParameterCount();
        saved.assign(count, 0.0f);
        for (size_t p = 0; p < count; ++p) {
            EffectParameter* param = effect->GetParameter(p);
            saved[p] = param->GetValue();
            param->SetValue(param->GetMax());
        }
        effect->Update();
        cost.maxTicks = longestBlock(effect, kOneChannel);
        if (mono) cost.monoMaxTicks = kOneChannel ? cost.maxTicks : longestBlock(effect, true);
        for (size_t p = 0; p < count; ++p) {
            effect->GetParameter(p)->SetValue(saved[p]);
        }
        effect->Update();
        if (mono) cost.monoDefaultTicks = kOneChannel ? cost.defaultTicks : longestBlock(effect, true);
        effect->OnDeselected();
        cost.measured = true;
    }
}

void EffectBuilder::ApplyCpuLimits(bool firstAfterUpload) {
    // Starting thresholds (limits::kWarnPerMille, kRefusePerMille,
    // kKeepPerMille), to be tuned on hardware (roadmap phase 7): only the
    // selected chain runs, so each is checked alone against a block. Refuse
    // applies on the first startup after an upload, keep on any other
    // (protocol version 18)
    float blockTicks = BlockTicks();
    if (blockTicks <= 0.0f) return;
    const unsigned leaveOutPercent = limits::LeaveOutPerMille(firstAfterUpload) / 10u;

    for (size_t i = 0; i < effects_.size() && i < effectCosts_.size();) {
        const EffectCost& cost = effectCosts_[i];
        uint32_t worst = cost.defaultTicks > cost.maxTicks ? cost.defaultTicks : cost.maxTicks;
        uint16_t perMille = limits::PerMille(worst, blockTicks);
        unsigned percent = perMille / 10;
        switch (limits::CheckChainCpu(perMille, firstAfterUpload)) {
            case limits::CpuCheck::LeftOut:
                logging::Error("Chain %s: takes %u%% of a block, at or over %u%%; left out",
                               effects_[i]->GetTypeKey(), percent, leaveOutPercent);
                delete effects_[i];
                effects_.erase(effects_.begin() + static_cast<long>(i));
                effectCosts_.erase(effectCosts_.begin() + static_cast<long>(i));
                continue;
            case limits::CpuCheck::KeptOverRefuse:
                logging::Warn("Chain %s: takes %u%% of a block, over the %u%% it was checked against when uploaded; kept",
                              effects_[i]->GetTypeKey(), percent, limits::kRefusePerMille / 10u);
                break;
            case limits::CpuCheck::Warn:
                logging::Warn("Chain %s: takes %u%% of a block", effects_[i]->GetTypeKey(), percent);
                break;
            case limits::CpuCheck::Ok:
                break;
        }
        ++i;
    }
}

void EffectBuilder::CheckSounds() {
    for (size_t i = 0; i < configuration_.sounds.size(); ++i) {
        const config::Sound& sound = configuration_.sounds[i];
        SoundCheck check = CheckSound(sound, effects_);
        if (check != SoundCheck::Ok) {
            logging::Error("Sound %u (%s): %s", static_cast<unsigned>(i + 1), sound.chain, SoundCheckText(check));
        }
    }
}

void EffectBuilder::LogCosts() {
    // Logs written before the app connects are lost, so the lines wait for
    // the Debug log level, and repeat each time it is set
    if (hardware_.GetLink().GetLogLevel() != link::LogLevel::Debug) {
        costLogLine_ = 0;
        return;
    }
    if (costLogLine_ > effectCosts_.size()) return;
    // One line every 20 ms, so the link's queue keeps up
    uint32_t now = System::GetNow();
    if (now - costLogLastMs_ < 20) return;
    costLogLastMs_ = now;

    if (costLogLine_ == 0) {
        size_t inUse = static_cast<size_t>(mallinfo().uordblks);
        size_t free  = HeapFreeBytes();
        size_t effectsHeap = 0;
        size_t external = 0;
        for (const auto& cost : effectCosts_) {
            effectsHeap += cost.heapBytes;
            external += cost.externalBytes;
        }
        logging::Debug("Cost: heap %u KB in use, %u KB free of %u KB; effects %u KB heap, %u KB external RAM",
                       static_cast<unsigned>(inUse / 1024), static_cast<unsigned>(free / 1024),
                       static_cast<unsigned>(kHeapRegionBytes / 1024), static_cast<unsigned>(effectsHeap / 1024),
                       static_cast<unsigned>(external / 1024));
    } else {
        size_t i = costLogLine_ - 1;
        const EffectCost& cost = effectCosts_[i];
        unsigned defaultUs = static_cast<unsigned>(cost.defaultTicks / ticksPerUs_);
        unsigned maxUs     = static_cast<unsigned>(cost.maxTicks / ticksPerUs_);
        // Percent of the 1000 us block
        logging::Debug("Cost: %s heap %u B, external %u KB; %u us (%u%%) at defaults, %u us (%u%%) at maximum",
                       effects_[i]->GetTypeKey(), static_cast<unsigned>(cost.heapBytes),
                       static_cast<unsigned>(cost.externalBytes / 1024), defaultUs, defaultUs / 10,
                       maxUs, maxUs / 10);
    }
    ++costLogLine_;
}

} // namespace perspective
