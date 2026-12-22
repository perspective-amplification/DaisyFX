// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "compoundeffect.h"
#include "../parameters/timeparameter.h"
#include <cstring>
#include <algorithm>

using namespace perspective;

CompoundEffect::CompoundEffect(const char* key, const char* name, RoutingMode mode)
    : Effect(key, name)
    , routingMode_(mode)
    , passClean_(true)
    , scaleParallel_(false)
    , tempBufferL_(nullptr)
    , tempBufferR_(nullptr)
    , bufferSize_(0)
    , initialized_(false)
{}

CompoundEffect::~CompoundEffect() {
    // Clean up child effects
    for (Effect* effect : effects_) {
        delete effect;
    }
    effects_.clear();
    
    // Clean up temporary buffers
    if (tempBufferL_) {
        delete[] tempBufferL_;
        tempBufferL_ = nullptr;
    }
    if (tempBufferR_) {
        delete[] tempBufferR_;
        tempBufferR_ = nullptr;
    }
}

size_t CompoundEffect::GetChildCount() const {
    return effects_.size();
}

Effect* CompoundEffect::GetChild(size_t index) const {
    return index < effects_.size() ? effects_[index] : nullptr;
}

RoutingMode CompoundEffect::GetRoutingMode() const {
    return routingMode_;
}

bool CompoundEffect::UsesExpressionPedal() const {
    for (const Effect* eff : effects_) {
        if (eff && eff->UsesExpressionPedal()) return true;
    }
    return false;
}

bool CompoundEffect::MakesClick() const {
    for (const Effect* eff : effects_) {
        if (eff && eff->MakesClick()) return true;
    }
    return false;
}

void CompoundEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;
    
    // Initialize all child effects
    for (Effect* effect : effects_) {
        if (effect) {
            effect->Init(sampleRate);
        }
    }
    
    // Allocate temporary buffers (assuming max 128 samples per block)
    bufferSize_ = 128;
    tempBufferL_ = new float[bufferSize_];
    tempBufferR_ = new float[bufferSize_];

    initialized_ = true;
}

void CompoundEffect::EnsureBufferSize(size_t size) {
    if (size <= bufferSize_) return;

    if (tempBufferL_) delete[] tempBufferL_;
    if (tempBufferR_) delete[] tempBufferR_;
    bufferSize_ = size;
    tempBufferL_ = new float[bufferSize_];
    tempBufferR_ = new float[bufferSize_];
}

void CompoundEffect::ProcessSide(size_t side, const float* in, float* out, size_t size) {
    if (side < effects_.size() && effects_[side]) {
        effects_[side]->Process(in, out, size);
    } else {
        std::memcpy(out, in, size * sizeof(float));
    }
    const float level = side < branchGains_.size() ? branchGains_[side] : 1.0f;
    if (level != 1.0f) {
        for (size_t i = 0; i < size; i++) out[i] *= level;
    }
}

void CompoundEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_ || effects_.empty()) {
        // Bypass - pass through dry signal
        std::memcpy(out, in, size * sizeof(float));
        return;
    }

    EnsureBufferSize(size);

    if (routingMode_ == RoutingMode::SERIES) {
        // Series processing: output of one effect feeds into next
        // First effect processes input
        if (effects_[0]) {
            effects_[0]->Process(in, out, size);
        }
        
        // Subsequent effects use temp buffer for ping-pong processing
        for (size_t i = 1; i < effects_.size(); i++) {
            if (effects_[i]) {
                // Copy current output to temp buffer
                std::memcpy(tempBufferL_, out, size * sizeof(float));
                // Process temp buffer to output
                effects_[i]->Process(tempBufferL_, out, size);
            }
        }
    } else if (routingMode_ == RoutingMode::SPLIT) {
        // One channel (the amp build): both sides get it, and the output is
        // their average, as the stereo build's with one output plugged in
        ProcessSide(0, in, out, size);
        ProcessSide(1, in, tempBufferL_, size);
        for (size_t i = 0; i < size; i++) out[i] = 0.5f * (out[i] + tempBufferL_[i]);
    } else {
        // Parallel processing: all effects process same input, outputs are mixed
        // Clear output buffer
        std::memset(out, 0, size * sizeof(float));
        
        // Add clean signal if enabled
        if (passClean_ && dryLevel_ == 1.0f) {
            std::memcpy(out, in, size * sizeof(float));
        } else if (passClean_ && dryLevel_ != 0.0f) {
            for (size_t i = 0; i < size; i++) out[i] = in[i] * dryLevel_;
        }
        
        // Process each effect and accumulate
        float scale = scaleParallel_ ? (1.0f / static_cast<float>(effects_.size())) : 1.0f;
        for (size_t e = 0; e < effects_.size(); e++) {
            Effect* effect = effects_[e];
            float gain = scale * (e < branchGains_.size() ? branchGains_[e] : 1.0f);
            if (effect) {
                effect->Process(in, tempBufferL_, size);
                
                // Mix into output
                for (size_t i = 0; i < size; i++) {
                    out[i] += tempBufferL_[i] * gain;
                }
            }
        }
    }
}

void CompoundEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || effects_.empty()) {
        // Bypass - pass through dry signal
        std::memcpy(outL, inL, size * sizeof(float));
        std::memcpy(outR, inR, size * sizeof(float));
        return;
    }
    
    EnsureBufferSize(size);


    if (routingMode_ == RoutingMode::SERIES) {
        // Series processing: output of one effect feeds into next
        // First effect processes input
        if (effects_[0]) {
            effects_[0]->ProcessStereo(inL, inR, outL, outR, size);
        }
        
        // Subsequent effects use temp buffer for ping-pong processing
        for (size_t i = 1; i < effects_.size(); i++) {
            if (effects_[i]) {
                // Copy current output to temp buffers
                std::memcpy(tempBufferL_, outL, size * sizeof(float));
                std::memcpy(tempBufferR_, outR, size * sizeof(float));
                // Process temp buffers to output
                effects_[i]->ProcessStereo(tempBufferL_, tempBufferR_, outL, outR, size);
            }
        }
    } else if (routingMode_ == RoutingMode::SPLIT) {
        // The left channel through the first side, the right through the second
        ProcessSide(0, inL, outL, size);
        ProcessSide(1, inR, outR, size);
        if (mixToMono_) {
            for (size_t i = 0; i < size; i++) outL[i] = outR[i] = 0.5f * (outL[i] + outR[i]);
        }
    } else {
        // Parallel processing: all effects process same input, outputs are mixed
        // Clear output buffers
        std::memset(outL, 0, size * sizeof(float));
        std::memset(outR, 0, size * sizeof(float));
        
        // Add clean signal if enabled
        if (passClean_ && dryLevel_ == 1.0f) {
            std::memcpy(outL, inL, size * sizeof(float));
            std::memcpy(outR, inR, size * sizeof(float));
        } else if (passClean_ && dryLevel_ != 0.0f) {
            for (size_t i = 0; i < size; i++) {
                outL[i] = inL[i] * dryLevel_;
                outR[i] = inR[i] * dryLevel_;
            }
        }
        
        // Process each effect and accumulate
        float scale = scaleParallel_ ? (1.0f / static_cast<float>(effects_.size())) : 1.0f;
        for (size_t e = 0; e < effects_.size(); e++) {
            Effect* effect = effects_[e];
            float gain = scale * (e < branchGains_.size() ? branchGains_[e] : 1.0f);
            if (effect) {
                effect->ProcessStereo(inL, inR, tempBufferL_, tempBufferR_, size);
                
                // Mix into output
                for (size_t i = 0; i < size; i++) {
                    outL[i] += tempBufferL_[i] * gain;
                    outR[i] += tempBufferR_[i] * gain;
                }
            }
        }
    }
}

void CompoundEffect::Update() {
    // Update all child effects
    for (Effect* effect : effects_) {
        if (effect) {
            effect->Update();
        }
    }
}

void CompoundEffect::SetKeyInput(const float* key, size_t size) {
    keyInput_ = key;
    keySize_ = size;

    // Children need the pedal input, not this compound's input — the whole
    // point is that a nested gate keys off the dry guitar regardless of how
    // many effects sit ahead of it in the chain.
    for (Effect* effect : effects_) {
        if (effect) {
            effect->SetKeyInput(key, size);
        }
    }
}

void CompoundEffect::SetTempo(float tempoHz) {
    tempo_ = tempoHz;

    // A compound keeps its tempo in its own time parameters (as a beat in ms)
    // and passes it to its children in Update(). Tap tempo sets those that
    // are in tempo mode.
    if (tempoHz > 0.0f) {
        for (EffectParameter* p : parameters_) {
            if (p && p->GetKind() == ParameterKind::TIME &&
                static_cast<TimeParameter*>(p)->GetDisplayMode() == TimeDisplayMode::TEMPO_BPM &&
                !static_cast<TimeParameter*>(p)->GetTempoParameter()) {
                p->SetValue(1000.0f / tempoHz);
            }
        }
    }
    
    // Propagate tempo to all child effects
    for (Effect* effect : effects_) {
        if (effect) {
            effect->SetTempo(tempoHz);
        }
    }
}

void CompoundEffect::SetMetronomeEnabled(bool enabled) {
    metronomeEnabled_ = enabled;
    
    // Propagate metronome state to all child effects
    for (Effect* effect : effects_) {
        if (effect) {
            effect->SetMetronomeEnabled(enabled);
        }
    }
}

void CompoundEffect::SetMetronomeLevel(float level) {
    for (Effect* effect : effects_) {
        if (effect) {
            effect->SetMetronomeLevel(level);
        }
    }
}

float CompoundEffect::GetTempoPulseBrightness() const {
    float maxBrightness = 0.0f;
    for (const Effect* effect : effects_) {
        if (effect) {
            maxBrightness = std::max(maxBrightness, effect->GetTempoPulseBrightness());
        }
    }
    return maxBrightness;
}

void CompoundEffect::OnSelected() {
    for (Effect* effect : effects_) {
        if (effect) {
            effect->OnSelected();
        }
    }
}

void CompoundEffect::OnDeselected() {
    for (Effect* effect : effects_) {
        if (effect) {
            effect->OnDeselected();
        }
    }
}

void CompoundEffect::MarkAudioStale() {
    for (Effect* effect : effects_) {
        if (effect) effect->MarkAudioStale();
    }
}

size_t CompoundEffect::StaleAudioBytes() const {
    size_t bytes = 0;
    for (const Effect* effect : effects_) {
        if (effect) bytes += effect->StaleAudioBytes();
    }
    return bytes;
}

size_t CompoundEffect::ClearStaleAudio(size_t budget) {
    size_t cleared = 0;
    for (Effect* effect : effects_) {
        if (cleared >= budget) break;
        if (effect) cleared += effect->ClearStaleAudio(budget - cleared);
    }
    return cleared;
}

void CompoundEffect::AddEffect(Effect* effect) {
    if (effect) {
        effects_.push_back(effect);

        // Only initialize here if Init() has already run — otherwise Init()
        // will pick this effect up, and doing it twice would duplicate the
        // child's parameter list.
        if (initialized_) {
            effect->Init(sampleRate_);
        }
    }
}

const std::vector<Effect*>& CompoundEffect::GetEffects() const {
    return effects_;
}

void CompoundEffect::SetPassClean(bool passClean) {
    passClean_ = passClean;
}

bool CompoundEffect::GetPassClean() const {
    return passClean_;
}

void CompoundEffect::SetScaleParallel(bool scaleParallel) {
    scaleParallel_ = scaleParallel;
}

bool CompoundEffect::GetScaleParallel() const {
    return scaleParallel_;
}

bool CompoundEffect::HasTempoMode() const {
    for (const auto* effect : effects_) {
        if (effect->HasTempoMode()) return true;
    }
    return false;
}
