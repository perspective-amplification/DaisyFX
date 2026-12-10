// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PRIMITIVEFACTORY_H
#define PERSPECTIVE_PRIMITIVEFACTORY_H

#include <cstddef>
#include <cstdint>

namespace perspective {

class Effect;

// Creates an uninitialised primitive effect by type key, for chains
// (ChainEffect). Returns nullptr for an unknown key, a compound, or an
// effect that is not used in chains (the tuner and the amp's cab sim).
Effect* CreatePrimitiveEffect(const char* key);

class ChainEffect;

// Creates an uninitialised ChainEffect from the factory chain with this key
// (chains/*.json, compiled into factorychains.h). Returns nullptr if there is
// no such chain or its record does not decode; a chain that decodes but
// cannot be built reports it after Init() (ChainEffect::IsValid()).
ChainEffect* CreateFactoryChain(const char* key);

// Creates an uninitialised ChainEffect from a chain record, which must
// outlive it. Returns nullptr if the record does not decode.
ChainEffect* CreateChain(const uint8_t* data, size_t size);

} // namespace perspective

#endif // PERSPECTIVE_PRIMITIVEFACTORY_H
