// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_COMPOUNDEFFECT_H
#define PERSPECTIVE_COMPOUNDEFFECT_H

#include "effect.h"
#include <vector>

namespace perspective {

// Abstract base class for compound effects that combine multiple effects
class CompoundEffect : public Effect {
public:
    CompoundEffect(const char* key, const char* name, RoutingMode mode);
    virtual ~CompoundEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;
    void SetKeyInput(const float* key, size_t size) override;
    void SetTempo(float tempoHz) override;
    void SetMetronomeEnabled(bool enabled) override;
    void SetMetronomeLevel(float level) override;
    float GetTempoPulseBrightness() const override;
    bool HasTempoMode() const override;
    void OnSelected() override;
    void OnDeselected() override;
    void MarkAudioStale() override;
    size_t StaleAudioBytes() const override;
    size_t ClearStaleAudio(size_t budget) override;
    bool UsesExpressionPedal() const override;
    bool MakesClick() const override;
    size_t GetChildCount() const override;
    Effect* GetChild(size_t index) const override;
    RoutingMode GetRoutingMode() const override;

protected:
    // Add an effect to the compound effect
    void AddEffect(Effect* effect);
    
    // Get child effects
    const std::vector<Effect*>& GetEffects() const;
    
    // Set/get whether to pass clean signal through in parallel mode
    void SetPassClean(bool passClean);
    bool GetPassClean() const;
    
    // Set/get whether to scale parallel effects output
    void SetScaleParallel(bool scaleParallel);
    bool GetScaleParallel() const;
    
    // Routing mode
    RoutingMode routingMode_;
    
    // Pass clean signal through in parallel mode (default true)
    bool passClean_;
    
    // Scale parallel effects output by 1/N (default false)
    bool scaleParallel_;

    // Parallel: level of the clean signal while passClean_ is set (default
    // 1), and a gain for each child in order (default 1 for any not set)
    float dryLevel_ = 1.0f;
    std::vector<float> branchGains_;

    // Split: put the average of the two sides on both channels. branchGains_
    // holds the sides' levels, left then right
    bool mixToMono_ = false;
    
    // Child effects
    std::vector<Effect*> effects_;
    
    // Temporary buffers for processing
    float* tempBufferL_;
    float* tempBufferR_;
    size_t bufferSize_;

    // True once Init() has run. AddEffect() uses this to decide whether a
    // newly added effect still needs initializing: children added before Init()
    // are initialized by Init() itself, so initializing them here as well would
    // run their Init() twice and duplicate their parameter lists.
    bool initialized_;

    // Split: runs one side in mono and applies its level
    void ProcessSide(size_t side, const float* in, float* out, size_t size);

    // Grow the temp buffers if a block larger than the current allocation arrives
    void EnsureBufferSize(size_t size);
};

} // namespace perspective

#endif // PERSPECTIVE_COMPOUNDEFFECT_H