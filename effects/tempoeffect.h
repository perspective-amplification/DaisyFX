// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_TEMPOEFFECT_H
#define PERSPECTIVE_TEMPOEFFECT_H

#include "effect.h"
#include "../parameters/timeparameter.h"
#include "daisysp.h"

using namespace daisysp;

namespace perspective {

// Abstract base class for effects that use tempo and subdivision
// The metronome sound chosen in the settings: 0 bass, 1 snare, 2 high,
// 3 click. Defined with Perspective (perspective.cpp); host tests define
// their own, so tempo effects build without the application.
int CurrentMetronomeMode();

class TempoEffect : public Effect {
public:
    TempoEffect(const char* key, const char* name);
    virtual ~TempoEffect();
    float GetTempoPulseBrightness() const override;
    bool HasTempoMode() const override { return true; }

    // Tap tempo: sets the Tempo parameter. Only followed in tempo mode.
    void SetTempo(float tempoHz) override;
    EffectParameter* GetTempoParameter() const override {
        return tempoParamIndex_ >= 0 && static_cast<size_t>(tempoParamIndex_) < parameters_.size()
            ? parameters_[tempoParamIndex_] : nullptr;
    }

    // Presets saved before the Tempo parameter existed kept the tempo in the
    // Time parameter, and applied the note in time mode too: convert them.
    void OnPresetApplied(const PresetData& preset) override;

    // Length of a subdivision option (0-7) in quarter notes
    static float SubdivisionMultiplier(int index);

    // The delay time the current parameters give, in seconds
    float GetDelayTime() { return CalculateDelayTime(); }

    // The longest delay: the most a Time control can set. In tempo mode a slow
    // tempo with a long note can ask for more (up to 8 s at 30 BPM, a half
    // note and ratio 2), and gets this.
    static constexpr float kMaxDelaySeconds = 2.0f;
    // Delay line length for kMaxDelaySeconds at 48 kHz, with a few samples
    // spare for interpolation and modulation
    static constexpr size_t kMaxDelaySamples = 48000 * 2 + 64;

    static constexpr float kMinBpm = 30.0f;
    static constexpr float kMaxBpm = 300.0f;
    static constexpr float kDefaultBpm = 120.0f;
    void SetMetronomeLevel(float level) override { metronomeLevel_ = level; }

    // Canonical subdivision glyph strings (shared by all delay-based effects)
    static const char* kSubdivisionGlyphs[8];
    // Plain-text names for the same subdivisions, for the control app
    static const char* const kSubdivisionLabels[8];

protected:
    // Tempo-related state
    float baseDelayTime_ = 0.5f;
    float effectiveDelayTime_;  // Cached effective delay time (updated in Update())
    bool tempoMode_ = false;    // false = Time mode (seconds), true = Tempo mode (BPM-based)
    // Note: metronomeEnabled_ is now inherited from Effect base class (global state from Perspective)

    // Metronome sound generators
    AnalogBassDrum metronomeDrum_;
    AnalogSnareDrum metronomeSnare_;
    HiHat<> metronomeHiHat_;
    float clickEnv_ = 0.0f;
    float clickDecay_ = 0.0f;

    float samplesUntilNextBeat_ = 0.0f;
    float metronomeLevel_ = 0.7f;  // Mix level for metronome
    float tempoPulseBrightness_ = 0.0f;

    // Get metronome sample for current audio frame (call once per sample in derived classes)
    // Returns the metronome audio sample to mix with effect output
    float ProcessMetronome();

    // Adds the hidden Ratio and Tempo parameters with the given IDs and links
    // Tempo to the time parameter's display. Call after the time parameter
    // and its mode toggle are added.
    void AddTempoParameters(uint8_t ratioId, uint8_t tempoId, TimeParameter* timeParam);

    // Delay time in seconds: in tempo mode the beat (from Tempo) times the
    // note (subdivision) times Ratio; otherwise Time alone.
    float CalculateDelayTime();

    // In tempo mode: beat x note x ratio, in seconds
    float CalculateDelayTimeFromTempo();

    // The Tempo parameter in BPM
    float GetTempoBpm() const;
    
    // Get subdivision multiplier based on current subdivision parameter
    float GetSubdivisionMultiplier() const;
    
    // Note subdivisions (in sixteenths)
    static constexpr float SUBDIVISION_1_16TH = 0.25f;   // 1 sixteenth
    static constexpr float SUBDIVISION_2_16TH = 0.5f;    // 2 sixteenths (eighth)
    static constexpr float SUBDIVISION_3_16TH = 0.75f;   // 3 sixteenths (dotted eighth)
    static constexpr float SUBDIVISION_4_16TH = 1.0f;    // 4 sixteenths (quarter) - Default
    static constexpr float SUBDIVISION_5_16TH = 1.25f;   // 5 sixteenths
    static constexpr float SUBDIVISION_6_16TH = 1.5f;    // 6 sixteenths (dotted quarter)
    static constexpr float SUBDIVISION_7_16TH = 1.75f;   // 7 sixteenths (double-dotted quarter)
    static constexpr float SUBDIVISION_8_16TH = 2.0f;    // 8 sixteenths (half)
    
    // Subdivision parameter index (must be set by derived classes)
    int subdivisionParamIndex_ = -1;
    int timeParamIndex_ = -1;
    int ratioParamIndex_ = -1;
    int tempoParamIndex_ = -1;
    uint8_t tempoParamId_ = 0;

    static constexpr float TEMPO_PULSE_DECAY_TIME = 0.12f;
};

} // namespace perspective

#endif // PERSPECTIVE_TEMPOEFFECT_H
