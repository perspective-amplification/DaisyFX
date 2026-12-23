# Configurations

Status: roadmap phase 7 (December 2026). In place: the configuration record (`core/config/`), the built-in default (`configs/default.json`, compiled into `effects/defaultconfiguration.h`), building the effect list from it at startup, with CPU limits and sound checks, and storing, uploading and downloading a configuration (protocol version 7), with fallback at startup, and reporting limits and costs to the app (protocol version 8). Its sounds start the pedal's [sound list](sounds.md) when none is stored. DaisyControl downloads, edits and uploads configurations. The plan is in the [roadmap](../../roadmap.md).

## Model

A configuration is what the pedal builds at startup: an ordered list of **chains**, and an ordered list of **sounds**. Each chain is built once, however many sounds use it.

| Part | Contents |
| --- | --- |
| Header | Format version, name |
| Chains | Each a **single effect**, by its type key (`delay`), or a **chain**, as a chain record ([chains](chains.md)) |
| Sounds | Each a chain key, a name (empty: the chain's), flags (`kSoundUseTempo`: apply its saved tempo when selected), the chain's schema version and the values that differ from its defaults, as (node, ID, value) |

- A single effect is built exactly as it was before configurations, with no chain around it: the same parameters, presets and cost.
- Keys are unique within a configuration. Sounds and the control protocol identify an effect by key, so they are unchanged; two differently set-up uses of one chain are two sounds.
- A sound is checked against the chain it names (`CheckSound()` in `sounds.cpp`). A sound with no values matches any schema version.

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

`configs/default.json` lists the 20 single effects and the 12 standard chains, in the order the built-in configuration gives them on the pedal (the single effects, with Parallel Delay among the delays; then chains for any song: Exciter, Wet/Dry/Wet, Ducked Ambience and Synth Lead; then those made for one: Streets, Fly, Mysterious, Sandman, Waterfall, How Soon and Slide Harmony; the owner's order, 2026-12-23), with one sound each at its defaults and a second flanger sound just before Sandman (asked for by the owner 2026-12-22). It uses 8 of the pool's 16 reverbs and 3 of its 8 slapbacks. A chain entry is `{"effect": key}` or `{"chain": {...}}` with the chain written out in full, so the file stands alone, as DaisyControl's files do; the standard chains' copies must match their files in the chain library DaisyChains, with their credits (`chainc.py` checks them against a DaisyChains checkout). `python tools/chains/chainc.py` compiles it into `effects/defaultconfiguration.h`; do not edit that header. The JSON format, with every field's default, range and record bytes, is specified in [chain and configuration JSON](chain-json.md).

The host tests (`tests/host/configtests.cpp`) decode the default, encode it back to the same bytes, build every chain from the real effects in the expected order, and check every sound against its chain. They also cover a configuration upload's pages with the list version, the last page's version being the one compared, a stale version refusing a configuration with sounds and not one without, and a short page being refused (protocol version 16). That nothing is written on `CHANGED` follows from the order in `AppLink::HandlePutConfiguration()` and needs checking on the pedal.

## Startup

`Perspective::LoadEffects()` hands the building to `EffectBuilder::Build()` (`pedal/effectbuilder.*`), which owns the effects and their costs. It first builds one of each effect type in turn, times it and deletes it (`MeasurePrimitiveCosts()`), so `GET_COSTS` can report every type's cost and `DESCRIBE_TYPE` its description whatever the configuration holds. It then builds the stored configuration if there is one, through `BuildConfiguration()`. If it cannot be built in full, it builds the copy stored before it, then the built-in one (below). For each:

1. Decodes the record. The built-in one cannot fail in a released build; if it did, the pedal would start with no effects and log the error. For a stored one, checks it fits (`ConfigurationFits()`, as for an upload).
2. Builds each chain in order (`PopulateEffects()`): a single effect through `CreatePrimitiveEffect()`, a chain through `CreateChain()`. An unknown effect or a chain record that does not decode is left out, with an error. A chain that decodes but cannot be built is listed, passes audio through and shows the fault. No more are built once less than 32 KB of heap is free.
3. Times each effect ([audio and effects](audio-and-effects.md#measuring-what-each-effect-costs)) and applies the CPU limits: a chain taking 70% of a block or more is logged as a warning. On the first startup after an upload (below) one at 85% or more (`limits::kRefusePerMille`) is left out, with an error. On any other startup, so for a configuration already accepted, after a fallback and for the built-in configuration, a chain is left out only at 92% or more (`limits::kKeepPerMille`, protocol version 18); one between the two is kept, with a warning that it is over the 85% it was checked against when uploaded. A chain's measurement varies by a point or two between startups, and before version 18 that could make a stored configuration unusable after a restart. Only the selected chain runs, so each is checked alone. The amp build's levels are 13% lower (57%, 72% and 79%, protocol version 23), leaving room for its cab's impulse response ([audio and effects](audio-and-effects.md#the-amp-builds-cab)). The thresholds are starting values, to be tuned on hardware; today's costliest built-in chain, Mysterious, takes 50% on the amp build (2026-12-22); as reworked it has not been measured on stereo, where the version before took 61%.
4. For a stored configuration: if any chain was left out (step 2 for heap, step 3 for CPU), deletes every effect it built, which releases their pooled buffers, and goes on to the next candidate. A chain that is built but cannot be set up does not count.
5. Counts each effect type's uses in the configuration it built, for `GET_COSTS`.
6. Checks each of the configuration's sounds against the built effects and logs any it could not apply, and why (`SoundCheckText()`). The sound list in use is checked too, as it loads ([sounds](sounds.md#startup)): a sound that does not fit its chain is invalid.

The effect list, and so the control protocol's effect indices and the chains New sound offers, is the configuration's chain order.

## Storing and uploading

The configuration is stored as one slot of the slot store ([storage](presets-and-storage.md)) at `0x7AF000`-`0x7CEFFF`: two copies of 16 sectors, so a record of up to 65,535 bytes (the built-in one is 10,176). A save writes the copy not in use and makes it current only once it reads back intact, so the copy before it stays: a cut save leaves the running configuration in place, and a configuration that cannot be built at startup falls back to the previous one (`SlotStore::LoadPrevious()`). A later upload writes over that previous copy.

`RESTORE_DEFAULTS` ([protocol](../protocol.md#restore_defaults-0x36), version 22) goes back to the built-in configuration: it writes a waiting settings change, marks the sound list and then the configuration deleted in the slot store, and restarts. A deleted configuration has no previous one (`PedalStore::LoadPreviousConfiguration()`), though its bytes stay in the other copy until the next upload. If deleting the configuration fails, the sound list is stored again, if one was stored.

The control app reads the running configuration with `GET_CONFIGURATION` and replaces it with `PUT_CONFIGURATION` ([protocol](../protocol.md#configuration)), in pages, collected in external RAM (`link::PagedUpload`). From protocol version 16 each page starts with the sound list version the app read (`PagedUpload::AcceptKeepingVersion()` keeps the last page's). Before storing an upload the pedal checks what it can without building: that it decodes, has chains, names only effects the firmware has, that its chain records decode, and that no effect is used more times than its pool holds (`PrimitiveInstanceLimit()`, the pool sizes in [audio and effects](audio-and-effects.md); the host tests check the table against the pools). It is refused with `BAD_STATE` in the tuner, in settings, with the sound menu open or with a restart pending. Then, if it has sounds, the last page's list version is compared with the sound list's (`ConfigurationReplacesChangedList()` in `sounds.cpp`): if the list has changed since the app read it, the pedal replies `CHANGED`, logs it and writes nothing, neither the configuration nor its sounds, so a configuration upload cannot overwrite sounds saved on the pedal. A configuration without sounds is not compared, but its pages still carry the version. Heap and CPU are checked when it is built, after the restart that follows the upload. Before that restart the pedal leaves a marker naming the slot copy it has just written (its sequence number), in memory that survives a reset but not a power cycle; the first startup reads and clears it, and applies the refuse level only to the copy it names (step 3 above). A power cut between storing and restarting leaves no marker, so that first startup applies the keep level. A configuration with sounds replaces the sound list when it is stored; one without leaves the list alone, storing it first if it is not stored, as does a fallback at startup. Its sounds' values are not checked on upload, since their chains are not built until the restart: from protocol version 15 a sound whose values do not fit its chain at the same schema version is kept, is invalid at startup and is logged ([sounds](sounds.md#startup)); before, it was played with whatever its values did.

The download is the running configuration with the pedal's current sounds, so a file DaisyControl keeps includes changes made on the pedal. Sounds on chains the configuration does not have cannot be part of a configuration and are left out.

The app can ask for the limits first (`GET_LIMITS` and `GET_COSTS`, [protocol](../protocol.md#limits)): the record sizes, each effect type's pool size, heap and CPU cost, and each built chain's. It can warn while a configuration is edited; the checks above still decide.

`python tools/chains/chainc.py --config file.json --out file.bin` compiles a configuration written as `configs/default.json` is into a record file, and the test page (`tools/link-test`) uploads and downloads them. Its upload reads the list version (the first page of `GET_SOUNDS`) before asking to confirm and sends it on every page; a save on the pedal while the question is open gets `CHANGED`, which it reports. Uploading a configuration with sounds replaces the stored sound list with them, as above. At startup, the configuration's sounds are used only when the pedal has no stored sound list ([sounds](sounds.md#startup)): a stored list always wins, also after a fallback to the previous or built-in configuration.
