# Configurations

Status: roadmap phase 7, in progress (December 2026). In place: the configuration record (`core/config/`), the built-in default (`configs/default.json`, compiled into `effects/defaultconfiguration.h`), and building the effect list from it at startup, with CPU limits and sound checks. Its sounds start the pedal's [sound list](sounds.md) when none is stored. Not yet: storing or uploading a configuration, and downloading one. The plan is in the [roadmap](../../roadmap.md).

## Model

A configuration is what the pedal builds at startup: an ordered list of **chains**, and an ordered list of **sounds**. Each chain is built once, however many sounds use it.

| Part | Contents |
| --- | --- |
| Header | Format version, name |
| Chains | Each a **single effect**, by its type key (`delay`), or a **chain**, as a chain record ([chains](chains.md)) |
| Sounds | Each a chain key, a name (empty: the chain's), flags (`kSoundUseTempo`: apply its saved tempo when selected), the chain's schema version and the values that differ from its defaults, as (node, ID, value) |

- A single effect is built exactly as it was before configurations, with no chain around it: the same parameters, presets and cost.
- Keys are unique within a configuration. Presets and the control protocol identify an effect by key, so they are unchanged; two differently set-up uses of one chain are two sounds.
- A sound is a preset record with flags and is checked the same way (`CheckSound()` in `preset.cpp`). A sound with no values matches any schema version.

Limits: 48 chains, 64 sounds, 64 values a sound. The record's format version (`config::kFormat`) is bumped when a change would let an older configuration decode but behave wrongly, so the check refuses it.

## Record

Little-endian. A string is a length byte and that many characters, with no NUL.

| Field | Type |
| --- | --- |
| Format | u8, 1 |
| Name | string, up to 23 printable ASCII characters |
| Chain count | u8 |
| Each chain | u8 kind (0 effect, 1 chain), string key (a-z, 0-9, _), and for a chain a u16 length and the chain record |
| Sound count | u8 |
| Each sound | string chain key, string name, u8 flags, u16 schema version, u8 value count, then per value u8 node, u8 ID, f32 value |

`config::Decode()` checks the record without knowing the effects: the format, strings, counts, that keys are unique, that each chain record decodes and carries its entry's key, that each sound names a chain in the configuration, and that values are finite and not repeated. The chain entries point into the decoded buffer, which must outlive them; the built-in record is a constant.

## Built-in default

`configs/default.json` lists the 17 single effects and the 5 factory chains in the order the pedal has always listed them, with one sound each at its defaults. A chain entry is `{"effect": key}`, `{"chain": key}` for a factory chain in `chains/`, or `{"chain": {...}}` with the chain written out, as DaisyControl's files will have it so each stands alone. `python tools/chains/chainc.py` compiles it, with the factory chains inlined, into `effects/defaultconfiguration.h`; do not edit that header. The JSON format is described at the top of the converter.

The host tests (`tests/host/configtests.cpp`) decode the default, encode it back to the same bytes, build every chain from the real effects in the expected order, and check every sound against its chain.

## Startup

`Perspective::LoadEffects()`:

1. Decodes the built-in record. It cannot fail in a released build; if it did, the pedal would start with no effects and log the error.
2. Builds each chain in order (`PopulateEffects()`): a single effect through `CreatePrimitiveEffect()`, a chain through `CreateChain()`. An unknown effect or a chain record that does not decode is left out, with an error. A chain that decodes but cannot be built is listed, passes audio through and shows the fault. No more are built once less than 32 KB of heap is free.
3. Times each effect ([audio and effects](audio-and-effects.md#measuring-what-each-effect-costs)) and applies the CPU limits: a chain taking 70% of a block or more is logged as a warning; one at 85% or more is left out, with an error. Only the selected chain runs, so each is checked alone. The thresholds are starting values, to be tuned on hardware; today's costliest chain, Mysterious, takes 60%.
4. Checks each sound against the built effects and logs any it could not apply.

The effect list, and so the control protocol's effect indices and the chains New sound offers, is the configuration's chain order. The configuration's sounds are used only when the pedal has no stored sound list ([sounds](sounds.md#startup)).
