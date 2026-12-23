// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_HARMONISEREFFECT_H
#define PERSPECTIVE_HARMONISEREFFECT_H

#include "effect.h"
#include "retainedaudio.h"

namespace perspective {

// Two voices, each a fixed number of semitones from the guitar. Both read one
// delay line, fed by the left and right together. A voice's tap slides along
// the line, towards the newest sample to go up or away from it to go down, and
// jumps back when it reaches the end of its window: at a third, 5 to 16 times
// a second. A jump to just anywhere would put the voice out of step with
// itself that often, and be heard as a warble, so in the 8 to 15 ms before
// each jump the voice looks for the place whose waveform best matches the one it
// is leaving, and fades from one to the other. That suits single notes; a
// chord has no such place in general, and sounds rougher.
class HarmoniserEffect : public Effect {
public:
    // Line length in samples, a power of two; the lines are in external RAM.
    // Each sample is kept twice, a length apart, so that any stretch of the line
    // can be read straight through, without wrapping at its end
    static constexpr int kLineSamples = 4096;

    HarmoniserEffect();
    ~HarmoniserEffect() override;

    void Init(float sampleRate) override;
    void Process(const float* in, float* out, size_t size) override;
    void ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) override;
    void Update() override;
    // Retained audio (retainedaudio.h), cleared once the effect is left
    void MarkAudioStale() override { retained_.MarkStale(); }
    size_t StaleAudioBytes() const override { return retained_.StaleBytes(); }
    size_t ClearStaleAudio(size_t budget) override { return retained_.Clear(budget); }

private:
    enum ParamIndex {
        kParamMix = 0,
        kParamVoice1,
        kParamLevel1,
        kParamVoice2,
        kParamLevel2,
        kParamSpread
    };

    // A delay in samples, with the fraction apart so that it does not lose
    // precision to the whole
    struct Tap {
        int whole = 0;
        float part = 0.0f;  // 0 to under 1

        void Slide(float by) {  // By at most a sample either way
            part += by;
            if (part >= 1.0f) {
                part -= 1.0f;
                whole++;
            } else if (part < 0.0f) {
                part += 1.0f;
                whole--;
                if (part >= 1.0f) {  // A tiny negative rounds up to 1
                    part = 0.0f;
                    whole++;
                }
            }
        }
    };

    struct Voice {
        int semitones = 1000;  // Not a setting, so that the first Update() sets it up
        float slide = 0.0f;    // Samples of delay a sample: under 0 goes up
        int limit = 0;         // The delay at which it jumps
        int searchFrom = 0;    // The delay at which it starts looking for where to
        Tap tap;               // Where it reads, and fades from while it jumps
        Tap next;              // Where it is jumping to
        int fade = 0;          // Samples of the jump left; 0 when not jumping

        // The search: how far to jump, for the best match so far
        int every = 2;         // Samples between the places compared
        int step = -1;         // Samples since it started; -1 when not searching
        int from = 0;          // The place on the line it was at then
        int distance = 0;      // The best so far
        int coarse = 0;        // The best before the last, finer steps
        float score = 0.0f;
        float energy = 0.0f;   // Of the stretch being compared
    };

    void SetSemitones(Voice& voice, int semitones);
    void Write(float x);
    float Read(const Tap& tap) const;
    void StartSearch(Voice& voice) const;
    void SearchStep(Voice& voice) const;
    void Compare(Voice& voice, int distance, float energy) const;
    float Energy(int end) const;
    static void Move(Tap& tap, float by);
    float Play(Voice& voice, float level);
    float ProcessVoice(Voice& voice);

    RetainedAudio retained_;  // The samples it keeps between selections
    float* line_ = nullptr;   // External RAM, claimed in Init(); nullptr if none was free
    int write_ = 0;
    Voice voices_[2];
};

} // namespace perspective

#endif // PERSPECTIVE_HARMONISEREFFECT_H
