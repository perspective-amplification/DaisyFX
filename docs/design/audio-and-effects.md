# Audio routing and effect contracts

Primary sources: `Perspective::AudioCallbackImpl()`, `effects/effect.*`, `effects/effectfactory.h`, `effects/compoundeffect.*` and individual effect implementations.

## Platform routing

Channel numbers below are zero-based software buffer indices.

| Behaviour | `stereo` | `amp` |
| --- | --- | --- |
| Main processing | `ProcessStereo(in[0], rightIn, out[0], out[1])` | Mono `Process(in[0], out[0])` |
| Right input absent | Substitute input 0 for input 1 | No substitution |
| Right output absent | Average both output channels onto output 0 | No fold-down |
| Channel 1 | Part of selected stereo effect | Independent `CabSimEffect::Process(in[1], out[1])` before main mode handling |
| Tuner / empty preset | Mute both outputs | Mute output 0; cab path continues |
| Expression volume | Multiply both outputs | Multiply output 0 only |

The amp's input 1 comes from the analogue power amp simulator and produces a cab-filtered DI feed. It is not the output of the software FX chain. Older comments in `platform.h`/`perspective.h` describe different routing; the callback implements the independent path above.

Main-path branch precedence is switching, tuner, empty preset, enabled current effect while not bypassed, then passthrough. `switchingEffect_` produces dry passthrough rather than silence, despite comments referring to muting. Stereo fold-down follows every branch; volume follows fold-down. The physical relay is separately driven active-low for true bypass. Software routing alone cannot establish what external analogue relay wiring does.

Before processing the selected effect, the callback passes raw input 0 as a block-lifetime sidechain key. Compounds forward this pointer to children. Sandman routes drive -> tone stack -> noise gate, while the gate detector follows dry guitar input rather than the compressed drive output.

## Effect registration and lifecycle

`PopulateEffects()` currently registers the same 22 selectable effects on both platforms, in this persisted order:

| Index | Class |
| --- | --- |
| 0 | `DelayEffect` |
| 1 | `ModDelayEffect` |
| 2 | `SlapbackDelayEffect` |
| 3 | `ReverbEffect` |
| 4 | `ParallelDelayEffect` |
| 5 | `ChorusEffect` |
| 6 | `FlangerEffect` |
| 7 | `PhaserEffect` |
| 8 | `TremoloEffect` |
| 9 | `AutowahEffect` |
| 10 | `AutowahV2Effect` |
| 11 | `MotorWahEffect` |
| 12 | `WahEffect` |
| 13 | `TwelveStringEffect` |
| 14 | `DriveEffect` |
| 15 | `CompressorEffect` |
| 16 | `NoiseGateEffect` |
| 17 | `ToneStackEffect` |
| 18 | `StreetsEffect` |
| 19 | `FlyEffect` |
| 20 | `MysteriousEffect` |
| 21 | `SandmanEffect` |

The tuner is separate; the always-in-circuit cab simulator is created only for amp. Registration is not currently gated to exclude drive/gate/tone/Sandman on stereo, contrary to older guidance.

Effects initialize before audio starts. Selection calls the previous effect's `OnDeselected()`, the next effect's `OnSelected()`, propagates metronome settings, calls `Update()` and publishes the current pointer/index. Macro pickup and parameter selection reset afterwards. Selection does not globally recreate effects or guarantee cleared DSP history; consult each implementation's lifecycle hooks.

`Init(sampleRate)` creates parameters and DSP resources; do not call it twice on an existing instance without explicit reinitialization support. `Update()` applies current parameter values. `SetTempo()` takes Hz, whereas `TimeParameter` stores milliseconds and can present BPM. Keep these units explicit.

## Stereo and composition

The base `ProcessStereo()` calls mono `Process()` sequentially for left and right on the same object. Stateful effects need an override with independent channel state or intentional stereo-linked behaviour (such as linked compression). Every new effect and nested chain must be checked for this; compiling a stereo build is not an audible correctness test.

`CompoundEffect` supports SERIES and PARALLEL. Series copies intermediate output into temporary buffers between children. Parallel sums child outputs, optionally adds dry input (default true), and optionally scales child contributions by 1/N (default false). Wet-only child settings and gain/headroom therefore matter: blindly combining dry/wet effects can duplicate dry signal or clip.

Children added before compound initialization are initialized by `CompoundEffect::Init()`; children added afterwards are initialized by `AddEffect()`. This avoids double initialization. Lifecycle, key input, tempo and metronome operations propagate to children.

## Memory and deadlines

Large delays use static SDRAM pools; for example `DelayEffect` claims a left/right pair during `Init()` and retains it until destruction. All startup instances, including nested compounds, contribute to finite pool demand even when inactive. Review allocation failure behaviour when adding effects.

Compound temporary buffers start at 128 samples. `EnsureBufferSize()` allocates/deletes from processing if a larger block arrives: current 48-sample blocks fit, but arbitrary block sizes are not allocation-free. Preallocation and a defined maximum block size are future work.

Keep DSP work bounded and avoid flash, display, logging and blocking calls from processing. Parameter changes and filter coefficient updates currently cross foreground/audio contexts without a complete synchronization protocol. Validate rapid editing, switching and preset changes under audio load, not just steady tones.
