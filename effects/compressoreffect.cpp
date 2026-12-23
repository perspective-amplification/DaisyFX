// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "compressoreffect.h"

#include "../controls.h"
#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"

#include <algorithm>
#include <cmath>

using namespace perspective;

namespace {

static constexpr float kMinLevel = 1e-6f; // -120 dBFS floor

static inline float Clamp01(float x) {
    return std::max(0.0f, std::min(x, 1.0f));
}

} // namespace

// ---------------------------------------------------------------------------
// Static helpers
// ---------------------------------------------------------------------------

float CompressorEffect::AttackCoeff(float attack_ms, float sampleRate) {
    return std::expf(-1.0f / (attack_ms * 0.001f * sampleRate));
}

float CompressorEffect::ReleaseCoeff(float release_ms, float sampleRate) {
    return std::expf(-1.0f / (release_ms * 0.001f * sampleRate));
}

float CompressorEffect::Follow(float envelope, float level) const {
    const float coeff = level > envelope ? attack_coeff_ : release_coeff_;
    return coeff * envelope + (1.0f - coeff) * level;
}

// Returns linear gain multiplier (makeup already NOT included — applied separately).
float CompressorEffect::ComputeGain(float level_lin) const {
    if (level_lin < kMinLevel) {
        return 1.0f;
    }

    const float level_db = 20.0f * std::log10f(level_lin);

    if (level_db <= threshold_db_) {
        return 1.0f;
    }

    // Gain reduction in dB: GR = (threshold - level) * (1 - 1/ratio)
    const float gain_reduction_db = (threshold_db_ - level_db) * (1.0f - 1.0f / ratio_);
    return std::powf(10.0f, gain_reduction_db / 20.0f);
}

// ---------------------------------------------------------------------------
// Constructor / destructor
// ---------------------------------------------------------------------------

CompressorEffect::CompressorEffect()
    : Effect("compressor", "Compressor")
    , threshold_db_(-20.0f)
    , ratio_(4.0f)
    , attack_coeff_(0.0f)
    , release_coeff_(0.0f)
    , makeup_lin_(1.0f)
    , mix_(1.0f)
    , followGuitar_(false)
    , envelope_(0.0f)
    , envelopeL_(0.0f)
    , envelopeR_(0.0f) {
}

CompressorEffect::~CompressorEffect() {
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------

void CompressorEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    // Threshold — sets the level above which compression starts (-60 to 0 dB)
    AddParameter(0, new ValueParameter("Threshold", -60.0f, 0.0f, -20.0f));

    // Ratio — compression ratio (1:1 = bypass, 20:1 ≈ limiting)
    AddParameter(1, new ValueParameter("Ratio", 1.0f, 20.0f, 4.0f));

    // Attack — time for the compressor to engage (0.1 ms – 200 ms)
    AddParameter(2, new ValueParameter("Attack", 0.1f, 200.0f, 10.0f));

    // Release — time for the compressor to disengage (10 ms – 2000 ms)
    AddParameter(3, new ValueParameter("Release", 10.0f, 2000.0f, 100.0f));

    // K5: Makeup Gain — post-compression gain (0 – 30 dB)
    AddParameter(4, new ValueParameter("Makeup", 0.0f, 30.0f, 6.0f));

    // Mix — wet/dry blend (0 = dry, 1 = full compression)
    auto* mixParam = new ValueParameter("K1 Mix", 0.0f, 1.0f, 1.0f);
    mixParam->BindPotentiometer(MACRO_KNOB_MIX_IDX, PotCurve::LIN);
    mixParam->SetMacroRole(MacroRole::MIX);
    AddParameter(5, mixParam);

    // Follow: what sets the gain. Guitar is the pedal's clean input (the key,
    // as the noise gate's), so an echo or a reverb can duck under the playing
    AddParameter(6, new EnumParameter("Follow", {"Self", "Guitar"}, 0));

    Update();
}

// ---------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------

void CompressorEffect::Update() {
    threshold_db_  = parameters_[kParamThreshold]->GetValue();
    ratio_         = std::max(1.0f, parameters_[kParamRatio]->GetValue());
    const float attack_ms  = parameters_[kParamAttack]->GetValue();
    const float release_ms = parameters_[kParamRelease]->GetValue();
    attack_coeff_  = AttackCoeff(attack_ms, sampleRate_);
    release_coeff_ = ReleaseCoeff(release_ms, sampleRate_);
    const float makeup_db  = parameters_[kParamMakeup]->GetValue();
    makeup_lin_    = std::powf(10.0f, makeup_db / 20.0f);
    mix_           = Clamp01(parameters_[kParamMix]->GetValue());
    followGuitar_  = static_cast<EnumParameter*>(parameters_[kParamFollow])->GetSelectedIndex() == 1;
}

// ---------------------------------------------------------------------------
// Process (mono)
// ---------------------------------------------------------------------------

void CompressorEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_) {
        for (size_t i = 0; i < size; ++i) out[i] = in[i];
        return;
    }

    const float* key = (followGuitar_ && keyInput_ && keySize_ == size) ? keyInput_ : in;

    for (size_t i = 0; i < size; ++i) {
        envelope_ = Follow(envelope_, std::fabsf(key[i]));
        const float gain = ComputeGain(envelope_) * makeup_lin_;
        const float wet  = in[i] * gain;
        out[i] = wet * mix_ + in[i] * (1.0f - mix_);
    }
}

// ---------------------------------------------------------------------------
// ProcessStereo — stereo-linked: gain reduction from the louder channel
// ---------------------------------------------------------------------------

void CompressorEffect::ProcessStereo(const float* inL, const float* inR,
                                     float* outL, float* outR, size_t size) {
    if (!enabled_) {
        for (size_t i = 0; i < size; ++i) { outL[i] = inL[i]; outR[i] = inR[i]; }
        return;
    }

    const bool useKey = followGuitar_ && keyInput_ && keySize_ == size;
    const float* keyL = useKey ? keyInput_ : inL;
    const float* keyR = useKey ? keyInput_ : inR;

    for (size_t i = 0; i < size; ++i) {
        // Track each channel independently
        envelopeL_ = Follow(envelopeL_, std::fabsf(keyL[i]));
        envelopeR_ = Follow(envelopeR_, std::fabsf(keyR[i]));

        // Stereo-linked: use the louder of the two for gain computation
        const float linkedLevel = std::max(envelopeL_, envelopeR_);
        const float gain = ComputeGain(linkedLevel) * makeup_lin_;

        outL[i] = (inL[i] * gain) * mix_ + inL[i] * (1.0f - mix_);
        outR[i] = (inR[i] * gain) * mix_ + inR[i] * (1.0f - mix_);
    }
}
