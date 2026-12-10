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

// How many instances of a primitive can be built: the size of the buffer
// pool it claims from (docs/design/audio-and-effects.md), or SIZE_MAX if it
// claims none. 0 if there is no such primitive.
size_t PrimitiveInstanceLimit(const char* key);

// The primitives, in key order: how many, and each one's key (nullptr past
// the end)
size_t PrimitiveCount();
const char* PrimitiveKey(size_t index);

class ChainEffect;

// Creates an uninitialised ChainEffect from the factory chain with this key
// (chains/*.json, compiled into factorychains.h). Returns nullptr if there is
// no such chain or its record does not decode; a chain that decodes but
// cannot be built reports it after Init() (ChainEffect::IsValid()).
ChainEffect* CreateFactoryChain(const char* key);

// Creates an uninitialised ChainEffect from a chain record, which must
// outlive it. Returns nullptr if the record does not decode.
ChainEffect* CreateChain(const uint8_t* data, size_t size);

namespace config {
struct Configuration;
}

// Whether a decoded configuration can be built, as far as can be told
// without building it: every effect it names, as a chain or inside one, is a
// primitive this firmware has, every chain record decodes, and no primitive
// is used more times than its pool holds. If not, writes the reason to why.
// Heap and CPU are checked when it is built.
bool ConfigurationFits(const config::Configuration& configuration, char* why, size_t cap);

// Counts each primitive's uses in a configuration, as chains and inside
// them, into uses (PrimitiveCount() entries, in PrimitiveKey() order).
// False, with the reason in why, if it names an effect this firmware does
// not have or a chain record does not decode; uses then counts only what
// came before.
bool CountPrimitiveUses(const config::Configuration& configuration, size_t* uses, char* why, size_t cap);

} // namespace perspective

#endif // PERSPECTIVE_PRIMITIVEFACTORY_H
