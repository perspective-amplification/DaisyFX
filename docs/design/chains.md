# Effect chains

Status: roadmap phase 6, complete (December 2026). In place: the tempo effects' parameters (Mode, Note, Ratio, Time and Tempo), tap tempo writing Tempo, for the single delays and the existing compounds; the chain record (`core/chain/`), `BlockEffect`, `ChainEffect`, `CreatePrimitiveEffect()` and `CreateChain()` (`effects/`), the JSON converter, and all five compounds (Sandman, Fly, Mysterious, Parallel Delay, Streets) as factory chains, with host tests (`tests/host/chaintests.cpp`, `tests/host/factorychaintests.cpp`). The app reads a chain's record with `GET_CHAIN` ([protocol](../protocol.md) version 5). Split blocks (protocol version 20) are specified here and in the protocol, `chainc.py` compiles them and `ChainEffect` builds them; on a pedal they are checked on a pedal on both builds ([roadmap](../../roadmap.md)). The C++ compounds are deleted; each chain was accepted by ear on the pedal.

## Principles

- A chain is built only from **series, parallel and split blocks** over **primitive effects**. There are no chain-specific classes and no chain refers to another chain. Reuse (for example a "parallel delay" block in Streets) happens while writing a chain: the sources, and later the app, copy the block, and the firmware sees only the expanded tree.
- Everything a chain does is **structure, fixed values and mappings**. Block options are parameters like any other, so a chain can fix them or drive them from a control.
- Standard chains and the chains of an uploaded configuration (phase 7) use the same format.
- A converted chain keeps its compound's type key, control IDs and ranges, so existing presets still load.

## Model

### Nodes

The tree is a list of nodes in pre-order, as in the effect description: node 0 is the root, then each child followed by its own children. Each node is one of:

| Kind | Contents |
| --- | --- |
| Effect | A primitive effect, by type key |
| Series block | Children processed in order |
| Parallel block | Children fed the same input; outputs summed with the dry signal |
| Split block | Two children: the first processes the left channel, the second the right, each in mono ([split blocks](#split-blocks)) |

Block parameters, addressed by (node, parameter ID) like an effect's. Their IDs start at 128, above the chain's control IDs (0-127), because the root block's parameters sit on node 0 beside the controls. They are internal (`EffectParameter::SetInternal()`): not saved in or reset by presets, and left out of `EFFECT_DESCRIPTION`, `VALUES` and change reports, so `SET_PARAMETER` cannot name them. They describe how the chain is built, which `GET_CHAIN` carries; the app's parameter list for a chain is the same as for the compound it replaces. On the root block they come after the chain's controls in the parameter list.

| Block | ID | Parameter | Range | Default | Replaces |
| --- | --- | --- | --- | --- | --- |
| Parallel | 128 | Dry level | 0-1 | 1 | `passClean` (on = 1, off = 0) |
| Parallel | 144 + i | Branch i gain | 0-2 | 1 | `scaleParallel` (on = 1/N for every branch) |
| Parallel | 176 + i | Branch i wet only | Off, On | Off | `SetWetOnly()` on a child |
| Split | 129 | Mix to mono | Off, On | Off | (new) |
| Split | 144 | Left level | 0-2 | 1 | (new) |
| Split | 145 | Right level | 0-2 | 1 | (new) |

Series blocks have no parameters yet. With the values today's compounds use, the blocks process exactly as `CompoundEffect` does now.

### Split blocks

Agreed with the owner 2026-12-21 (protocol version 20). A split lets one chain run two different paths side by side, for example one to each of two amplifiers. The [protocol](../protocol.md#chain-record) has the exact rules; the reasons are here.

- **Each side runs in mono** (`Process()`), with its own effect instances. A split may stand anywhere in the tree, so effects before it are shared, and effects after it process both channels as usual.
- **No split inside a split**: a side has only one channel to divide.
- **A dry side** (added while writing the protocol) is an empty series block. No effect simply passes audio through, so without it a wet/dry rig could not be built.
- **Levels**: two different paths are rarely equally loud. They are block settings, so a chain can fix them or put them on a knob.
- **Mix to mono** averages the sides at the split's end, for example two different delays into one shared reverb. A setting was chosen over a separate merge block, which would have been one more kind of node to build, draw and edit.
- **The amp build** has a mono path, so it feeds its input to both sides and averages them. The chain sounds as it does on the stereo build with only the left output plugged in, where the [fold-down](audio-and-effects.md#platform-routing) averages the outputs, provided nothing after the split treats the channels differently.
- **Cost**: the sum of both sides in mono. That is about the cost of a stereo chain of the same effects where an effect does half the work for one channel, but the reverb and 12-string do their full stereo work even in mono, so one on each side costs twice what one after the split would. `COSTS` therefore gives mono figures. Each delay claims a stereo pair from its pool, in a split as elsewhere.
- **The metronome** comes from the delays, so it is heard only on the side that has one. A chain with a tempo control and no delay makes the click itself, on both.
- **A noise gate** follows the pedal's left input, wherever it stands in the chain. That is right for one guitar into both sides, but not for two instruments on separate inputs.

### Fixed values

(node, parameter ID, value) entries set when the chain is built, for example Sandman's gate hold of 30 ms.

### Controls

A chain's own parameters, which the pedal and the app show and presets store, exactly as a compound's are today: ID, kind (value, enum, time, integer), name, display name, range, default, enum options, binding (a knob, with its taper, or none), how E2 edits it (step and reversal), macro role and whether primary, display row, and for a time control the ID of its mode toggle.

### Mappings

A linear mapping writes `offset + scale × control value` to a (node, parameter ID), clamped to the target's range; a reciprocal mapping writes `offset + scale / control value` (for example ms to BPM with scale 60000), and is skipped while the control is 0. A mapping targets the tree: on node 0 only the root block's parameters, not the controls. One control can drive any number of targets; a scale of -1 inverts. A mapping may apply only while an enum control has a given option. Mappings run in order in the chain's `Update()`, so a later mapping to the same target wins. Together these express a target that depends on two controls: Parallel Delay sets each delay's time in time mode as Time × note with one mapping per note, each conditional on that note, followed by a tempo-mode mapping that overrides them.

### Tempo

- Each **tempo effect** (the delays today) has these parameters: **Mode** (Tempo or Absolute), **Note** (the subdivision enum), **Ratio** (a multiplier, 0.5-2, default 1), **Time** (ms) and **Tempo** (BPM).
- In **Tempo** mode its time is beat × note × ratio, where the beat is 60 / Tempo. In **Absolute** mode its time is Time, and Note, Ratio and Tempo are ignored.
- A **chain has one tempo**: a control flagged as the chain's tempo, mapped to the Tempo parameter of every tempo effect. Only effects in Tempo mode follow it. A tempo effect selected on its own uses its own Tempo parameter.
- **Tap tempo** writes the top-level tempo: the chain's tempo control, or a single effect's Tempo parameter. It is saved in presets like any other value. This replaces each delay storing its own BPM in its Time parameter and tap tempo overriding it through `SetTempo()`.
- Ratio lets an effect follow the tempo off the grid. Streets's second echo is a quarter note × 1.125 (527 ms against a 469 ms beat at its default 128 BPM), so its flam against the first stays in step when the tempo changes.

### Display feedback

A chain names the node the LED follows for the envelope (Sandman: the drive) and for the tempo pulse (the first tempo effect in Tempo mode, unless named; a chain with a tempo control and no tempo effect, such as How Soon, makes the pulse and the metronome's click itself), instead of a compound overriding `GetEnvelopeBrightness()`.

## Runtime

`ChainEffect` builds the tree from a chain record at startup: primitives from the effect factory, blocks as series, parallel and split containers. Its `Update()` applies the mappings, then updates the children. It runs through `Perspective::UpdateCurrentEffect()` like any `Update()` and stays within the same budget (the `Timing:` debug log). Children's parameters that a mapping or fixed value sets are derived in the effect description; deeper edits from the app are later work.

A record is checked before it is built: every key known, every (node, ID) existing, values and ranges valid, tree depth and sizes within limits, delay pool and reverb capacity available. A standard chain that fails the check is a build error in the host tests, not something found on the pedal.

## Chain record

One binary format, used for standard chains now and for uploads and flash in phase 7, and read by the app with `GET_CHAIN`. Its layout is specified in [the protocol](../protocol.md#chain-record); `core/chain/chain.cpp` implements it. A summary:

| Field | Type | Notes |
| --- | --- | --- |
| format | u8 | 1 |
| key | string | The chain's type key, as an effect's |
| name | string | |
| schema version | u16 | As an effect's |
| flags | u8 | Reserved, 0 |
| tempo control | u8 | Control ID of the chain's tempo, or 255 |
| envelope node | u8 | Or 255 |
| pulse node | u8 | Or 255 for the first tempo effect in Tempo mode |
| node count | u8 | Then each node: kind u8 (0 effect, 1 series, 2 parallel, 3 split), parent u8 (255 for node 0), and for an effect its type key |
| fixed count | u8 | Then each: node u8, parameter ID u8, value f32 |
| control count | u8 | Then each control record (below) |
| mapping count | u8 | Then each: control ID u8, node u8, parameter ID u8, kind u8 (0 linear, 1 reciprocal), scale f32, offset f32, condition control ID u8 (255 for none), condition option u8 |

Each control record starts with its own length (u16, the bytes after it), so fields can be added at the end and a reader skips those it does not know. Then: ID u8 (0-127), kind u8 (0 value, 1 enum, 2 time, 3 integer), flags u8 (1 primary for its macro role, 2 wrap, 4 reversed, 8 scaled display), binding u8 (0 none, 1 knob; from protocol version 13 the pedal refuses others), control index u8 (the knob, 255 for none), knob curve u8, macro role u8, display row u8 (255 hidden, 254 the row after the highest in use), min, max, default, step (for E2) and display scale as f32, name, tempo-mode name (time; empty for none), mode toggle control ID u8 and tempo control ID u8 (time; 255 for none), option count u8, then each option as its display string and its label (empty if the same).

Limits (to be confirmed against memory): 32 nodes, depth 6, 32 controls, 128 fixed values, 64 mappings, 64 starting values. The largest record fits one 4 KiB flash sector.

The standard chains (once called factory chains) are written as JSON in the chain library [DaisyChains](https://github.com/perspective-amplification/DaisyChains) (from 2026-12-15; until then in this repository's `chains/`), one file per chain named for its key, so any of them can be added to a configuration like a chain of the user's own. The built-in configuration, `configs/default.json`, has each written out in full, with its author and licence. `python tools/chains/chainc.py` checks, given a DaisyChains checkout, that the built-in configuration's copies match the library's (the same record, author and licence), and converts the configuration into its record in `effects/defaultconfiguration.h`, checked in so the build needs only Make and the ARM toolchain; `--check` fails if the header is out of date. A chain has no other copy in the firmware: every chain is built from the record its configuration carries, and an uploaded configuration carries its own. The JSON format is specified in [chain and configuration JSON](chain-json.md). The built-in configuration ([configurations](configurations.md)) lists each standard chain at the place in the effect list its compound had. A chain that cannot be built is logged and still listed, passing audio through. The host tests decode every record, encode it back to the same bytes, and build the converted chains from the real primitives.

`ChainEffect` keeps only the record's header after `Init()`; the controls, fixed values and mappings live on as parameters and resolved pointers.

## Inner parameters

The parameters of the effects inside a chain (nodes 1 and later) are its inner parameters. Those the chain sets are its own: targets of fixed values and of mappings, conditional ones included, and each tempo effect's tempo, which tap tempo sets. `ChainEffect::Resolve()` marks every other inner parameter editable (`EffectParameter::SetInnerEditable()`; blocks' settings are internal and never editable). Editable ones keep their effect's defaults unless a sound sets them; the control app edits them with `SET_PARAMETER`, sounds save them where changed, and the pedal's knobs and display do not show them (protocol version 9, `effects/innerparameters.h`). A compound that is not a chain marks none, as it sets its children itself.

The standard chains map nearly everything: only the delays' Ratio (Parallel Delay, Streets' first delay, Fly and Mysterious) and Streets' second delay's Time, unused in its tempo mode, were editable in the first versions. The reworked Mysterious, Fly and Streets (2026-12-22) leave more: parameters of the effects they add that no control sets, such as Fly's tone stack and compressor, and Streets' modulation rate and slapback time. Chains written in DaisyControl can leave more to sounds.

A chain can give an editable inner parameter a starting value (`"start"` in its JSON, a list shaped like `"fixed"`; chain record format 2, [protocol](../protocol.md#chain-record) version 10). Unlike a fixed value it does not lock the parameter: `ChainEffect::Resolve()` makes it the parameter's default in that chain (`EffectParameter::SetDefault()`) and sets it there. Everything that works from defaults follows: the app reads it as the default, applying a sound resets the parameter to it, and a sound saves the parameter only if it moves from it, which is also when the title shows `*`. A starting value on a parameter the chain sets, an internal one, or a value out of range or not whole for an enum or integer, makes the chain invalid, with the reason logged; `chainc.py` refuses node 0, a parameter given twice or one that is also fixed. A chain without starting values is still written as format 1, so the standard chains and stored configurations are unchanged and older firmware reads them. `configs/examples/start-values.json` tries it.

Sounds address inner parameters by node number. An edit to a chain that renumbers its nodes must bump its schema version, which invalidates its sounds, or the app must rewrite the sounds' node numbers; otherwise saved values land on another effect. Changing a fixed value or a mapping is an edit to the chain, uploaded with the configuration.

## Sounds

Converted chains keep their compound's key, control IDs and ranges. Two changed what parameters mean, and their schema versions were not bumped, because the presets saved before them were converted when they loaded:

| Effect | Change |
| --- | --- |
| Tempo effects (delays) | Tempo moves from Time to a new Tempo parameter; Absolute time no longer applies the note |
| Streets | A Tempo control (ID 9) holds the BPM; Perc (ID 7) becomes Delay 2's ratio to the beat; Delay 1 plays Time alone in time mode, and K5's note in tempo mode |

Those conversions were removed with presets (December 2026): no pedal had presets saved before the change, and sounds are saved with the new parameters.

## Converting the compounds

1. Prerequisites: the tempo parameters above. Mysterious's reverb setters were found to do nothing (the reverb's `Update()` overwrote them with its own parameters); its chain maps Echo and Space to the reverb's Mix, Feedback and Cutoff parameters instead, as they were meant to work.
2. Chain model, record codec and checks, with host tests; `ChainEffect`; the JSON converter.
3. Convert one compound at a time, in this order: Sandman (done), Fly (done), Mysterious (done), Parallel Delay (done), Streets (done). For each, the old class moved to `tests/host/legacy/`, out of the firmware build, and an equivalence test ran it and the new chain through the same script, one after the other (some primitives share a single DSP instance, claimed and reset on selection): the same description and values for the app, and the same output sample for sample, mono and stereo, at the defaults and across each control's range. Streets changes by design, so its test compared the sound only where it should not have changed, within float rounding (0.3% of peak). Then the owner A/Bed it by ear against a `pre-usb-control` build. Both cannot run on the pedal at once: Mysterious and the reverb's single buffer, for example. The tests build DaisySP for the host, so effects that use it (delays, reverb, wahs) can be compared too; a tempo effect reads the metronome sound through `CurrentMetronomeMode()`, which the tests define, rather than from `Perspective`.
4. Once all were accepted (December 2026), the reference classes and the equivalence comparisons were deleted in b6f024e; they are in its parent, `git show b6f024e^:tests/host/equivalencetests.cpp`. `tests/host/factorychaintests.cpp` keeps the rest: every factory chain builds and makes sound across its controls, Sandman's gate is keyed from the clean input, Mysterious's Echo and Space reach the reverb, Streets's tempo behaviour, and older Streets presets converted to the delay times they played.

Expected behaviour changes, to check by ear:

- Sandman and the noise gate (schema 2): the gate's threshold now goes up to -10 dB rather than -20, and Sandman's Gate defaults to -20 dB rather than -50, which its gain needs to kill the noise (checked by ear on the pedal). Saved Sandman and Noise Gate presets show as invalid and need saving again.
- Mysterious: Echo and Space now reach the reverb. Echo sets its mix (0.08 + 0.24 × Echo) and Space its feedback (0.70 + 0.22 × Space) and cutoff (3400 − 1500 × Space Hz). Before, the reverb always ran at its own defaults: mix 0.15, feedback 0.82, cutoff 2800 Hz. At Mysterious's defaults it is now mix 0.13, feedback 0.77, cutoff 2890 Hz: a little smaller and drier. Saved presets keep their values, so they sound different only through the reverb; the schema version is unchanged.
- Mysterious again (schema 2, 2026-12-22): its auto-wah was shut nearly all the time at normal playing levels. A drive now comes before the wah and sets the level it hears, a gate keyed from the clean input follows it, and the front runs in mono in one side of a split. The delay now comes before the flanger. Echo and Space reach the reverb as above. Sounds saved on schema 1 are invalid on it.
- Fly (schema 2, 2026-12-22): its auto-wah was held fully open nearly all the time at normal playing levels. A tone stack, flat, now turns the signal down before the wah (Sens) and a compressor at 1:1 turns it back up after. The wah's resonance is lower and has a control of its own (Wah Peak), and more dry signal is mixed in. What was called Sens, how far the wah opens, is now Range. Sounds saved on schema 1 are invalid on it.
- Streets: Delay 2 is a quarter note × Perc, so it moves with the tempo; tap tempo now changes it too. Perc shows as a ratio (1.07 by default, 510 ms at 125.5 BPM) rather than ms. In tempo mode K5 picks Delay 1's note instead of it being forced to 3/16, which is also K5's default position. In time mode Delay 1 plays Time alone, and K5 no longer changes it. Old presets are converted to sound as they did: within 0.3% of peak in the host tests, the difference being float rounding of the delay times compounded by feedback.
- Streets's Time row in tempo mode shows and edits the chain's Tempo, as a single delay's does.
- Streets again (schema 2, 2026-12-22): both echoes repeated many times and the second was about 20 ms early against a fan's measurements of the song (amnesta.net/edge_delay). The first echo, now a mod delay, is louder, slightly modulated and dies away sooner; the second comes once, at 1.125 beats; the slapback is much quieter; the default tempo is 128 BPM. Spread, 0 by default, moves the first echo to the right output and the second to the left. Each echo stands wet only in a parallel block of its own with no dry level, followed by a split block with two empty sides, whose levels work as a balance control: that way the guitar stays in both outputs. Sounds saved on schema 1 are invalid on it.
- A single delay in time mode with a note other than a quarter: the preset conversion keeps its time; turning K5 afterwards no longer changes it.

## Protocol

Protocol version 5 ([protocol](../protocol.md)) lets the app read chains: `EFFECT_LIST` flags an effect built from a chain record, and `GET_CHAIN` returns the record, the same bytes as in the configuration it came from. The app reads and edits a chain's controls as any effect's parameters. The same version added a length byte to each `EFFECT_DESCRIPTION` record, so later versions can add fields, and the clarifications DaisyControl asked for.

Uploading and storing configurations of chains, with their presets, is phase 7 ([roadmap](../../roadmap.md)).
