// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "blockeffect.h"

#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"

using namespace perspective;

namespace {

const char* ModeKey(RoutingMode mode) {
    return mode == RoutingMode::PARALLEL ? "parallel" : mode == RoutingMode::SPLIT ? "split" : "series";
}

const char* ModeName(RoutingMode mode) {
    return mode == RoutingMode::PARALLEL ? "Parallel" : mode == RoutingMode::SPLIT ? "Split" : "Series";
}

} // namespace

BlockEffect::BlockEffect(RoutingMode mode)
    : BlockEffect(ModeKey(mode), ModeName(mode), mode) {
}

BlockEffect::BlockEffect(const char* key, const char* name, RoutingMode mode)
    : CompoundEffect(key, name, mode) {
    passClean_ = true;
    scaleParallel_ = false;
}

void BlockEffect::Init(float sampleRate) {
    CompoundEffect::Init(sampleRate);
    AddBlockParameters();
}

void BlockEffect::AddBlockParameters() {
    if (blockParametersIndex_ >= 0) return;

    // Hidden (no display row) and internal: see EffectParameter::SetInternal()
    if (routingMode_ == RoutingMode::SPLIT) {
        blockParametersIndex_ = static_cast<int>(GetParameterCount());
        auto* mix = new EnumParameter("Mix To Mono", {"Off", "On"}, 0, -1);
        mix->SetInternal(true);
        AddParameter(kMixToMonoId, mix);
        for (uint8_t side = 0; side < 2; side++) {
            auto* level = new ValueParameter(side == 0 ? "Left Level" : "Right Level", 0.0f, 2.0f, 1.0f, -1);
            level->SetInternal(true);
            AddParameter(static_cast<uint8_t>(kBranchGainId + side), level);
        }
        return;
    }
    if (routingMode_ != RoutingMode::PARALLEL) return;

    blockParametersIndex_ = static_cast<int>(GetParameterCount());
    auto* dry = new ValueParameter("Dry", 0.0f, 1.0f, 1.0f, -1);
    dry->SetInternal(true);
    AddParameter(kDryLevelId, dry);

    const size_t branches = effects_.size() < kMaxBranches ? effects_.size() : kMaxBranches;
    for (size_t i = 0; i < branches; i++) {
        auto* gain = new ValueParameter("Gain", 0.0f, 2.0f, 1.0f, -1);
        gain->SetInternal(true);
        AddParameter(static_cast<uint8_t>(kBranchGainId + i), gain);
    }
    for (size_t i = 0; i < branches; i++) {
        auto* wetOnly = new EnumParameter("Wet Only", {"Off", "On"}, 0, -1);
        wetOnly->SetInternal(true);
        AddParameter(static_cast<uint8_t>(kBranchWetOnlyId + i), wetOnly);
    }
}

void BlockEffect::ApplyBlockParameters() {
    if (blockParametersIndex_ < 0) return;
    const size_t base = static_cast<size_t>(blockParametersIndex_);
    if (routingMode_ == RoutingMode::SPLIT) {
        mixToMono_ = GetParameter(base)->GetValue() >= 0.5f;
        branchGains_.resize(2);
        for (size_t side = 0; side < 2; side++) branchGains_[side] = GetParameter(base + 1 + side)->GetValue();
        return;
    }
    const size_t branches = effects_.size() < kMaxBranches ? effects_.size() : kMaxBranches;
    if (base + 1 + 2 * branches > GetParameterCount()) return;

    dryLevel_ = GetParameter(base)->GetValue();
    branchGains_.resize(branches);
    for (size_t i = 0; i < branches; i++) {
        branchGains_[i] = GetParameter(base + 1 + i)->GetValue();
        if (effects_[i]) effects_[i]->SetWetOnly(GetParameter(base + 1 + branches + i)->GetValue() >= 0.5f);
    }
}

void BlockEffect::Update() {
    ApplyBlockParameters();
    CompoundEffect::Update();
}
