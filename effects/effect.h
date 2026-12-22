// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_EFFECT_H
#define PERSPECTIVE_EFFECT_H

#include "../parameters/effectparameter.h"
#include <vector>
#include <functional>
//#include <memory>

namespace perspective {


// How a compound effect combines its children.
enum class RoutingMode {
    NONE,      // A primitive effect: no children to combine
    SERIES,    // Effects process in sequence (output of one feeds into next)
    PARALLEL,  // Effects process in parallel (same input, outputs mixed)
    SPLIT      // Two effects, one for the left channel and one for the right, each in mono
};

// Base class for audio effects
class Effect {
public:
    // key is the effect type's stable identifier (lower case, digits and
    // underscores, at most 15 characters). Presets and the control protocol
    // refer to the effect type by key, so never change an existing key.
    Effect(const char* key, const char* name);
    virtual ~Effect();

    // Initialize the effect (called once during setup)
    // The Init method should set up any parameters to control the effect.
    // Because different parameter types map to different physical controls,
    // the index of different parameters will not be sequential.
    virtual void Init(float sampleRate) = 0;

    // Process audio - must be implemented by derived classes
    virtual void Process(const float* in, float* out, size_t size) = 0;

    // Process stereo audio (default implementation calls mono Process)
    virtual void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size);

    // Update effect parameters - called when parameters change
    virtual void Update() = 0;

    // Supply the pedal's own input block as a sidechain/key source for the
    // coming block. Effects whose detector should follow the dry guitar rather
    // than whatever feeds them — a noise gate sitting after a drive stage, say
    // — key off this instead of their own input buffer. Set once per block,
    // before Process(). The pointer is only valid for that block.
    virtual void SetKeyInput(const float* key, size_t size);

    // Set tempo (called from tap tempo)
    virtual void SetTempo(float tempo);

    // The parameter holding the tempo in BPM, which tap tempo writes; nullptr
    // if the effect has none, or (a compound) its children hold the tempo
    virtual EffectParameter* GetTempoParameter() const { return nullptr; }
    
    // Set/get metronome enabled state (global from Perspective)
    virtual void SetMetronomeEnabled(bool enabled);
    bool GetMetronomeEnabled() const;
    virtual void SetMetronomeLevel(float level);
    virtual float GetTempoPulseBrightness() const;
    virtual float GetEnvelopeBrightness() const;
    virtual bool HasTempoMode() const;
    virtual bool UsesExpressionPedal() const;
    // Whether it makes the metronome's click as it is set now, or something
    // in it does: a delay does in its tempo mode
    virtual bool MakesClick() const { return false; }

    // Lifecycle hooks when an effect becomes current or is no longer current.
    virtual void OnSelected();
    virtual void OnDeselected();

    // Retained audio (retainedaudio.h): the delay lines and reverb tanks an
    // effect keeps between selections. Perspective marks a left effect's
    // retained audio stale, clears it from the foreground a piece at a time
    // while the effect is not current, and clears the rest when it is selected
    // again, so a left effect never plays out what it held. Sounds on the same
    // chain keep their tails: the chain is not left. Compounds pass these to
    // their children. None of them may run while the audio callback is
    // processing the effect.
    virtual void MarkAudioStale();
    // Bytes still to clear; 0 when nothing is stale
    virtual size_t StaleAudioBytes() const;
    // Clears up to budget bytes; returns the bytes cleared
    virtual size_t ClearStaleAudio(size_t budget);

    // Get effect name
    const char* GetName() const;

    // Stable type key and the version of its parameter schema (see AddParameter)
    const char* GetTypeKey() const;
    uint16_t GetSchemaVersion() const;

    // Child effects, for compound effects; none for a primitive effect
    virtual size_t GetChildCount() const;
    virtual Effect* GetChild(size_t index) const;
    virtual RoutingMode GetRoutingMode() const;

    // The chain record the effect was built from (docs/design/chains.md),
    // for GET_CHAIN; nullptr, with size 0, if it is not a chain
    virtual const uint8_t* GetChainRecord(size_t& size) const { size = 0; return nullptr; }

    // Enable/disable the effect
    void SetEnabled(bool enabled);
    bool IsEnabled() const;
    
    // Set wet-only mode (for parallel mixing in compound effects)
    void SetWetOnly(bool wetOnly);
    bool IsWetOnly() const;

    // Get parameter by index
    EffectParameter* GetParameter(size_t index);
    size_t GetParameterCount() const;

    // Get parameter by its stable ID, or nullptr
    EffectParameter* FindParameterById(uint8_t id);
    
    // Set callback for display updates
    void SetDisplayUpdateCallback(std::function<void(EffectParameter*, size_t)> callback);

protected:
    // Adds a parameter with a stable ID, unique within this effect. Presets
    // store values by ID, so never reuse or renumber an ID: give a new
    // parameter a new ID. If an existing parameter's meaning or range changes,
    // bump the schema version instead; presets saved with another schema
    // version are not loaded.
    void AddParameter(uint8_t id, EffectParameter* param);
    void SetSchemaVersion(uint16_t version);
    
    // Request a parameter display update (calls the callback if set)
    void RequestParameterDisplayUpdate(size_t parameterIndex);

    const char* key_;
    const char* name_;
    uint16_t schemaVersion_;
    std::vector<EffectParameter*> parameters_;
    bool enabled_;
    bool wetOnly_;  // If true, output wet signal only (for parallel compound effects)
    bool metronomeEnabled_;  // Global metronome state (set by Perspective)

    // Sidechain key source for the current block; null when none was supplied
    const float* keyInput_;
    size_t keySize_;

    float sampleRate_;
    float tempo_;
    std::function<void(EffectParameter*, size_t)> displayUpdateCallback_;
};

} // namespace perspective

#endif // PERSPECTIVE_EFFECT_H
