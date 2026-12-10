// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CHAINMIGRATIONS_H
#define PERSPECTIVE_CHAINMIGRATIONS_H

namespace perspective {

class ChainEffect;
struct PresetData;

// Converts a preset saved by a C++ compound before it became a factory chain,
// where the chain changed what a control means (docs/design/chains.md,
// Presets). Called by ChainEffect::OnPresetApplied() after the preset's
// values are set; does nothing for other chains or for presets saved since.
void MigrateChainPreset(ChainEffect& chain, const PresetData& preset);

} // namespace perspective

#endif // PERSPECTIVE_CHAINMIGRATIONS_H
