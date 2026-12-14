// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "twelvestringeffect.h"
#include "../controls.h"
#include "../core/link/log.h"
#include "../parameters/valueparameter.h"
#include "instancepool.h"

#include <cmath>
#include <algorithm>

using namespace perspective;

// PitchShifter contains DelayLine<float,16384>[2] = 128 KB, so it lives in
// external RAM. Each 12-string has its own, claimed at Init() and kept, so
// selecting one sets nothing up. Before, one shared PitchShifter was zeroed
// and initialised on every selection: 1.3 ms of dry audio.
static constexpr size_t kPitchShifterInstances = 4;
static daisysp::PitchShifter DSY_SDRAM_BSS g_pitchShifterStorage[kPitchShifterInstances];
static InstancePool<daisysp::PitchShifter, kPitchShifterInstances> g_pitchShifterPool(g_pitchShifterStorage);

TwelveStringEffect::TwelveStringEffect()
    : Effect("twelve_string", "12 String")
    , pitchShifter_(nullptr)
    , writeIndex_(0)
    , lfoPhaseL_(0.0f)
    , lfoPhaseR_(0.25f)
    , octaveMix_(0.35f)
    , detuneDepth_(0.6f)
    , detuneRate_(0.4f)
    , chorusMix_(0.6f)
    , outputLevel_(1.0f)
{
}

// The chorus buffers (32 KB) are in external RAM too: as members they were
// on the heap, which is nearly full (docs/design/audio-and-effects.md)
struct TwelveStringChorusLines {
    float left[TwelveStringEffect::kChorusBufferSize];
    float right[TwelveStringEffect::kChorusBufferSize];
};
static TwelveStringChorusLines DSY_SDRAM_BSS g_chorusStorage[kPitchShifterInstances];
static InstancePool<TwelveStringChorusLines, kPitchShifterInstances> g_chorusPool(g_chorusStorage);

namespace {

// A PitchShifter's two delay lines, its first members (dependencies/DaisySP/
// Source/Effects/pitchshifter.h: ShiftDelay d_[2], then the LFO and gains).
// They are private, so the layout is assumed from the header and its size
// checked; the rest of the shifter is left as it is.
constexpr size_t kShiftDelaySize = 16384;
using ShiftDelay = daisysp::DelayLine<float, kShiftDelaySize>;
static_assert(sizeof(daisysp::PitchShifter) > 2 * sizeof(ShiftDelay)
                  && sizeof(daisysp::PitchShifter) < 2 * sizeof(ShiftDelay) + 256,
              "PitchShifter layout changed: update AddPitchShifterLines()");

void AddPitchShifterLines(RetainedAudio& retained, daisysp::PitchShifter& shifter) {
    ShiftDelay* lines = reinterpret_cast<ShiftDelay*>(&shifter);
    AddDelayLine(retained, lines[0]);
    AddDelayLine(retained, lines[1]);
}

} // namespace

TwelveStringEffect::~TwelveStringEffect() {
    if (pitchShifter_) g_pitchShifterPool.Release(pitchShifter_);
    if (chorusBufferL_) g_chorusPool.Release(reinterpret_cast<TwelveStringChorusLines*>(chorusBufferL_));
}

void TwelveStringEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    // Zeroed by Claim(): external RAM is not cleared at startup, and
    // PitchShifter::Init() leaves members (slewed_mod_, mod_coeff_, ...) unset,
    // which as garbage could make the first output NaN and poison the chorus
    // buffers
    pitchShifter_ = g_pitchShifterPool.Claim();
    if (pitchShifter_) {
        pitchShifter_->Init(sampleRate);
        pitchShifter_->SetDelSize(4800); // ~100ms at 48kHz, down from default 341ms
        pitchShifter_->SetTransposition(12.0f);
        pitchShifter_->SetFun(0.0f);
        AddPitchShifterLines(retained_, *pitchShifter_);
    } else {
        logging::Error("12 String: all %u pitch shifters are in use; this one passes audio through",
                       static_cast<unsigned>(kPitchShifterInstances));
    }

    // Zeroed by Claim()
    if (TwelveStringChorusLines* lines = g_chorusPool.Claim()) {
        chorusBufferL_ = lines->left;
        chorusBufferR_ = lines->right;
        retained_.Add(lines, sizeof(TwelveStringChorusLines));
    } else {
        logging::Error("12 String: all %u chorus buffers are in use; this one passes audio through",
                       static_cast<unsigned>(kPitchShifterInstances));
    }

    // K1: Octave mix — how much of the +12 layer to blend in
    auto* octaveParam = new ValueParameter("K1 Octave", 0.0f, 1.0f, 0.35f);
    octaveParam->BindPotentiometer(MACRO_KNOB_MIX_IDX, PotCurve::LIN);
    octaveParam->SetDisplayType(DisplayType::SCALED);
    octaveParam->SetScaleFactor(100.0f);
    octaveParam->SetMacroRole(MacroRole::MIX);
    AddParameter(0, octaveParam);

    // K2: Detune depth — chorus sweep width (gives the paired-string shimmer)
    auto* detuneDepthParam = new ValueParameter("K2 Detune", 0.0f, 1.0f, 0.6f);
    detuneDepthParam->BindPotentiometer(MACRO_KNOB_DEPTH_IDX, PotCurve::LIN);
    detuneDepthParam->SetDisplayType(DisplayType::SCALED);
    detuneDepthParam->SetScaleFactor(100.0f);
    detuneDepthParam->SetMacroRole(MacroRole::DEPTH);
    AddParameter(1, detuneDepthParam);

    // K3: Detune rate — chorus LFO rate in Hz
    auto* detuneRateParam = new ValueParameter("K3 Rate", 0.05f, 2.0f, 0.4f);
    detuneRateParam->BindPotentiometer(MACRO_KNOB_RATE_IDX, PotCurve::LOG);
    detuneRateParam->SetMacroRole(MacroRole::RATE);
    AddParameter(2, detuneRateParam);

    // K4: Chorus mix — wet level of the detuned layer
    auto* chorusMixParam = new ValueParameter("Chorus Mix", 0.0f, 1.0f, 0.6f);
    chorusMixParam->SetDisplayType(DisplayType::SCALED);
    chorusMixParam->SetScaleFactor(100.0f);
    chorusMixParam->SetMacroRole(MacroRole::MIX, /*isPrimary=*/false);
    AddParameter(3, chorusMixParam);

    // K5: Output level trim
    auto* levelParam = new ValueParameter("Level", 0.0f, 1.0f, 0.85f);
    levelParam->SetDisplayType(DisplayType::SCALED);
    levelParam->SetScaleFactor(100.0f);
    AddParameter(4, levelParam);

    Update();
}

float TwelveStringEffect::ReadDelayInterp(const float* buf, float readPos) const {
    while (readPos < 0.0f)                          readPos += kChorusBufferSize;
    while (readPos >= (float)kChorusBufferSize)     readPos -= kChorusBufferSize;

    int   x1   = static_cast<int>(readPos);
    float frac = readPos - static_cast<float>(x1);
    int   x0   = (x1 - 1 + kChorusBufferSize) % kChorusBufferSize;
    int   x2   = (x1 + 1) % kChorusBufferSize;
    int   x3   = (x1 + 2) % kChorusBufferSize;
    return CubicInterp(buf[x0], buf[x1], buf[x2], buf[x3], frac);
}

void TwelveStringEffect::Update() {
    if (parameters_.size() < 5) return;

    octaveMix_   = parameters_[kParamOctaveMix]->GetValue();
    detuneDepth_ = parameters_[kParamDetuneDepth]->GetValue();
    detuneRate_  = parameters_[kParamDetuneRate]->GetValue();
    chorusMix_   = parameters_[kParamChorusMix]->GetValue();
    outputLevel_ = parameters_[kParamOutputLevel]->GetValue();
}

// Mono Process — falls through to stereo with duplicated channel
void TwelveStringEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_) {
        for (size_t i = 0; i < size; ++i) out[i] = in[i];
        return;
    }
    ProcessStereo(in, in, out, out, size);
}

void TwelveStringEffect::ProcessStereo(const float* inL, const float* inR,
                                       float* outL, float* outR, size_t size) {
    if (!enabled_ || !pitchShifter_ || !chorusBufferL_) {
        for (size_t i = 0; i < size; ++i) {
            outL[i] = inL[i];
            outR[i] = inR[i];
        }
        return;
    }

    const float phaseInc     = detuneRate_ / sampleRate_;
    const float baseDelayS   = kBaseDelayMs  * 0.001f * sampleRate_;
    const float maxSweepS    = kMaxSweepMs   * 0.001f * sampleRate_;

    for (size_t i = 0; i < size; ++i) {
        float dryL = inL[i];
        float dryR = inR[i];

        // --- Octave layer (+12 semitones) — mono shift, stereo spread via chorus ---
        float monoIn = (dryL + dryR) * 0.5f;
        float shifted = pitchShifter_->Process(monoIn);

        // Mix: dry + octave layer
        float mixedL = dryL + shifted * octaveMix_;
        float mixedR = dryR + shifted * octaveMix_;

        // --- Chorus detuning (simulates the slight pitch/time offset between paired strings) ---
        chorusBufferL_[writeIndex_] = mixedL;
        chorusBufferR_[writeIndex_] = mixedR;

        float lfoL = std::sinf(2.0f * kPi * lfoPhaseL_);
        float lfoR = std::sinf(2.0f * kPi * lfoPhaseR_);

        // Sweep around base delay
        float delaySamplesL = baseDelayS + detuneDepth_ * maxSweepS * lfoL;
        float delaySamplesR = baseDelayS + detuneDepth_ * maxSweepS * lfoR;

        float readPosL = static_cast<float>(writeIndex_) - delaySamplesL;
        float readPosR = static_cast<float>(writeIndex_) - delaySamplesR;

        float wetL = ReadDelayInterp(chorusBufferL_, readPosL);
        float wetR = ReadDelayInterp(chorusBufferR_, readPosR);

        // Blend: (1 - chorusMix) * straight mix + chorusMix * detuned version
        float finalL = mixedL * (1.0f - chorusMix_) + wetL * chorusMix_;
        float finalR = mixedR * (1.0f - chorusMix_) + wetR * chorusMix_;

        outL[i] = finalL * outputLevel_;
        outR[i] = finalR * outputLevel_;

        writeIndex_ = (writeIndex_ + 1) % kChorusBufferSize;
        lfoPhaseL_  = WrapPhase(lfoPhaseL_ + phaseInc);
        lfoPhaseR_  = WrapPhase(lfoPhaseR_ + phaseInc);
    }
}
