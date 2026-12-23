// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "harmonisereffect.h"

#include "../controls.h"
#include "../core/link/log.h"
#include "../parameters/enumparameter.h"
#include "../parameters/valueparameter.h"
#include "instancepool.h"

#include <cmath>

using namespace perspective;

namespace {

constexpr int kMask = HarmoniserEffect::kLineSamples - 1;
static_assert((HarmoniserEffect::kLineSamples & kMask) == 0, "The line's length must be a power of two");

constexpr int kMaxSemitones = 12;
// The intervals, by semitones from an octave down; six characters at most, the
// display's room for a value. TT is the tritone
const char* kIntervals[] = {
    "-Oct", "-Maj7", "-Min7", "-Maj6", "-Min6", "-5th", "-TT", "-4th", "-Maj3", "-Min3", "-Maj2", "-Min2",
    "Unison",
    "+Min2", "+Maj2", "+Min3", "+Maj3", "+4th", "+TT", "+5th", "+Min6", "+Maj6", "+Min7", "+Maj7", "+Oct",
};
constexpr int kIntervalCount = sizeof(kIntervals) / sizeof(kIntervals[0]);
static_assert(kIntervalCount == 2 * kMaxSemitones + 1, "An interval for every semitone");
// A jump is this long, less up to kSpan to fit the waveform: a cycle of the
// lowest note there is a match for, 71 Hz, a little below a low D
constexpr int kWindow = 1440;  // 30 ms
constexpr int kSpan = 672;
constexpr int kFadeSamples = 360;  // 7.5 ms
// Interpolating needs a sample newer than the one read
constexpr int kMinDelay = 3;

// The search compares stretches of this length, every kStride samples, at
// places kStride apart, then at every sample around the best of those
constexpr int kStretch = 640;  // 13 ms
constexpr int kStride = 4;
constexpr int kCoarse = kSpan / kStride + 1;
constexpr int kFine = 2 * (kStride - 1);
// To spread the work, one place every two samples, or every four where the tap
// is slow enough to leave the time (up to 5 semitones up and 7 down)
constexpr int kPlaces = kCoarse + kFine;
constexpr float kSlow = 0.35f;
constexpr int kMargin = 4;
constexpr int kSearchSamples = 2 * kPlaces + kMargin;
constexpr int kSlowSearchSamples = 4 * kPlaces + kMargin;
// At 0 semitones a voice is a plain delay, about as late as the others
constexpr int kUnisonDelay = 720;  // 15 ms
// If nothing matches, as in silence
constexpr int kDefaultDistance = kWindow - kSpan / 2;

// An octave up jumps soonest: it must have faded and searched before the next
static_assert(kWindow - kSpan - (kStride - 1) >= kFadeSamples + kSearchSamples, "No time to search between jumps");
// The oldest sample read: as the search ends, an octave up, or slower
static_assert(kMinDelay + kFadeSamples + 2 * kSearchSamples + kWindow + kStretch + 8 < HarmoniserEffect::kLineSamples,
              "The line is too short for the search");
static_assert(kMinDelay + kFadeSamples / 2 + kSlowSearchSamples * 3 / 2 + kWindow + kStretch + 8 < HarmoniserEffect::kLineSamples,
              "The line is too short for the slower search");

struct Line {
    float samples[2 * HarmoniserEffect::kLineSamples];  // Each sample twice
};
constexpr size_t kInstances = 8;
Line DSY_SDRAM_BSS g_storage[kInstances];
InstancePool<Line, kInstances> g_pool(g_storage);

EnumParameter* Interval(const char* name, int semitones, int knob) {
    auto* p = new EnumParameter(name, kIntervals, kIntervalCount, semitones + kMaxSemitones);
    p->BindPotentiometer(knob, PotCurve::LIN);
    p->SetWrap(false);  // Not from an octave up to an octave down
    return p;
}

ValueParameter* Percent(const char* name, float def, int knob) {
    auto* p = new ValueParameter(name, 0.0f, 1.0f, def);
    p->BindPotentiometer(knob, PotCurve::LIN);
    p->SetDisplayType(DisplayType::SCALED);
    p->SetScaleFactor(100.0f);
    return p;
}

} // namespace

HarmoniserEffect::HarmoniserEffect()
    : Effect("harmoniser", "Harmoniser") {
    SetSchemaVersion(2);  // 2: the voices are options, not semitones (1 only in v1.10.0)
}

HarmoniserEffect::~HarmoniserEffect() {
    if (line_) g_pool.Release(reinterpret_cast<Line*>(line_));
}

void HarmoniserEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;

    // Zeroed by Claim()
    if (Line* line = g_pool.Claim()) {
        line_ = line->samples;
        retained_.Add(line, sizeof(Line));
    } else {
        logging::Error("Harmoniser: all %u are in use; this one passes audio through",
                       static_cast<unsigned>(kInstances));
    }

    auto* mixParam = Percent("K1 Mix", 0.5f, MACRO_KNOB_MIX_IDX);
    mixParam->SetMacroRole(MacroRole::MIX);
    AddParameter(0, mixParam);

    AddParameter(1, Interval("K2 Voice 1", 4, KNOB_2_IDX));
    AddParameter(2, Percent("K3 Level 1", 1.0f, KNOB_3_IDX));

    AddParameter(3, Interval("K4 Voice 2", -3, KNOB_4_IDX));
    AddParameter(4, Percent("K5 Level 2", 0.0f, KNOB_5_IDX));

    // Voice 1 to the left and voice 2 to the right; in mono it does nothing
    AddParameter(5, Percent("K6 Spread", 0.0f, KNOB_6_IDX));

    Update();
}

void HarmoniserEffect::SetSemitones(Voice& voice, int semitones) {
    if (semitones == voice.semitones) return;
    voice.semitones = semitones;
    voice.step = -1;  // A search under way was for the old interval

    // A tap whose delay changes by d each sample reads at 1 - d times the speed
    voice.slide = 1.0f - std::exp2f(semitones / 12.0f);
    const float speed = std::fabs(voice.slide);
    const int fading = static_cast<int>(std::ceil(speed * kFadeSamples));
    voice.every = speed < kSlow ? 4 : 2;
    const int searching = static_cast<int>(std::ceil(speed * (voice.every * kPlaces + kMargin))) + 1;
    if (semitones > 0) {
        // It still slides towards the newest sample as it fades out
        voice.limit = kMinDelay + fading;
        voice.searchFrom = voice.limit + searching;
    } else {
        // The places it could jump to must have been played when it looks
        voice.searchFrom = kMinDelay + kWindow + kStride;
        voice.limit = voice.searchFrom + searching;
    }
    // A new voice starts just before its search, its busiest time, so that the
    // timing at startup (EffectBuilder::MeasureCost()) includes one
    if (voice.tap.whole == 0) voice.tap = {semitones > 0 ? voice.searchFrom + 1 : voice.searchFrom - 1, 0.0f};
}

void HarmoniserEffect::Update() {
    SetSemitones(voices_[0], static_cast<int>(std::lround(parameters_[kParamVoice1]->GetValue())) - kMaxSemitones);
    SetSemitones(voices_[1], static_cast<int>(std::lround(parameters_[kParamVoice2]->GetValue())) - kMaxSemitones);
}

inline void HarmoniserEffect::Write(float x) {
    line_[write_] = x;
    line_[write_ + kLineSamples] = x;
}

// Four-point, third-order Hermite interpolation; exact on a sample
inline float HarmoniserEffect::Read(const Tap& tap) const {
    const float* at = line_ + ((write_ - tap.whole - 2) & kMask);
    const float older = at[0];
    const float y1 = at[1];
    const float y0 = at[2];
    const float newer = at[3];
    const float t = tap.part;
    const float c1 = 0.5f * (y1 - newer);
    const float c2 = newer - 2.5f * y0 + 2.0f * y1 - 0.5f * older;
    const float c3 = 0.5f * (older - newer) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + y0;
}

// Of the stretch that ends just before a place on the line
float HarmoniserEffect::Energy(int end) const {
    const float* x = line_ + ((end - kStretch) & kMask);
    float sum = 0.0f;
    for (int i = 0; i < kStretch; i += kStride) sum += x[i] * x[i];
    return sum;
}

// Whether a jump of this distance lands on a better match than the best so far
void HarmoniserEffect::Compare(Voice& voice, int distance, float energy) const {
    // Older on the line to go up, newer to go down
    const int to = voice.slide < 0.0f ? voice.from - distance : voice.from + distance;
    const float* a = line_ + ((voice.from - kStretch) & kMask);
    const float* b = line_ + ((to - kStretch) & kMask);
    float sum = 0.0f;
    for (int i = 0; i < kStretch; i += kStride) sum += a[i] * b[i];
    if (sum <= 0.0f || energy < 1e-9f) return;
    const float score = sum * sum / energy;
    if (score > voice.score) {
        voice.score = score;
        voice.distance = distance;
    }
}

void HarmoniserEffect::StartSearch(Voice& voice) const {
    voice.step = 0;
    voice.from = write_ - voice.tap.whole;
    voice.distance = kDefaultDistance;
    voice.score = 0.0f;
}

void HarmoniserEffect::SearchStep(Voice& voice) const {
    const int step = voice.step++;
    if (step % voice.every != 0) return;
    const int place = step / voice.every;
    const int way = voice.slide < 0.0f ? -1 : 1;
    if (place < kCoarse) {
        const int distance = kWindow - place * kStride;
        const int end = voice.from + way * distance;
        if (place == 0) {
            voice.energy = Energy(end);
        } else {
            // The stretch has moved by one stride since the last place
            const int last = end + way * kStride;
            const float gone = line_[(way < 0 ? last - kStretch : last - kStride) & kMask];
            const float come = line_[(way < 0 ? end - kStride : end - kStretch) & kMask];
            voice.energy += come * come - gone * gone;
        }
        Compare(voice, distance, voice.energy);
        if (place == kCoarse - 1) voice.coarse = voice.distance;
    } else if (place < kCoarse + kFine) {
        const int n = place - kCoarse;  // -3, -2, -1, 1, 2, 3 around the best
        const int distance = voice.coarse + (n < kStride - 1 ? n - (kStride - 1) : n - (kStride - 2));
        // Only within the window: the other places may not have been played yet
        if (distance <= kWindow) Compare(voice, distance, Energy(voice.from + way * distance));
    }
}

// Never past the newest sample, which a tap could reach only as it fades out
// after its interval was changed from down to up
inline void HarmoniserEffect::Move(Tap& tap, float by) {
    tap.Slide(by);
    if (tap.whole < kMinDelay) tap = {kMinDelay, 0.0f};
}

// The voice's output at a level. At 0 it rests, and costs nothing
inline float HarmoniserEffect::Play(Voice& voice, float level) {
    if (level == 0.0f) {
        voice.step = -1;
        return 0.0f;
    }
    return ProcessVoice(voice) * level;
}

inline float HarmoniserEffect::ProcessVoice(Voice& voice) {
    const bool up = voice.slide < 0.0f;
    if (voice.slide == 0.0f) {
        if (voice.fade == 0 && (voice.tap.whole != kUnisonDelay || voice.tap.part != 0.0f)) {
            voice.next = {kUnisonDelay, 0.0f};
            voice.fade = kFadeSamples;
        }
    } else if (voice.fade == 0) {
        const int at = voice.tap.whole;
        if (up ? at <= voice.limit : at >= voice.limit) {
            // Without a finished search after a change of interval
            const int distance = voice.step >= voice.every * kPlaces ? voice.distance : kDefaultDistance;
            voice.next = {up ? at + distance : at - distance, voice.tap.part};
            voice.fade = kFadeSamples;
            voice.step = -1;
        } else if (voice.step >= 0) {
            SearchStep(voice);
        } else if (up ? at <= voice.searchFrom : at >= voice.searchFrom) {
            StartSearch(voice);
        }
    }

    float out = Read(voice.tap);
    Move(voice.tap, voice.slide);
    if (voice.fade > 0) {
        // Gains that sum to 1, smooth at both ends
        const float x = 1.0f - static_cast<float>(voice.fade) * (1.0f / kFadeSamples);
        const float gain = x * x * (3.0f - 2.0f * x);
        out += (Read(voice.next) - out) * gain;
        Move(voice.next, voice.slide);
        if (--voice.fade == 0) voice.tap = voice.next;
    }
    return out;
}

void HarmoniserEffect::Process(const float* in, float* out, size_t size) {
    if (!enabled_ || !line_) {
        for (size_t i = 0; i < size; ++i) out[i] = in[i];
        return;
    }

    const float mix = parameters_[kParamMix]->GetValue();
    const float dry = wetOnly_ ? 0.0f : 1.0f - mix;
    const float level1 = parameters_[kParamLevel1]->GetValue() * mix;
    const float level2 = parameters_[kParamLevel2]->GetValue() * mix;
    for (size_t i = 0; i < size; ++i) {
        const float x = in[i];
        Write(x);
        out[i] = x * dry + Play(voices_[0], level1) + Play(voices_[1], level2);
        write_ = (write_ + 1) & kMask;
    }
}

void HarmoniserEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!enabled_ || !line_) {
        for (size_t i = 0; i < size; ++i) { outL[i] = inL[i]; outR[i] = inR[i]; }
        return;
    }

    const float mix = parameters_[kParamMix]->GetValue();
    const float dry = wetOnly_ ? 0.0f : 1.0f - mix;
    const float level1 = parameters_[kParamLevel1]->GetValue() * mix;
    const float level2 = parameters_[kParamLevel2]->GetValue() * mix;
    const float away = 1.0f - parameters_[kParamSpread]->GetValue();
    for (size_t i = 0; i < size; ++i) {
        const float l = inL[i];
        const float r = inR[i];
        Write(0.5f * (l + r));
        const float voice1 = Play(voices_[0], level1);
        const float voice2 = Play(voices_[1], level2);
        outL[i] = l * dry + voice1 + voice2 * away;
        outR[i] = r * dry + voice1 * away + voice2;
        write_ = (write_ + 1) & kMask;
    }
}
