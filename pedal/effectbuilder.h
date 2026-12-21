// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_EFFECTBUILDER_H
#define PERSPECTIVE_PEDAL_EFFECTBUILDER_H

// Builds the effects the pedal plays from its configuration
// (docs/design/configurations.md): the stored one, then the copy stored
// before it, then the built-in one. Measures what each effect type and each
// built chain costs, leaves out a chain that would take too much of a
// block, checks the configuration's sounds against what was built, and logs
// the costs once the log level is Debug. Runs at startup, before audio.
//
// It owns the effects; Perspective plays them, selects among them and
// connects their display callbacks.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../core/config/config.h"
#include "../core/describe/description.h"
#include "../effects/effectcost.h"

namespace perspective {

class Effect;
class Hardware;
class PedalStore;

// Heap never allocated from the system, plus freed blocks
size_t HeapFreeBytes();

class EffectBuilder {
public:
    // Which configuration is running, as GET_CONFIGURATION reports it
    enum class Source : uint8_t {
        BuiltIn = 0,               // None is stored
        Stored = 1,
        BuiltInAfterRefusal = 2,   // The stored copies could not be built
        PreviousAfterRefusal = 3,  // The newest stored copy could not be built
    };

    EffectBuilder(Hardware& hardware, PedalStore& store);

    // Measures each effect type, then builds the configuration.
    // ticksPerUs is the tick timer's rate
    void Build(uint32_t ticksPerUs);

    std::vector<Effect*>& Effects() { return effects_; }
    // The configuration the effects were built from. Its chain entries
    // point into the record it was decoded from, which the builder keeps
    const config::Configuration& Configuration() const { return configuration_; }
    Source GetSource() const { return source_; }

    // What each built chain costs, in Effects() order; what one of each
    // primitive costs and how many the configuration uses, in
    // PrimitiveKey() order
    const std::vector<EffectCost>& EffectCosts() const { return effectCosts_; }
    const std::vector<EffectCost>& PrimitiveCosts() const { return primitiveCosts_; }
    const std::vector<uint8_t>& PrimitiveUses() const { return primitiveUses_; }
    // Each primitive's description at its defaults, captured as it is
    // measured, in PrimitiveKey() order (protocol version 12: DESCRIBE_TYPE)
    const describe::TypeDescriptions& TypeDescriptions() const { return typeDescriptions_; }
    // A block's length in timer ticks; 0 before the sample rate is known
    float BlockTicks() const;

    // Logs what each effect costs, a line at a time, once the log level is
    // Debug, and again each time it is set. Call often from the foreground
    void LogCosts();

private:
    // Decodes a configuration record, which must outlive the effects, and
    // builds it. Strict: refuses one that does not fit (ConfigurationFits())
    // and, if any chain is left out for heap or CPU, deletes what it built;
    // false either way. Otherwise builds what it can.
    // firstAfterUpload: leave a chain out at the refuse level rather than
    // keep (protocol version 18)
    bool BuildConfiguration(const uint8_t* record, size_t size, const char* what, bool strict,
                            bool firstAfterUpload);
    // Deletes every effect, releasing its buffers
    void ClearEffects();
    // Builds one of each primitive in turn, before the configuration,
    // measures what it costs (protocol version 8: GET_COSTS) and captures
    // its description (protocol version 12: DESCRIBE_TYPE)
    void MeasurePrimitiveCosts();
    // Times one effect on blocks of silence: the longest block at its
    // values, then with every parameter at its maximum, leaving its values
    // as they were. mono: also on one channel, as inside a split block
    void MeasureCost(Effect* effect, EffectCost& cost, bool mono);
    // Drops an effect that would take too much of a block, at the refuse
    // level on the first startup after an upload and at keep on any other;
    // warns of one near it
    void ApplyCpuLimits(bool firstAfterUpload);
    // Logs sounds the built effects cannot apply
    void CheckSounds();

    Hardware& hardware_;
    PedalStore& store_;
    uint32_t ticksPerUs_ = 1;
    std::vector<Effect*> effects_;
    config::Configuration configuration_;
    Source source_ = Source::BuiltIn;
    std::vector<EffectCost> effectCosts_;
    std::vector<EffectCost> primitiveCosts_;
    std::vector<uint8_t> primitiveUses_;
    describe::TypeDescriptions typeDescriptions_;
    size_t costLogLine_ = 0;  // Next line LogCosts() writes; 0 is the summary
    uint32_t costLogLastMs_ = 0;
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_EFFECTBUILDER_H
