// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "blockeffect.h"

#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"

using namespace perspective;

BlockEffect::BlockEffect(RoutingMode mode)
    : BlockEffect(mode == RoutingMode::PARALLEL ? "parallel" : "series",
                  mode == RoutingMode::PARALLEL ? "Parallel" : "Series", mode) {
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
    if (routingMode_ != RoutingMode::PARALLEL || dryLevelIndex_ >= 0) return;

    // Hidden (no display row) and internal: see EffectParameter::SetInternal()
    dryLevelIndex_ = static_cast<int>(GetParameterCount());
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
    if (dryLevelIndex_ < 0) return;
    const size_t base = static_cast<size_t>(dryLevelIndex_);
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
