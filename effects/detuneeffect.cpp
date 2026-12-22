// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "detuneeffect.h"

#include "../controls.h"
#include "../core/link/log.h"
#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"
#include "instancepool.h"

#include <algorithm>
#include <cmath>

using namespace perspective;

namespace {

constexpr int kMask = DetuneEffect::kLineSamples - 1;
static_assert((DetuneEffect::kLineSamples & kMask) == 0, "The line's length must be a power of two");

constexpr float kMaxDelayMs = 50.0f;
// The window is twice the delay set, so that it is centred on it, within these
constexpr float kMinWindowMs = 10.0f;
constexpr float kMaxWindowMs = 30.0f;
constexpr int kFadeSamples = 720;  // 15 ms
// Interpolating needs a sample newer than the one read
constexpr int kMinDelay = 2;
// A tap keeps sliding as it fades out: at 50 cents by 21 samples
constexpr int kFadeRoom = 24;

// Each has its own lines (32 KB) in external RAM, claimed at Init() and kept
struct Lines {
    float left[DetuneEffect::kLineSamples];
    float right[DetuneEffect::kLineSamples];
};
constexpr size_t kInstances = 8;
Lines DSY_SDRAM_BSS g_storage[kInstances];
InstancePool<Lines, kInstances> g_pool(g_storage);

// In full in the control app; the pedal's display has room for less
const char* const kSidesLabels[] = {"Opposite", "Same"};

} // namespace

DetuneEffect::DetuneEffect()
    : Effect("detune", "Detune") {
}

DetuneEffect::~DetuneEffect() {
    if (channels_[0].line) g_pool.Release(reinterpret_cast<Lines*>(channels_[0].line));
}

void DetuneEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    // Zeroed by Claim()
    if (Lines* lines = g_pool.Claim()) {
        channels_[0].line = lines->left;
        channels_[1].line = lines->right;
        retained_.Add(lines, sizeof(Lines));
    } else {
        logging::Error("Detune: all %u are in use; this one passes audio through",
                       static_cast<unsigned>(kInstances));
    }

    auto* mixParam = new ValueParameter("K1 Mix", 0.0f, 1.0f, 0.5f);
    mixParam->BindPotentiometer(MACRO_KNOB_MIX_IDX, PotCurve::LIN);
    mixParam->SetMacroRole(MacroRole::MIX);
    AddParameter(0, mixParam);

    auto* centsParam = new ValueParameter("K2 Cents", -50.0f, 50.0f, 9.0f);
    centsParam->BindPotentiometer(KNOB_2_IDX, PotCurve::LIN);
    centsParam->SetStepSize(0.5f);
    AddParameter(1, centsParam);

    auto* delayParam = new ValueParameter("K3 Delay ms", 0.0f, kMaxDelayMs, 10.0f);
    delayParam->BindPotentiometer(KNOB_3_IDX, PotCurve::LIN);
    delayParam->SetStepSize(0.5f);
    AddParameter(2, delayParam);

    auto* sidesParam = new EnumParameter("Sides", {"Opp", "Same"}, 0);
    sidesParam->SetOptionLabels(kSidesLabels);
    AddParameter(3, sidesParam);

    Update();
    // The right starts a quarter of the window off, so that the two sides'
    // jumps do not fall together
    channels_[0].tap.whole = centre_;
    channels_[1].tap.whole = centre_ - (farthest_ - nearest_) / 4;
}

void DetuneEffect::Update() {
    const float cents = parameters_[kParamCents]->GetValue();
    const float delayMs = parameters_[kParamDelayMs]->GetValue();
    opposite_ = static_cast<EnumParameter*>(parameters_[kParamSides])->GetSelectedIndex() == 0;

    if (cents != cents_ || delayMs != delayMs_) {
        cents_ = cents;
        delayMs_ = delayMs;
        const float samplesPerMs = sampleRate_ * 0.001f;
        centre_ = std::max(kMinDelay, static_cast<int>(delayMs * samplesPerMs + 0.5f));
        if (cents == 0.0f) {
            nearest_ = farthest_ = centre_;
        } else {
            const int window = static_cast<int>(std::clamp(2.0f * delayMs, kMinWindowMs, kMaxWindowMs) * samplesPerMs);
            nearest_ = std::max(centre_ - window / 2, kMinDelay + kFadeRoom);
            farthest_ = nearest_ + window;
        }
    }

    // A tap whose delay changes by d each sample reads at 1 - d times the speed
    channels_[0].slide = 1.0f - std::exp2f(cents_ / 1200.0f);
    channels_[1].slide = opposite_ ? 1.0f - std::exp2f(-cents_ / 1200.0f) : channels_[0].slide;
}

// Four-point, third-order Hermite interpolation; exact on a sample
inline float DetuneEffect::Read(const float* line, const Tap& tap) const {
    const int at = write_ - tap.whole;
    const float newer = line[(at + 1) & kMask];
    const float y0 = line[at & kMask];
    const float y1 = line[(at - 1) & kMask];
    const float older = line[(at - 2) & kMask];
    const float t = tap.part;
    const float c1 = 0.5f * (y1 - newer);
    const float c2 = newer - 2.5f * y0 + 2.0f * y1 - 0.5f * older;
    const float c3 = 0.5f * (older - newer) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + y0;
}

inline void DetuneEffect::StartJump(Channel& channel, const Tap& to) const {
    channel.next = to;
    channel.fade = kFadeSamples;
}

inline float DetuneEffect::ProcessSample(Channel& channel, float in) {
    channel.line[write_] = in;

    if (channel.fade == 0) {
        const Tap& tap = channel.tap;
        if (tap.whole < nearest_ || tap.whole > farthest_ || (channel.slide == 0.0f && tap.part != 0.0f)) {
            // To the end of the window it slides in from
            StartJump(channel, {channel.slide < 0.0f ? farthest_ : nearest_, 0.0f});
        }
    }

    float out = Read(channel.line, channel.tap);
    channel.tap.Slide(channel.slide);
    if (channel.fade > 0) {
        // Gains that sum to 1, smooth at both ends
        const float x = 1.0f - static_cast<float>(channel.fade) * (1.0f / kFadeSamples);
        const float gain = x * x * (3.0f - 2.0f * x);
        out += (Read(channel.line, channel.next) - out) * gain;
        channel.next.Slide(channel.slide);
        if (--channel.fade == 0) channel.tap = channel.next;
    }
    return out;
}

void DetuneEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_ || !channels_[0].line) {
        for (size_t i = 0; i < size; ++i) out[i] = in[i];
        return;
    }

    const float mix = parameters_[kParamMix]->GetValue();
    const float dry = wetOnly_ ? 0.0f : 1.0f - mix;
    for (size_t i = 0; i < size; ++i) {
        const float x = in[i];
        out[i] = x * dry + ProcessSample(channels_[0], x) * mix;
        write_ = (write_ + 1) & kMask;
    }
}

void DetuneEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || !channels_[0].line) {
        for (size_t i = 0; i < size; ++i) { outL[i] = inL[i]; outR[i] = inR[i]; }
        return;
    }

    Channel& left = channels_[0];
    Channel& right = channels_[1];
    // With both sides the same, the right goes to where the left reads; from
    // there they slide and jump together
    if (!opposite_ && left.fade == 0 && right.fade == 0 && !(left.tap == right.tap)) StartJump(right, left.tap);

    const float mix = parameters_[kParamMix]->GetValue();
    const float dry = wetOnly_ ? 0.0f : 1.0f - mix;
    for (size_t i = 0; i < size; ++i) {
        const float l = inL[i];
        const float r = inR[i];
        outL[i] = l * dry + ProcessSample(left, l) * mix;
        outR[i] = r * dry + ProcessSample(right, r) * mix;
        write_ = (write_ + 1) & kMask;
    }
}
