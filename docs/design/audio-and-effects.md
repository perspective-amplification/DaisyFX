# Audio routing and effect contracts

Primary sources: `Perspective::AudioCallbackImpl()`, `effects/effect.*`, `effects/effectfactory.h`, `configs/default.json`, `effects/compoundeffect.*` and individual effect implementations.

## Platform routing

Channel numbers below are zero-based software buffer indices.

| Behaviour | `stereo` | `amp` |
| --- | --- | --- |
| Main processing | `ProcessStereo(in[0], rightIn, out[0], out[1])` | Mono `Process(in[0], out[0])` |
| Right input absent | Substitute input 0 for input 1 | No substitution |
| Right output absent | Average both output channels onto output 0 | No fold-down |
| Channel 1 | Part of selected stereo effect | Independent `Cab::Process(in[1], out[1])` before main mode handling ([the cab](#the-amp-builds-cab)) |
| Tuner | Mute both outputs | Mute output 0; cab path continues |
| Bypass, or an invalid sound (no current effect) | Pass both inputs through | Pass input 0 through; cab path continues |
| Expression volume | Multiply both outputs | Multiply output 0 only |

The amp's input 1 comes from the analogue power amp simulator and produces a cab-filtered DI feed. It is not the output of the software FX chain. Older comments in `platform.h`/`perspective.h` describe different routing; the callback implements the independent path above.

### The amp build's cab

`Cab` (`effects/cab.h`) plays channel 2 through the filters (`CabSimEffect`) or through a cabinet impulse response (IR) stored on the pedal (`CabConvolver`), as the Cab setting says (protocol version 23, [messages](../protocol.md#cab-impulse-responses)). With an IR only the filters' Level still applies. An empty slot plays the filters.

- **Convolution**: uniformly partitioned overlap-save in the audio callback's own blocks of 48, with CMSIS-DSP's 128-point real FFT, so it adds no delay. An IR is at most 2048 samples (43 ms).
- **Memory**: the IR's spectra and the input's, 43 KB in all, are read on every block, more than the processor's cache holds, so they are in DTCM. Measured on the pedal 2026-12-22, 2048 samples took 128 us of a 1000 us block there, 179 us in RAM_D2 and 589 us in external RAM.
- **Switching** (`Perspective::ServiceCab()`, from the foreground loop): the callback fades the cab out over 5 ms, the foreground reads the new IR from flash and transforms it while the callback leaves the cab alone, and the callback fades it in. There is no room in DTCM for two, so it is a short gap, not a crossfade.
- **CPU levels**: the cab runs beside whatever chain is playing, so the amp build's levels are 13% lower than the stereo build's (`limits::kCabPerMille`), whether or not an IR is in use, so choosing one never makes a chain too heavy.

Main-path branch precedence is switching, tuner, the current effect while not bypassed, then passthrough, which covers bypass and an invalid sound. `switchingEffect_` produces dry passthrough rather than silence, despite comments referring to muting. Stereo fold-down follows every branch; volume follows fold-down. Last, the callback keeps the loudest input or output sample since the foreground last read it, so settings writes wait for a quiet moment ([storage](presets-and-storage.md#global-settings)). The physical relay is separately driven active-low for true bypass. Software routing alone cannot establish what external analogue relay wiring does.

Before processing the selected effect, the callback passes raw input 0 as a block-lifetime sidechain key. Compounds and chains forward this pointer to children. Sandman routes drive -> tone stack -> noise gate, while the gate detector follows dry guitar input rather than the compressed drive output. The tremolo's square wave takes 5 ms to switch, as a jump in one sample clicks. The compressor uses the key too when its Follow setting is Guitar (Self, its own input, by default), so an echo or a reverb can drop while the guitar plays and come back after.

## Effect registration and lifecycle

`PopulateEffects()` builds the selectable effects from the configuration ([configurations](configurations.md)); the built-in one gives the same 32 on both platforms, in this order. The index is the selection order on the pedal and in the control protocol's effect list; presets and the protocol identify an effect type by its key, which must never change.

| Index | Class | Key |
| --- | --- | --- |
| 0 | `DelayEffect` | `delay` |
| 1 | `ModDelayEffect` | `mod_delay` |
| 2 | `SlapbackDelayEffect` | `slapback` |
| 3 | `ReverbEffect` | `reverb` |
| 4 | `ChainEffect` (standard chain `parallel_delay`, from DaisyChains) | `parallel_delay` |
| 5 | `ChorusEffect` | `chorus` |
| 6 | `FlangerEffect` | `flanger` |
| 7 | `PhaserEffect` | `phaser` |
| 8 | `TremoloEffect` | `tremolo` |
| 9 | `AutowahEffect` | `autowah` |
| 10 | `AutowahV2Effect` | `autowah_v2` |
| 11 | `MotorWahEffect` | `motor_wah` |
| 12 | `WahEffect` | `wah` |
| 13 | `TwelveStringEffect` | `twelve_string` |
| 14 | `DriveEffect` | `drive` |
| 15 | `CompressorEffect` | `compressor` |
| 16 | `NoiseGateEffect` | `noise_gate` |
| 17 | `ToneStackEffect` | `tone_stack` |
| 18 | `FilterEffect` | `filter` |
| 19 | `DetuneEffect` | `detune` |
| 20 | `HarmoniserEffect` | `harmoniser` |
| 21 | `ChainEffect` (standard chain `exciter`, from DaisyChains) | `exciter` |
| 22 | `ChainEffect` (standard chain `wet_dry_wet`, from DaisyChains) | `wet_dry_wet` |
| 23 | `ChainEffect` (standard chain `ducked`, from DaisyChains) | `ducked` |
| 24 | `ChainEffect` (standard chain `synth_lead`, from DaisyChains) | `synth_lead` |
| 25 | `ChainEffect` (standard chain `streets`, from DaisyChains) | `streets` |
| 26 | `ChainEffect` (standard chain `fly`, from DaisyChains) | `fly` |
| 27 | `ChainEffect` (standard chain `mysterious`, from DaisyChains) | `mysterious` |
| 28 | `ChainEffect` (standard chain `sandman`, from DaisyChains) | `sandman` |
| 29 | `ChainEffect` (standard chain `waterfall`, from DaisyChains) | `waterfall` |
| 30 | `ChainEffect` (standard chain `how_soon`, from DaisyChains) | `how_soon` |
| 31 | `ChainEffect` (standard chain `slide_harmony`, from DaisyChains) | `slide_harmony` |

The tuner (`tuner`) is separate; the always-in-circuit cab simulator (`cab_sim`) is created only for amp. Registration is not currently gated to exclude drive/gate/tone/Sandman on stereo, contrary to older guidance.

Effects initialize before audio starts. Selection calls the previous effect's `OnDeselected()` and marks its retained audio stale ([leaving an effect](#leaving-an-effect)), clears whatever of the next effect's is still stale, calls its `OnSelected()`, propagates metronome settings, calls `Update()` and publishes the current pointer/index. Knob pickup re-arms and parameter selection resets afterwards. Selection does not recreate effects or reset their filter and envelope state; consult each implementation's lifecycle hooks.

Each effect class passes its type key and display name to the `Effect` constructor, and gives every parameter a stable ID in `AddParameter(id, param)`, unique within that effect. A compound effect and each of its children have their own ID spaces. `Effect::GetChildCount()`, `GetChild()` and `GetRoutingMode()` expose a compound's structure without a cast; the control protocol's effect description uses them.

`Init(sampleRate)` creates parameters and DSP resources; do not call it twice on an existing instance without explicit reinitialization support. `Update()` applies current parameter values. `SetTempo()` takes Hz, whereas `TimeParameter` stores milliseconds and can present BPM. Keep these units explicit.

`FilterEffect` (a building block for chains: high-pass, low-pass, band-pass, notch, peak or shelf) uses state variable filters (`effects/svfilter.h`), not the biquads (`effects/biquad.h`) of the other effects. Their responses are the same, but a biquad redesigned while it plays can burst loudly, and this effect is made to be swept. Use a biquad where the design is fixed or moves little.

`DelayEffect`'s Tone (ID 7, 1000 to 20000 Hz) is a one-pole low-pass on what is read from the delay line, inside the feedback loop, so each repeat is darker than the last. At its maximum, the default, it is off and the output is bit for bit what it was before the parameter existed, so the schema version did not change. Mod delay and slapback do not have it.

`DetuneEffect` shifts by a few cents with one tap a side, sliding along a short delay line. After sliding across its window (twice the set delay, within 10 to 30 ms) the tap jumps back with a 15 ms fade: about every 4 s at 9 cents and 10 ms, more often at larger shifts. A note whose cycles do not fit the jump dips during the fade (by 1 dB on average over a guitar's notes and 2 dB at worst, wet only, in 20 ms windows, in the host tests). The right side starts a quarter of the window from the left, so the two do not dip together. With Sides at Opposite the right shifts the other way. Mono uses the left's shift.

`HarmoniserEffect` adds two voices, each a whole number of semitones (-12 to 12) from the guitar with its own level; they do not follow a key. A voice's setting is an option, named for its interval (-Oct to +Oct, with TT for the tritone), so its value is the semitones plus 12: a chain sets a major third up with 16. A chain's own control has at most 16 options, so it offers part of the range, with an offset in its mapping. Both read one line fed by left and right together, so the dry signal stays stereo and the voices are placed by Spread. A voice's tap slides and jumps as Detune's does, but at a third it jumps 5 to 16 times a second, so where it lands matters: in the 8 to 15 ms before each jump the voice compares the stretch it is leaving with those 16 to 30 ms away (`SearchStep()`) and jumps to the best match, with a 7.5 ms fade. The search is the effect's busiest time, so it compares one place every two or four samples rather than all at once, and the line holds each sample twice so that a stretch is read without wrapping. Even so, a block with a search in it takes about three times as long as one without (on a PC). A new voice therefore starts just before a search, so that the pedal's timing at startup includes one. The voices are up to 38 ms late, varying as the tap slides; about 33 ms at most at the default intervals. A voice at level 0 is not run. In the host tests, on string-like single notes from E2 to E5 at every interval, unwanted sound is 50 dB below the note on average and 38 at worst; two notes together have no exact match and are rougher (10 to 44 dB below).

## Stereo and composition

The base `ProcessStereo()` calls mono `Process()` sequentially for left and right on the same object. Stateful effects need an override with independent channel state or intentional stereo-linked behaviour (such as linked compression). Every new effect and nested chain must be checked for this; compiling a stereo build is not an audible correctness test.

`CompoundEffect` supports SERIES, PARALLEL and SPLIT (protocol version 20; NONE is a primitive effect). Series copies intermediate output into temporary buffers between children. Parallel sums child outputs, optionally adds dry input (default true), and optionally scales child contributions by 1/N (default false). Wet-only child settings and gain/headroom therefore matter: blindly combining dry/wet effects can duplicate dry signal or clip. Split runs its first child on the left channel and its second on the right, each with mono `Process()` and its own instances, applies a level to each and can average them onto both channels; in mono (the amp build) both get the input and the output is their average ([split blocks](chains.md#split-blocks)).

Children added before compound initialization are initialized by `CompoundEffect::Init()`; children added afterwards are initialized by `AddEffect()`. This avoids double initialization. Lifecycle, key input, tempo and metronome operations propagate to children.

## Memory and deadlines

Large buffers live in static SDRAM pools. Each instance claims its own during `Init()` and keeps it until destruction, so selecting an effect never sets up a buffer, and clears one only if it is selected again before the foreground has finished clearing it ([leaving an effect](#leaving-an-effect)): `DelayEffect` a left/right pair from its own pool, and the reverb (`ReverbSc`), 12-string (`PitchShifter` and chorus buffers), slapback, mod delay, chorus, flanger and detune (left/right delay lines) and harmoniser (one line) from an `InstancePool` (`effects/instancepool.h`), which zeroes the object on claim because external RAM is not cleared at startup. All startup instances, including the children of chains, contribute to pool demand even when inactive. An instance that finds its pool full logs an error and passes audio through.

| Pool | Instances | Each | Total |
| --- | --- | --- | --- |
| Delay (2 s stereo) | 32 | 768 KB | 24.6 MB |
| Reverb (4 up to v1.8.1) | 16 | 396 KB | 6.3 MB |
| 12-string pitch shifter | 4 | 128 KB | 512 KB |
| 12-string chorus | 4 | 32 KB | 128 KB |
| Chorus (8192 samples stereo) | 8 | 64 KB | 512 KB |
| Flanger (2048 samples stereo) | 8 | 16 KB | 128 KB |
| Detune (4096 samples stereo) | 8 | 32 KB | 256 KB |
| Harmoniser (4096 samples, each kept twice) | 8 | 32 KB | 256 KB |
| Slapback (1 s stereo; 4 up to v1.8.1) | 8 | 384 KB | 3.1 MB |
| Mod delay (2 s stereo; 2 up to v1.8.1) | 8 | 768 KB | 6.1 MB |

The delay pool holds a whole configuration's delays; the other counts are provisional. The build uses 43 MB of the 64 MB of SDRAM. A delay is at most 2 s (`TempoEffect::kMaxDelaySeconds`), the longest a Time control sets; in tempo mode a slow tempo with a long note is capped at 2 s, and the display still shows the tempo.

### Leaving an effect

Only the current effect runs, so an effect that is left keeps in its buffers what it was playing, and would play it out when selected again, however long ago that was. Until December 2026 it did: switching back to a delay sound could replay a burst of old guitar (heard on stereo with v1.0.0, 2026-12-14). Now an effect's retained audio is cleared once it is left (`effects/retainedaudio.h`):

- **Leaving.** When `SwitchToEffect()` or an invalid sound leaves an effect, `Perspective::LeaveEffect()` calls `OnDeselected()` and then `MarkAudioStale()`, which compounds pass to their children. Each delay, mod delay, slapback, reverb, 12-string, chorus and flanger lists the sample arrays it keeps (`RetainedAudio`): the delay lines' samples, the reverb's tank, the pitch shifter's two lines and the chorus buffers, never the DSP objects' other members. The reverb's eight one-sample filter states and the chorus's and flanger's feedback state are zeroed at once, and so are the drive's and the filter's filter states: ahead of a drive's gain they made a click of about 10 ms when Synth Lead was selected again (found on a PC, 2026-12-23).
- **Clearing.** Each pass of `Exec()` clears up to 16 KB (`kStaleAudioBytesPerPass`) of the effects that are not current (`ServiceStaleAudio()`), so the controls and the link are not held up. A left delay is 768 KB, 47 passes; streets, the largest standard chain, 1.9 MB.
- **Selecting again first.** If an effect is selected again before it is cleared, `SwitchToEffect()` clears the rest before `OnSelected()`, while the audio is passing through dry, which lengthens that switch's dry gap; a Debug log, `Timing: <effect> selected again before it was cleared: N KB cleared in the switch`, says how much, and the `sound switch … dry` line how long the switch took. Neither the time for a pass nor that dry gap has been measured; on stereo (2026-12-14, build v1.0.0-13-g1214bd7) switching away from streets, the largest, and straight back by footswitch logged no such line, so the clearing had finished before a person can switch back.
- **Staying.** A sound on the same chain does not leave it, so delay and reverb tails carry over as before ([sounds](sounds.md#switching)). Startup's cost measurement (`EffectBuilder`) selects and deselects each effect without marking it stale: its buffers hold only the silence it was timed with.

What clearing does not touch is the other state of an effect left: filter and envelope state (the auto-wah's filters, the tone stack's), which ring out for a few milliseconds when it is selected again, as before. The host tests (`effecttests`, `factorychaintests`) check that each effect with retained audio plays exact silence after it is cleared, in passes or in the switch, and that a standard chain's remaining output is that ringing (about 0.02 at most, in mysterious, from the auto-wah) against tails of 0.04 to 1.5 when it is not left. Spillover or a crossfade between chains is a separate question ([roadmap](../../roadmap.md)).

### Measuring what each effect costs

As the effect list is built, `PopulateEffects()` records the heap and external RAM each effect claims (`EffectCost`; external RAM is counted by `ExternalBytesClaimed()` in `effects/instancepool.h`). Before audio starts, `EffectBuilder` (`pedal/effectbuilder.*`) times 16 blocks of silence through each effect, at its defaults and with every parameter at its maximum (an enum at its last option), then restores its values (`MeasureCost()`). Before building the configuration, `MeasurePrimitiveCosts()` does the same for one instance of each effect type, and on the stereo build also times it on one channel, as it runs inside a split block (protocol version 20), deleting each before the next; the log gives how long that took. `GET_COSTS` reports both tables ([protocol](../protocol.md#limits)). While each type's instance is built, straight after `Init()` and before it is timed, `MeasurePrimitiveCosts()` also captures its description records, each value given as its default, into a 32 KB arena in external RAM (`describe::TypeDescriptions`). `DESCRIBE_TYPE` (protocol version 12) answers from there, so describing a type builds nothing and claims no pool; the 17 types take about 5 KB. Silence leaves its buffers as `Init()` left them. An effect that does more work on a signal, such as an open gate, can cost more in play; the `Timing:` line's callback maximum shows that.

Logs written before the app connects are lost, so the results wait: when the log level is Debug, the pedal logs a `Cost:` summary of the heap (in use, free of the 256 KB in RAM_D2, and what the effects took) and one line per effect, then again each time Debug is set. Nothing stops the heap growing past the end of RAM_D2, so `PopulateEffects()` builds no more effects, and logs an error, once less than 32 KB of heap is free (`kHeapReserveBytes`).

Measured on stereo hardware with DaisyFX v1.0.0 and the built-in configuration (2026-12-14, [measurement check](../measurement-check.md) step 1): 97 KB of heap in use, 158 KB free; the effects take 55 KB of it and 7.8 MB (7944 KB) of external RAM. An earlier stereo measurement (December 2026, before v1.0.0) gave 84 KB in use and 171 KB free with 54 KB in the effects, so the 13 KB more in use is outside the effects; the times below are within 1% of it. Before the chorus, flanger and 12-string buffers moved to external RAM, 244 KB was in use and 11 KB free.

The fullest configuration (stereo, DaisyFX v1.0.0, 2026-12-14, measurement check step 4, [full-pools.json](../../configs/examples/full-pools.json)): every effect type once and chains that use up every pool, so 32 delays, 4 reverbs, 4 12-strings, 4 slapbacks, 2 mod delays, 8 choruses and 8 flangers, 25 entries with a sound each. It was stored and built with no error (the file has since gained the later pools and the larger reverb pool, not yet measured): 139 KB of heap in use and 116 KB free, so 84 KB above the 32 KB reserve; the effects take 103 KB of heap and 29845 KB of external RAM, which is the pools' total (29824 KB) and a little more. With every pool full and that much heap to spare, the pools, not the heap, are what limit a configuration now; the build uses 31.5 MB of the 64 MB of SDRAM, so the provisional pools could be made larger. Each chain alone stayed well within a block: 7 choruses 426 us, 7 flangers 416 us, 3 reverbs 365 us, 3 12-strings 371 us. Delays in series cost less each than one alone (35 us): 16 delays 401 us and 15 delays 274 us, 25 us and 18 us a delay. Why the two differ by 7 us a delay is not known; the chain measured first may have run with a colder cache. Processing time, as a share of the 1 ms block, at defaults and at maximum where higher:

| Effect | Heap | External RAM | Time |
| --- | --- | --- | --- |
| delay | 1.9 KB | 750 KB | 3% |
| mod_delay | 2.3 KB | 750 KB | 4-5% |
| slapback | 0.4 KB | 375 KB | 3% |
| reverb | 0.4 KB | 386 KB | 11% |
| parallel_delay | 9.1 KB | 1.5 MB | 7% |
| chorus | 0.8 KB | 64 KB | 5% |
| flanger | 0.8 KB | 16 KB | 5% |
| phaser | 1.0 KB | - | 18-31% |
| tremolo | 0.5 KB | - | 2% |
| autowah | 0.9 KB | - | 14% |
| autowah_v2 | 1.1 KB | - | 26% |
| motor_wah | 0.9 KB | - | 28% |
| wah | 0.8 KB | - | 1% |
| twelve_string | 0.7 KB | 160 KB | 12% |
| drive | 1.5 KB | - | 13-16% |
| compressor | 0.7 KB | - | 1% |
| noise_gate | 0.6 KB | - | 1% |
| tone_stack | 0.8 KB | - | 1% |
| filter | 0.8 KB | - | under 1% |
| detune | 0.7 KB | 32 KB | 4-5% |
| streets (before its rework, 2026-12-22) | 9.7 KB | 1.8 MB | 11% |
| fly (before its rework, 2026-12-22) | 6.0 KB | 750 KB | 29% |
| mysterious (before its rework, 2026-12-22) | 8.7 KB | 1.3 MB | 61% |
| sandman | 5.5 KB | - | 16-19% |

The filter and detune rows are from the built-in configuration with them in it (stereo times, a build after v1.4.0, reported by the owner 2026-12-22; one startup): 98 KB of heap in use and 157 KB free, the effects 57 KB and 7976 KB of external RAM. The filter took 5 us, against the tone stack's 12, but only with one section: its maximum is a high shelf, so 24 dB an octave is not in the figure. Detune took 36 us at defaults and 48 at maximum, where both sides are probably mid-jump and read two places each. The delay's 36 us is with Tone off, as Tone's maximum is off too. The other effects were within a point or so of the table. In play the same day, the callback's longest run: filter 9 us, detune 55 us, delay 43 us, tone stack 16 us, Mysterious 665 us; no run over a block, and sound switches dry for at most 63 us (Mysterious). The log does not show the settings, so whether these include the delay's Tone on and the filter at 24 dB is to be confirmed.

On the amp build, which runs each effect on one channel (v1.4.0-3-gf61d507, built-in configuration, 2026-12-22; one startup): 97 KB of heap in use and 158 KB free. All 19 effect types were measured in 65 ms. At defaults, and at maximum where it differs: filter 2 us, detune 11 and 22, delay 7, tone stack 6, chorus 25 and 16, drive 70 and 84, reverb 115 and 118, 12-string 119 and 115, phaser 89 and 163, motor wah 170 and 157, fly 145, Mysterious 426 and 420 (42%, the heaviest). Most take about half their stereo time or less; the reverb and 12-string take the same. In play at their defaults: delay 20 us, filter 15, detune 35.

On the amp build with DaisyFX v1.10.0 and its built-in configuration of 30 entries (reported by the owner, 2026-12-23; one startup): 175 KB of heap in use and 80 KB free, 48 KB above the reserve; the effects 130 KB of heap and 10872 KB of external RAM. The chains are most of the growth since v1.4.0. At defaults, and at maximum where it differs by more than 5 us:

| Effect | Heap | External RAM | Time |
| --- | --- | --- | --- |
| harmoniser | 0.9 KB | 32 KB | 64 us (one voice), 146 us (two, both an octave up) |
| parallel_delay | 9.5 KB | 1501 KB | 22 us, 38 us |
| streets | 23.7 KB | 1876 KB | 71 us |
| fly | 8.1 KB | 750 KB | 169 us |
| mysterious | 16.7 KB | 1313 KB | 500 us |
| sandman | 6.4 KB | - | 87 us, 102 us |
| exciter | 7.9 KB | - | 71 us |
| wet_dry_wet | 13.8 KB | 450 KB | 216 us |
| waterfall | 6.6 KB | 825 KB | 167 us |
| how_soon | 7.1 KB | 450 KB | 171 us; 219 us at most in play |
| ducked | 11.5 KB | 1137 KB | 149 us |

With Slide Harmony and Synth Lead added (32 entries, a build after v1.10.1, reported by the owner 2026-12-23; one startup): 196 KB of heap in use and 59 KB free, 27 KB above the reserve, room for two or three more chains like these; the effects 150 KB of heap and 13211 KB of external RAM. Every figure above is within 4 us. New:

| Effect | Heap | External RAM | Time |
| --- | --- | --- | --- |
| slide_harmony | 8.9 KB | 1169 KB | 269 us, 278 us |
| synth_lead | 11.7 KB | 1169 KB | 244 us |

Slide Harmony takes about 65 us more than its parts timed alone. A likely cause, not checked, is the reverb and delay pushing the harmoniser's line out of the cache between blocks. Neither timing has two shifting voices: voice 2 rests at the defaults, and is at unison at the maximum.

On the stereo build with DaisyFX v1.11.0 and its built-in configuration of 32 entries (reported by the owner, 2026-12-23; one startup): 197 KB of heap in use and 58 KB free, 26 KB above the reserve; each effect's heap and external RAM are as on the amp build, to within 30 bytes. The single effects match the stereo table above to within about two points. At defaults, and at maximum where it differs by more than 5 us:

| Effect | Time |
| --- | --- |
| harmoniser | 61 us (one voice), 147 us (two, both an octave up): the same as on the amp build |
| parallel_delay | 80 us, 63 us |
| exciter | 138 us |
| wet_dry_wet | 281 us |
| ducked | 180 us, 186 us |
| synth_lead | 375 us |
| streets | 149 us |
| fly | 321 us |
| mysterious | 543 us |
| sandman | 169 us, 197 us |
| waterfall | 248 us |
| how_soon | 222 us |
| slide_harmony | 304 us, 288 us |

In play, on stereo with v1.0.0 (2026-12-14, measurement check step 2), the audio callback's longest run on a guitar signal was a little above the silent timing: reverb 138 us, 12-string 129 us, drive 144 us, mod delay 56 us, slapback 41 us, tone stack 17 us. The callback includes work beyond the effect (the tone stack's 17 us against its 12 us). The heaviest: Mysterious 674 us (67% of the block, against 61% silent), fly 318 us, motor wah 299 us, autowah v2 287 us, phaser 196 us (at moderate settings; its silent maximum is 318 us), sandman 168 us, streets 133 us. Play added up to about 10% to the silent timing, Mysterious the most (63 us); `Update()` took 0 to 8 us. A sound switch passed audio through dry for at most 34 us. Since the pedal checks a chain against its silent timing, a chain just under the 85% refusal could reach about 93% in play: inside the block, with little room. Heavy chains in play (measurement check step 3, the [load ladder](../../configs/examples/load-ladder.json), on stereo with a test build of v1.0.0 and the buffer clearing, 2026-12-14): measured at startup and then the callback's longest run with a guitar and K1 turned, load_55 580 us then 619 us, load_66 684 then 726, load_73 767 then 810, load_77 823 then 867. Play added a nearly constant 39 to 45 us, about 4% of the block, rather than a share of the chain, so a chain just under the 85% refusal would run at about 89% in play. A chain's own measurement also moved between boots: load_73 measured 75% and 76%, and a chain of 81% from its parts measured 83% on one boot and 85% on another (see the roadmap).

With the protocol version 18 build (v1.0.0-13-g1214bd7, stereo, 2026-12-14, measurement check steps 1 to 6), nearly everything matched v1.0.0. Built-in configuration: 95 KB of heap in use and 160 KB free (97 and 158 before); each effect's heap and external RAM unchanged, so clearing a left effect's buffers costs no memory; times within a point, the heaviest about a point up (Mysterious 62% at defaults, 63% at maximum). Sound switches passed audio through dry for at most 38 us (parallel_delay), Mysterious 25 us; no knob was turned, so there are no new figures in play. The fullest configuration: 139 KB in use and 116 KB free as before, the effects 105 KB of heap (103 KB before) and 29845 KB of external RAM, each chain within a few microseconds (7 choruses 430 us, 16 delays 401 us). The load ladder measured 15 to 18 us higher than with the earlier test build: load_55 595 us, load_66 699 us, load_73 785 us (78%), load_77 840 us (84%), the same on a startup after a power cycle (load_77 841 us), and in play load_77 reached 880 us, play again adding about 40 us; load_75 and load_77 both sounded clean (the owner, reported 2026-12-15). Since the fullest configuration's chains did not move, the rise is particular to those chains, perhaps from where their code now lies; why is not known. load_77 was then replaced in the ladder by load_75, further from the 85% refusal.

Heavy split chains (stereo, v1.3.0-3-ga00f920, 2026-12-21, measurement check step 8, the [split ladder](../../configs/examples/split-ladder.json); one run). Expected from the amp build's one-channel times, then measured at startup (the higher of its two timings), then the callback's longest run in play: split_52 516, 516 and 553 us; split_64 635, 635 and 677 us; split_71 710, 714 and 753 us; split_76 761, 769 and 816 us. So one-channel times add up to within 1% of a block, and play added 37 to 47 us, as with stereo chains. No callback ran over a block and every sound was clean (the owner). The effects took 44 KB of heap, with 178 KB free.

The heap, not external RAM or CPU, was what limited a configuration: the chorus, flanger and 12-string held their delay buffers on the heap. Moving them to external RAM pools freed 160 KB of heap and costs 7-10 us of processing each.

Compound temporary buffers start at 128 samples. `EnsureBufferSize()` allocates/deletes from processing if a larger block arrives: current 48-sample blocks fit, but arbitrary block sizes are not allocation-free. Preallocation and a defined maximum block size are future work.

Keep DSP work bounded and avoid flash, display, logging and blocking calls from processing. Parameter changes and filter coefficient updates currently cross foreground/audio contexts without a complete synchronization protocol. Validate rapid editing, switching and preset changes under audio load, not just steady tones.
