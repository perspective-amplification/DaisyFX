// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_BLOCKEFFECT_H
#define PERSPECTIVE_BLOCKEFFECT_H

#include "compoundeffect.h"

namespace perspective {

// A series, parallel or split block in a chain (docs/design/chains.md). A
// block's options are internal parameters, so a chain can fix them or drive
// them from a control. A parallel block's:
//   ID 128         dry level (0-1, default 1)
//   ID 144 + i     gain of child i (0-2, default 1)
//   ID 176 + i     child i wet only (Off/On, default Off)
// A split block's (protocol version 20):
//   ID 129         mix to mono (Off/On, default Off)
//   ID 144, 145    left and right level (0-2, default 1)
// Series blocks have no parameters. At the defaults a block processes
// exactly as CompoundEffect does with passClean on and scaleParallel off.
class BlockEffect : public CompoundEffect {
public:
    static constexpr uint8_t kDryLevelId     = 128;
    static constexpr uint8_t kMixToMonoId    = 129;
    static constexpr uint8_t kBranchGainId   = 144;
    static constexpr uint8_t kBranchWetOnlyId = 176;
    static constexpr size_t  kMaxBranches    = 16;

    explicit BlockEffect(RoutingMode mode);
    BlockEffect(const char* key, const char* name, RoutingMode mode);

    // Children must be added before Init()
    void AddChild(Effect* effect) { AddEffect(effect); }

    void Init(float sampleRate) override;
    void Update() override;

protected:
    // Adds the block parameters (none for a series block); Init() calls it after
    // initialising the children. A chain calls it after adding its controls,
    // so the controls come first in its parameter list.
    void AddBlockParameters();

    // Applies the block parameters; called by Update()
    void ApplyBlockParameters();

    int blockParametersIndex_ = -1;  // Index of the first block parameter, or -1
};

} // namespace perspective

#endif // PERSPECTIVE_BLOCKEFFECT_H
