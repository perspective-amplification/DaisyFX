// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PRIMITIVEFACTORY_H
#define PERSPECTIVE_PRIMITIVEFACTORY_H

namespace perspective {

class Effect;

// Creates an uninitialised primitive effect by type key, for chains
// (ChainEffect). Returns nullptr for an unknown key, a compound, or an
// effect that is not used in chains (the tuner and the amp's cab sim).
Effect* CreatePrimitiveEffect(const char* key);

} // namespace perspective

#endif // PERSPECTIVE_PRIMITIVEFACTORY_H
