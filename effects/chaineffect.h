// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CHAINEFFECT_H
#define PERSPECTIVE_CHAINEFFECT_H

#include "blockeffect.h"
#include "../core/chain/chain.h"

#include <memory>
#include <vector>

namespace perspective {

class EnumParameter;
class Metronome;

// An effect built from a chain record (docs/design/chains.md). It is the
// chain's root block (node 0), carrying the chain's key, name, schema
// version and controls; its children are blocks and primitive effects.
//
// Init() builds the tree, adds the controls as parameters and sets the
// fixed values. Update() applies the mappings, then updates the tree. If
// the chain cannot be built (an unknown effect key, or a fixed value or
// mapping naming a parameter that does not exist), IsValid() is false,
// GetError() says why, and the effect passes audio through unchanged.
class ChainEffect : public BlockEffect {
public:
    // Creates a primitive effect by type key, or returns nullptr
    using CreateFn = Effect* (*)(const char* key);

    ChainEffect(const chain::Spec& spec, CreateFn create);
    ~ChainEffect() override;

    void Init(float sampleRate) override;
    void Update() override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;

    // Tap tempo writes the chain's tempo control (in BPM), if it has one
    void SetTempo(float tempoHz) override;
    EffectParameter* GetTempoParameter() const override { return tempoControl_; }

    // The click and the tempo LED come from the chain's tempo effects, or from
    // the chain itself if it has a tempo control but no tempo effect
    void SetMetronomeLevel(float level) override;
    bool MakesClick() const override { return metronome_ || BlockEffect::MakesClick(); }

    float GetEnvelopeBrightness() const override;
    float GetTempoPulseBrightness() const override;

    bool IsValid() const { return valid_; }
    const char* GetError() const { return error_; }

    // The record the chain was built from, which must outlive it (inside the
    // configuration record it came from). Without one, GetChainRecord() returns
    // nullptr and the app cannot read the chain's structure.
    void SetRecord(const uint8_t* data, size_t size) { record_ = data; recordSize_ = size; }
    const uint8_t* GetChainRecord(size_t& size) const override { size = recordSize_; return record_; }

    // The effect at a node, in pre-order as in the record; nullptr if none
    Effect* GetNode(size_t node) const { return node < nodes_.size() ? nodes_[node] : nullptr; }

private:
    struct ResolvedMapping {
        EffectParameter* control;
        EffectParameter* target;
        EffectParameter* condition;  // nullptr for none
        float conditionOption;
        chain::MappingKind kind;
        float scale;
        float offset;
    };

    struct TimeControl {
        size_t index;     // Parameter index
        bool tempoMode;   // Last seen, to redraw the row when it changes
    };

    bool BuildTree();
    bool AddControls();
    bool Resolve();
    float ProcessMetronome();
    EffectParameter* FindTarget(uint8_t node, uint8_t id) const;
    const char* Keep(const char* text);
    void Fail(const char* error);

    chain::Spec spec_;
    CreateFn create_;
    bool valid_ = true;
    char error_[48] = {};

    std::vector<Effect*> nodes_;               // Pre-order; nodes_[0] == this
    std::vector<ResolvedMapping> mappings_;
    std::vector<TimeControl> timeControls_;
    std::vector<char*> strings_;               // Names and options the parameters point to
    std::vector<const char**> optionLists_;
    EffectParameter* tempoControl_ = nullptr;
    std::unique_ptr<Metronome> metronome_;     // Only if no tempo effect makes the click
    const uint8_t* record_ = nullptr;
    size_t recordSize_ = 0;
};

} // namespace perspective

#endif // PERSPECTIVE_CHAINEFFECT_H
