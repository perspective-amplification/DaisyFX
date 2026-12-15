# Perspective roadmap

Development priorities. The USB control section is the agreed direction; the sections after it are suggestions from the 9 November 2026 source review, not approved work. Nothing here is a scheduled commitment. The current pedal is functional; preserve its sounds and controls while addressing specific needs.

## USB control and configurable chains

Agreed direction (December 2026). Phases 1 to 5 are done; each item says what has been checked on hardware. Checking the amp build is parked: its split of processing (FX loop on channel 0, cab simulator on channel 1) is largely independent of the effect code, and no amp hardware is available at present. Each phase still lists it as not yet checked.

### Goal

- A browser app, published with GitHub Pages, that talks to the pedal over USB serial (Web Serial).
- Show and select the current effect, whether a single effect or a nested chain, and edit its parameters.
- Create chains by drag and drop, and keep complete pedal configurations (chains and sounds) as files in the app. The app uploads a configuration; the pedal restarts and builds it.
- The firmware keeps the primitive effects and series/parallel routing; which chains a pedal offers is set by its configuration, not the firmware.
- Update firmware from the app, without build tools.

Targets: Chrome or Edge on Windows first, then Android tablets.

Not planned: Apple devices, USB MIDI or DAW control. Generating C++ from a chain is a possible later addition.

Keep the message format independent of the transport.

The app lives in its own repository, DaisyControl. This repository holds the firmware side of the protocol.

### Project structure

The target is three projects:

| Project | Contents |
| --- | --- |
| Core (C++ library) | Hardware layer, input events, parameters, `Effect` base classes and primitive effects, series/parallel routing, link layer and logger, message handlers, preset and chain storage, and the description format. Also the protocol specification. |
| FX (this repository) | The pedal application (`application.cpp`, `Perspective`), factory chains and macro mapping. Uses Core as a submodule. |
| Control (DaisyControl) | The web app. |

- The protocol is specified in a language-neutral document (message types, framing, protocol version, description schema), because Control cannot share C++ headers. Both firmware and app follow the document. Control states which protocol versions it supports, and each firmware reports its version.
- Core does not pin its own libDaisy or DaisySP. Each firmware project supplies them, so two firmwares cannot end up with conflicting versions.
- The amp build stays a `PLATFORM=amp` variant of FX while it tracks the pedal closely. It can become its own project on Core if it diverges.

Do not split yet: during phases 1-4 the interfaces change often, and three repositories would turn each change into three commits. Meanwhile:

- [ ] Put new shared code in a self-contained `core/` folder that does not depend on `Perspective` or the application.
- [x] Write the protocol specification in `docs/` so app work can start in DaisyControl in parallel.
- [ ] Extract Core once phase 6 has settled the chain and description interfaces, or when a second firmware project starts, whichever comes first. The protocol settled with phase 5, but chains will still change the interfaces Core would hold.

### Phases

Use a short-lived branch for each phase and merge it once it works on hardware. The tag `pre-usb-control` marks the starting point.

#### 1. USB serial link (`usb-control`)

- [x] Define message framing, a protocol version and error replies, in the protocol specification.
- [x] Report firmware version and platform (stereo or amp).
- [x] Restart into the Daisy bootloader on request (see `System::ResetToBootloader` in libDaisy).
- [x] Add a link layer (framing, TX queue, receive) as the only writer to the port, and a levelled logger that sends `log` messages through it. Buffer startup messages until the app connects.
- [x] Add a minimal test page, served from `localhost`.
- [ ] Check physical access to the USB socket, and how USB power interacts with the pedal supply.

Done when the page connects, reads the version and puts the pedal into bootloader mode, with audio unaffected. Checked on stereo hardware (December 2026): connect and version, startup logs, ping, log level, bootloader entry and recovery, and audio and controls unaffected while connected, during a preset save and after closing the page. Still to check: USB socket access and power. The amp build's hardware check is deferred; do it before relying on the link with the amp.

#### 2. Firmware update from the app

- [x] Prove DFU from the browser (WebUSB), including any Windows driver step. Implemented in `tools/link-test` and documented in `docs/firmware-update.md`. Checked on stereo hardware (December 2026): update from the page works, presets survive, and recovery works (unplug USB and the supply, then reconnect USB). Not yet checked: the documented Windows driver step on a fresh computer, and the amp build.
- [x] Publish versioned binaries for both platforms where the app can fetch them. Pushing a `v*` tag builds both platforms, creates the GitHub release and publishes the Pages site (landing page, `firmware/index.json`, binaries and the update page). First published as v0.1.0 (December 2026). Not yet checked: updating a pedal from the published Pages copy of the update page.
- [x] Refuse or warn on the wrong platform; document recovery from a failed update (recovery checked on stereo hardware).
- [x] Check that the display fonts' licence allows distributing binaries (body font moved to Liberation Sans 2.x; notices ship with each release).

Installing the bootloader on a blank Seed stays a separate step.

#### 3. Stable identifiers and effect description

- [x] Give effects and parameters stable IDs, with schema versions. Effects have type keys (`delay`, `sandman`) and parameters IDs given to `AddParameter()`; presets store keys and IDs, so adding a parameter no longer clears presets.
- [x] Clear existing presets when the layout changes (bump `kPresetVersion`); no migration is needed. Firmware that finds another layout version starts with the factory presets in RAM and leaves flash alone; the old presets are overwritten by the first save.
- [x] Describe the loaded effect as a tree, with each parameter's name, type, range and value. Design it with chains in mind. Read-only messages `GET_STATE`, `LIST_EFFECTS`, `DESCRIBE_EFFECT` and `GET_VALUES` (protocol version 2), shown on the test page. Compound children are nodes with derived parameters.

Covered by host tests (`tests/host/describetests.cpp`). Checked on stereo hardware (December 2026): saving and loading presets, audio unaffected, presets kept when the same firmware is flashed again, and presets saved on v0.1.0 replaced by the factory presets after updating, and the effect messages on the test page for single effects and compounds. Not yet checked: the amp build.

#### 4. Show, select and edit (`live-edit`)

- [x] Keep app and pedal in step in both directions. Protocol version 3: `SET_PARAMETER` (top-level parameters, effect mode), `SELECT_EFFECT`, `SET_BYPASS`, `LOAD_PRESET`, and after `SUBSCRIBE` the pedal sends `STATE` and `VALUES_CHANGED` as things change. Shown on the test page under Live editing.
- [x] Apply changes outside the audio callback, with a safe handoff to it. Edits from any source go through `UpdateCurrentEffect()`, which holds interrupts off while `Update()` runs. Measured on stereo hardware first: every `Update()` takes 12 µs or less against a 1 ms block (the heaviest callback, Mysterious, about 650 µs). Wah's `Update()` redrew the display (40 ms); redraws are now deferred until `Update()` returns. Tap tempo, metronome and effect transitions are not yet held.
- [x] Knob pickup: a physical knob takes over only when moved to or through the current value. Knobs 1-6, for every knob-bound parameter, re-armed when the app changes a knob's parameter.

Covered by host tests (`tests/host/edittests.cpp`). Checked on stereo hardware (December 2026): `Update()` timings for every effect, then with the interrupt hold and deferred redraws: wah's `Update()` at 5 µs, its display following the expression pedal, and clean audio while sweeping wah and turning knobs on heavy effects; live editing from the test page, and knob pickup. Not yet checked: the amp build.

#### 5. Preset backup and restore

- [x] Read and write presets from the app, with validation. Protocol version 4: `GET_PRESET`, `PUT_PRESET`, `DELETE_PRESET`; the pedal checks every value against the effect and writes before replying. The test page backs all slots up to a JSON file and restores from one.
- [x] Plan storage for chains, deeper parameter edits and more than 16 parameters. The top 512 KiB of QSPI is reserved; each preset slot has two sectors with a CRC and sequence number, so an interrupted save loses only that save. Records hold up to 64 values, each with a node for parameters below the top level. Presets in the previous format are migrated once.

Covered by host tests (`tests/host/storagetests.cpp`). Checked on stereo hardware (December 2026): presets saved on v0.3.0 migrated on the first start of the new firmware; saving, overwriting and deleting from the pedal, kept after a restart; backup to a file and restore from it on the test page, with a hand-edited out-of-range value refused; presets kept when the same firmware is flashed again. Not yet checked: the amp build.

#### 6. Chain description format (`chain-format`)

This can start before the app, using a description compiled into the firmware. Design agreed in December 2026: [docs/design/chains.md](docs/design/chains.md).

- [x] Series and parallel blocks over primitive effects, nested, with block options (dry level, branch gain, wet only) as parameters. No chain-specific classes.
- [x] Fixed child settings; exposed controls with name, range, default and binding.
- [x] One control to many parameters, with scale and offset (including inversion) or a reciprocal, optionally conditional on an enum control.
- [x] One tempo per chain, followed only by effects in Tempo mode; tempo effects get Mode, Note, Ratio, Time and Tempo parameters, and tap tempo writes the chain's tempo.
- [x] Make everything a compound sets an ordinary parameter (for example the reverb setters).
- [x] Forward display feedback generically (for example the drive envelope).
- [x] One chain record format, with factory chains written as JSON and converted to a checked-in header.
- [x] Protocol version 5: `GET_CHAIN`, record lengths in `EFFECT_DESCRIPTION`, and the clarifications DaisyControl asked for. Host-tested; checked on stereo hardware from the test page (December 2026).
- [x] Convert one at a time: Sandman, Fly, Mysterious, Parallel Delay, Streets. Older presets were converted where a parameter changed meaning, until presets were removed. Each was host-tested sample for sample against the C++ compound it replaced; Mysterious, Sandman's gate and Streets changed by design (chains.md).
- [x] A/B each chain by ear against `pre-usb-control`: accepted on stereo hardware (December 2026), with the protocol version 5 messages and live editing on the test page. Not yet checked: the amp build.
- [x] Delete the C++ compounds once their chains are accepted by ear.
- [x] Drop `E1`/`E2` labels from effect parameter names: the encoders select and edit any parameter.

#### 7. Configurations

A pedal holds one configuration: its chains, and an ordered list of sounds. A sound is a chain with the values to apply to it, and the list of sounds is what the footswitches step through: the set list. Effect mode and preset mode merge into this one list; a sound that leaves every value at its default is today's effect, one with values today's preset. Each chain is built once, however many sounds use it, so two sounds on one chain cost a few hundred bytes and switch between them with delay and reverb tails carrying over. DaisyControl owns configurations as files and uploads one as a whole, so several complete setups can be kept on a PC. Single effects are one-effect chains, so the firmware no longer decides which effects are offered; the five compounds become an example configuration. Decided in December 2026:

- Chains are set up before playing: an upload is followed by a restart, which builds the configuration. Switching between sounds never builds or clears anything (see the buffer item below), since a song can change tone mid-way.
- Sounds are part of the configuration. A configuration with sounds replaces the pedal's sounds; one without leaves them as they are. The chains and the sound list are stored separately: only the app changes chains, while both the app and the pedal change sounds, so a save on the pedal writes only the sound list.
- The tempo carries over when switching sounds, so it is tapped once per song. A sound applies its saved tempo only if it is marked to (for example a song's first sound, set in the app).
- Before v1.0.0, a configuration, sounds included, need not survive a firmware update. From v1.0.0 an update keeps the stored sounds, configuration and settings, and a stored format changes only with a migration ([storage compatibility rules](docs/design/presets-and-storage.md#compatibility-rules)); what follows was the rule before. Updating is a deliberate step, and DaisyControl rebuilds or migrates configurations from its files and uploads them again. A stored configuration the new firmware can still build is kept, so development builds do not clear it; one it cannot build is replaced by the built-in default. If a change would let an old configuration build but behave wrongly, bump the configuration format version so the check refuses it.

- [x] Drag and drop editor that works with mouse and touch (DaisyControl). Done in DaisyControl's chain editor (its phases 7d, 7e and 8c: nodes, effect types and controls dragged by mouse, pen or finger, with keyboard alternatives).
- [x] Sounds on the pedal (see below), replacing effect mode, preset mode and the 16 preset slots. Presets saved before it were converted to sounds once. Done ([sounds](docs/design/sounds.md)). Presets, their conversion and the preset-era parameter conversions were removed in December 2026, once no pedal had presets left to convert. Decided in December 2026: the list is one record of up to 64 sounds at `0x7CF000`, stored in slots of eight sectors a copy that erase only what a save needs; a sound saves every parameter; converted presets come first, ahead of the configuration's sounds, leaving out any at its chain's defaults, and the preset slots are left as they were; the pedal always starts at sound 1; an invalid sound passes audio through dry rather than muting. Until protocol version 6 the preset messages are refused and `STATE` reports the sound's position in the preset slot byte.
- [x] Sounds in the control app: protocol version 6 reads the sound list in pages, replaces it whole and selects a sound; `STATE` reports the sound and whether it differs from the saved values. The test page follows; DaisyControl in its own repository. Done in the firmware and test page ([protocol](docs/protocol.md#sounds)), and in DaisyControl from its phase 6. Decided in December 2026: pages of the list record, as `GET_CHAIN`, so the configuration upload can reuse the staging; an uploaded sound on a chain not built, or with another schema, is kept as invalid; `SAVE_SOUND` saves the current sound from the app; `STATE` gains the sound count and an edited flag at the end.
- [x] A built-in default configuration: today's single effects and the five factory chains, each with one sound at its defaults, used when no valid configuration is stored. DaisyControl offers the same file as a starting point. Factory chains stay as JSON in the repository. Done ([configurations](docs/design/configurations.md)): the pedal builds its effect list from it. Decided in December 2026: a single effect is a bare primitive by type key, not a one-effect chain; the default keeps today's full list; up to 64 sounds; the repository's file refers to factory chains by key, DaisyControl's files write chains out.
- [x] Upload a configuration in pages into a second copy in flash, check it, then switch to it and restart once. An interrupted or refused upload leaves the previous configuration working. Done ([configurations](docs/design/configurations.md#storing-and-uploading), protocol version 7); DaisyControl not yet. Decided in December 2026: stored as one slot of two 16-sector copies at `0x7AF000`, the copy not in use keeping the previous configuration; checked before storing for what needs no building (effects known, chain records, instances within each pool), heap and CPU at startup; a stored configuration that cannot be built in full falls back to the previous copy, then the built-in one, without erasing anything; a configuration with sounds replaces the sound list when uploaded; the pedal restarts by itself after replying.
- [x] Download the current configuration, with its sounds, so changes made on the pedal can be kept in a file. Done: the running configuration with the pedal's sounds, and which configuration is running.
- [x] Allow the same effect more than once in a chain, with at least 3 delays. Already worked: nodes are addressed by position, not type, and Parallel Delay and Streets have two delays each. Checked in December 2026 by a host test (`TestThreeDelays()` in `tests/host/configtests.cpp`: three sets of buffers, independent times, echoes at 10, 20 and 30 ms, a sound keeping each time) and an example to upload, `configs/examples/three-delays.json`. Up to 32 delays in a configuration, the pool's size.
- [x] Size the delay pool from the memory budget: 32 stereo pairs of 2 s (768 KB each, 24.6 MB in all), the longest time a Time control sets. Tempo mode is capped at 2 s too; it could ask for up to 8 s (30 BPM, a half note, ratio 2), which the 4 s lines cut silently at 4 s. The mod delay also drops to 2 s lines, as its modulated time was already clamped to 2 s. The build uses 30.7 MB of the 64 MB of SDRAM, leaving room for more reverbs or a larger pool.
- [x] Give every effect instance its own buffers from startup, so switching sets up nothing: the reverb, 12-string, slapback and mod delay as well as the delays. Measured (December 2026, [architecture](docs/design/architecture.md#ownership-and-shared-state)): most switches pass audio dry for under 25 us, but the reverb's and 12-string's clear on selection take 0.4 and 1.3 ms, and Mysterious 1.7 ms. Claiming delay buffers on selection instead was rejected: clearing a 1.5 MB pair would take several milliseconds. Done with provisional pool sizes ([audio and effects](docs/design/audio-and-effects.md)); measured again on stereo hardware, reverb and 12-string now switch in 1 us and Mysterious in 11 us.
- [x] Report limits clearly and fall back safely: a configuration that does not fit is refused and the previous one kept; a chain that cannot be built is listed as invalid and passes audio through. Done with protocol versions 7 and 8.
- [x] After a firmware update, check the stored configuration and fall back to the built-in default if it cannot be built; DaisyControl offers to upload it again. Done in the firmware, falling back to the previous stored copy first; `GET_CONFIGURATION` reports the fallback. DaisyControl not yet.
- [x] Report the limits to the app (`GET_LIMITS`: pool sizes, free heap, each chain's measured cost) so DaisyControl can warn while editing; the pedal already refuses an upload over a pool's size. Done in the firmware (protocol version 8, [protocol](docs/protocol.md#limits)): `GET_LIMITS` and `GET_COSTS`, with every effect type measured at startup. DaisyControl not yet.
- [x] Edit child parameters from the app: those no mapping or fixed value sets as ordinary parameters saved in sounds; fixed values and mapped parameters by editing the chain. Done in the firmware (protocol version 9, [chains](docs/design/chains.md#inner-parameters)); DaisyControl not yet. Decided in December 2026: tap tempo's targets are not editable either; sounds save inner values only where changed; applying a sound resets the rest to their defaults; the pedal's controls do not show them; an edit that renumbers nodes bumps the chain's schema version.
- [x] Let a chain give an editable inner parameter a starting value other than its effect's default, without locking it as a fixed value does. Done in the firmware (chain record format 2, protocol version 10, [chains](docs/design/chains.md#inner-parameters)); DaisyControl not yet. Decided in December 2026: the starting value becomes the parameter's default in that chain, so sounds and the app follow it; a chain without starting values stays format 1; the factory chains do not use them.
- [x] Describe any effect type by key for the chain editor, whatever the configuration holds, and specify the JSON form of chains and configurations so DaisyControl writes the same records as `chainc.py`. Done in the firmware (protocol version 12, `DESCRIBE_TYPE`, [protocol](docs/protocol.md#describe_type-0x1a-and-type_description-0x9b); [chain and configuration JSON](docs/design/chain-json.md)); DaisyControl not yet. Decided in December 2026: each type's records are captured at startup, as it is measured for `GET_COSTS`, rather than defined statically or built on request, so a request claims no pool and does not touch audio.
- [x] Decouple the app from platform names and settle what the pedal's controls can drive. Done in the firmware and test page (protocol version 13, [protocol](docs/protocol.md#info-0x81), [controls](docs/design/controls-and-parameters.md)); DaisyControl not yet. Decided in December 2026: `INFO` reports the knob, encoder, footswitch and display row counts; controls are numbered from 0 in the protocol and from 1 for people (K1-K6, E1/E2, B1-B4); an effect's parameters are on a knob, the expression pedal (binding 4, control 0, as the wah's sweep) or none, and a chain's controls on a knob or none, as encoder 1 selects and encoder 2 edits, and encoder 2's push works the selected time parameter's mode toggle; footswitches are never bound; two parameters may share a knob, each with its own pickup. Then, before v0.6.0: `STATE` gives the selected row, whether encoder 2 is editing it and the knobs waiting for pickup; `INFO`'s display rows are 8, those above the status line, which is always shown, and a parameter past them is hidden (a chain refuses one on such a row).
- [x] Report the macro-role-to-knob pairing to the app, so it takes nothing from the firmware's conventions. Done in the firmware and test page (protocol version 14, [protocol](docs/protocol.md#info-0x81)); DaisyControl not yet. Decided in December 2026: `INFO` ends with the role count (5) and the knob for each role from mix to subdivision (K1-K5), 255 for a role with no knob.
- [x] Keep the app from overwriting sounds changed on the pedal, and let it follow the sound menu. Done in the firmware and test page (protocol version 15, [protocol](docs/protocol.md#sounds), [sounds](docs/design/sounds.md)); DaisyControl too (its phase 10b). Released as v0.8.0 (2026-12-13); checked on a stereo pedal by the owner (DaisyControl's hardware-check section 13), not on the amp build. Decided in December 2026: each `PUT_SOUNDS` page names the list version it replaces and a changed list gets `CHANGED`, with no way to skip the check; `STATE` flag bit 6 says the sound menu is open; a sound whose values do not fit its chain at the same schema version (only a configuration can store one) is invalid at startup and logged.
- [x] Keep a configuration upload from overwriting sounds changed on the pedal (protocol version 16, planned 2026-12-13 with DaisyControl's phase 11; decided by the owner). Done in the firmware and test page ([protocol](docs/protocol.md#put_configuration-0x35), [configurations](docs/design/configurations.md#storing-and-uploading)). Decided: every `PUT_CONFIGURATION` page starts with the sound list version the app read; when the last page arrives and the configuration has sounds, a list that has changed gets `CHANGED` and nothing is written, the configuration included. The list version starts at a different value at each start-up, from `daisy::Random::GetValue()` (a fixed start if it returns 0), so a version read before a restart cannot match the list after it; the document says so. Host tests and the test page in step. Checked on a stereo pedal by the owner on 2026-12-13 (DaisyControl hardware-check section 14, with a build of these uncommitted changes); the amp build not checked.

##### Sounds on the pedal

- Playing: switches 1 and 2 step to the next and previous sound. The title shows the position and name (`3/12 Sandman solo`). Knobs and encoders change the current sound live; the title gains `*` once it differs from the saved values. Unsaved changes are dropped when leaving the sound, as two sounds can share a chain.
- Holding switch 1 (no longer needed to enter preset mode) opens the sound menu. Encoder 2 turns through the items and encoder 1's push confirms; holding switch 1 again leaves without changing anything. Switch 2 hold (tuner), switches 3 and 4 and the settings menu are unchanged.

| Item | Action |
| --- | --- |
| Save | Store the current values into this sound |
| Save as new | Insert a copy after this one with the current values, named for example `Sandman 2` |
| New sound | Turn encoder 2 to pick any chain in the configuration, push to insert a sound after this one with its defaults |
| Move | Encoder 2 moves this sound up and down the list, shown live; push to drop it |
| Revert | Restore the saved values |
| Delete | Push again to confirm; the last sound cannot be deleted |

- Names and chains are edited in the app: new sounds are named automatically, and the pedal arranges and tunes sounds but does not change what a chain is made of. Every chain gets one default sound when the app adds it; New sound on the pedal can use any chain in the configuration.
- A sound is up to about 430 bytes; the list is stored with two copies and a CRC, as presets are, so an interrupted save loses only that save.
- A long press of switch 1 opens the menu instead of moving on, as entering preset mode does today. The menu changes nothing until confirmed; a lock setting can be added if it causes trouble at gigs.

##### Capacity limits

Every effect of every chain is built at startup, so the heap and external RAM must hold the whole configuration at once; CPU is per chain, since only the selected chain runs. The pedal reports a cost table and its limits; the app totals them and warns before upload. The firmware checks again when building. The open items below are measured on both builds by the owner with the [measurement check](docs/measurement-check.md) (written 2026-12-14).

- [x] Maximum instances per effect type, reported to the app (`GET_COSTS`). Today each instance has its own buffers: up to 32 delays, 4 reverbs, 4 12-strings, 4 slapbacks and 2 mod delays.
- [ ] External RAM and heap bytes per instance, tracked separately. Check heap headroom (the linker script suggests 256 KB; each chorus holds about 64 KB). Logged as `Cost:` lines at Debug, and measured on stereo hardware ([audio and effects](docs/design/audio-and-effects.md)): the heap is nearly full, 244 of 256 KB, with 66 KB in the chorus, 33 KB in the 12-string and 17 KB in the flanger. Their buffers have moved to external RAM, freeing 160 KB (171 KB now free), and no more effects are built once less than 32 KB of heap is free. Measured again on stereo with v1.0.0 (2026-12-14, measurement check step 1): 97 KB of heap in use, 158 KB free, the effects 55 KB of it and 7944 KB of external RAM; with the protocol version 18 build, 95 KB and 160 KB, the effects unchanged, and the fullest configuration as before. With every pool full (step 4, `configs/examples/full-pools.json`): 139 KB in use, 116 KB free (84 KB above the reserve), the effects 103 KB and 29845 KB of external RAM; the pools now limit a configuration before the heap does. The amp build is still to measure.
- [ ] CPU cost per effect at its most demanding settings, measured for both builds. Timed at startup on silence, at defaults and with every parameter at its maximum, and logged with the `Cost:` lines. Measured on stereo hardware: Mysterious 59% of a block, the phaser at maximum 31%, everything else under 30%. Not yet measured on the amp build. Measured again on stereo with v1.0.0 (2026-12-14, measurement check step 1): within 1% of the earlier figures, Mysterious 61%. In play (step 2) the callback's longest run was up to about 10% above the silent timing: Mysterious 674 us (67%). With the protocol version 18 build, the heaviest about a point higher (Mysterious 62-63%), and the load ladder's chains 15 to 18 us higher ([audio and effects](docs/design/audio-and-effects.md)).
- [ ] Starting thresholds, to be tuned on hardware: warn at 70% CPU, refuse at 85% (from v1.1.0, on the first startup after an upload; keep at 92% otherwise). Applied at startup to each chain's measured time; not yet tuned. On stereo (2026-12-14, measurement check step 3), play added about 40 us (4%) to each heavy chain's measured time, up to 867 us for one measured at 82%, so 85% leaves about 10% of the block in play; with the protocol version 18 build, 880 us for one measured at 84%, play adding about 40 us again. The amp build is still to measure.
- [x] No chains named by key: every chain is written out in its configuration (asked for by the owner 2026-12-14, after DaisyControl could not upload `configs/default.json` to a pedal running another configuration, as the file named its chains only by key). There are no factory chains the pedal or a tool knows by key: the five standard chains are files in `chains/` that go into any configuration like a chain of the user's own (DaisyControl v1.2.0: Add chain from file). `configs/default.json`, `configs/examples/small.json` and `too-many-reverbs.json` write their chains out; `chainc.py` refuses `{"chain": key}` and checks that the built-in configuration's standard chains match their files. Checked: `chainc.py --check` passes with `effects/defaultconfiguration.h` byte-for-byte unchanged, and both examples compile to the same bytes as before; a by-key file and a changed copy of Fly in `default.json` are refused. The firmware is unchanged.
- [x] A configuration the pedal has accepted can be refused on a later boot. Seen on stereo, 2026-12-14 ([measurement check](docs/measurement-check.md) step 3): a chain measured at 83% on v1.0.0 measured 85% on a later boot of a test build (and another chain 75% then 76%), so the pedal refused the stored configuration, found the copy before it was the same, and went back to the built-in one, with every sound invalid. Whether the variation is between boots or between builds (code layout in the cached external flash) is not yet known. To decide: for example, refuse at 85% only when a configuration is first built after an upload and only warn on later boots, or leave a margin; either changes what the protocol document says about refusing chains, so it is written there first. Decided 2026-12-14 (the owner agreed the proposal): refuse at 85% only on the first startup after an upload, told by a marker left before the restart that survives a reset but not a power cycle, and on every other startup leave out a chain only at a keep level of 92%, with a warning between; protocol version 18, `LIMITS` ending with the keep level. Written into the protocol and [configurations](docs/design/configurations.md#startup). Done in the firmware and test page (protocol version 18): `limits::kKeepPerMille`, `LIMITS` ending with it, `EffectBuilder` choosing the level per copy, and the marker (`core/config/uploadmarker.h`) in the last 12 bytes of the STM32's backup SRAM (`pedal/uploadmarkerram.h`), the memory libDaisy keeps the bootloader's `boot_info` in across a reset, chosen over a RAM word because the Daisy bootloader runs and copies the firmware into RAM on every reset, and over an RTC backup register because the backup SRAM is already mapped uncached for this use; it has a check word, so power-up contents are not taken for a marker. Checked by host tests (the level for the copy the marker names, without a marker, a marker naming another copy, the fallback to the copy before and the built-in configuration; the warning between 85% and 92%; `LIMITS`) and both builds. On the stereo pedal, 2026-12-14, build v1.0.0-13-g1214bd7 ([measurement check](docs/measurement-check.md) step 6): after uploading the default configuration the next startup logged `Configuration: first startup after an upload (copy 21)`, so the marker survives the restart through the bootloader; after unplugging and plugging back in, the startup logged no such line and built the stored configuration. The keep band itself (a chain kept between 85% and 92%) is not checked on a pedal, as no chain can be made to land there on purpose; the host tests cover it. In the stereo run, load_77 measured 84% both on the first startup after its upload and on one after a power cycle, so neither level was reached; the measurements moved by at most 2 us between those startups. Not yet on the amp. Released in v1.1.0 (2026-12-14); DaisyControl reads the keep level from v1.3.0, released the same day. The keep level, set from stereo's figures, is to be checked against the amp build's with the other thresholds. Considered and not taken: a margin on one level (it only moves the band where the result flips), a flag in flash (a write at startup and a stored format change needing a migration), no refusal at startup, and refusing in the app (the pedal measures by building).

##### Controls

Controls have two layers. The app can edit every parameter in a chain. The pedal exposes a chosen subset: knobs 1-5 keep the Mix, Depth, Rate, Feedback and Subdivision roles; knob 6 takes what matters most for the chain, and the encoders select and edit any parameter on the display (protocol version 13). The app proposes a mapping and the user can change it. Deeper edits are saved with the chain or sound.

- [x] Scroll the parameter rows, so an effect is not limited to the eight on the display, with the status line always visible (protocol version 17, planned 2026-12-13 with DaisyControl's phase 12, before v1.0.0; decided by the owner). Done in the firmware and test page ([protocol](docs/protocol.md#display-rows), [controls](docs/design/controls-and-parameters.md#scrolling-the-parameter-rows)); checked by host tests (row order, the view, the scroll bar's geometry, `INFO`, `STATE`, row limits in effects and chains) and both builds; on a pedal in DaisyControl's hardware-check section 15 (stereo) and section 16 (both builds, passed for the owner, reported 2026-12-14). Planned: up to 32 rows (`INFO`'s row limit), the view following E1's selection with the first row in `STATE`, E1 in row order skipping empty rows, and a thin scroll bar at the right edge when rows lie past the view. With it the preset messages (`0x23`, `0x30`-`0x32`, `0xA0`) are retired: `UNKNOWN_TYPE`, numbers reserved.
- [x] Compatibility from v1.0.0 (planned 2026-12-13 with DaisyControl's phase 13a; decided by the owner): the rules are in the [protocol's compatibility section](docs/protocol.md#from-daisyfx-v100), [firmware update](docs/firmware-update.md#stored-data) and the [storage compatibility rules](docs/design/presets-and-storage.md#compatibility-rules). In the firmware: `INFO` ends with the oldest app protocol version the firmware works with (17), after the row limit, with no version change; the test page shows it. Done in the firmware (`kOldestAppVersion` in `core/link/protocol.h`) and test page; checked by host tests (`INFO`'s length and the field, and the earlier fields read by length as before), and on both builds in DaisyControl's hardware-check section 16 (passed for the owner, reported 2026-12-14). Released in v1.0.0 (tagged 2026-12-14 on 5e0a787).

#### 8. Android tablets and offline use

- [ ] Test wired Web Serial on the target tablet; add a WebUSB connection if needed. DaisyControl's phase 9a (its hardware-check section 11), waiting for the next hardware version with USB-C; 9b is the WebUSB connection, if needed.
- [x] Touch-sized controls; installable, cached app. Done in DaisyControl's phases 9c and 9d; installing, offline use and the offer of a newer version passed its hardware-check section 12 (2026-12-14).
- [ ] Test firmware update on a tablet separately. Step 5 of DaisyControl's hardware-check section 11, with the tablet trial.

### Decisions

- The web app lives in its own repository, DaisyControl.
- Stored data is migrated when its format changes, or deliberately reset where nothing needs keeping (presets were converted to sounds, then removed). Changing an effect's parameters bumps its schema version, which invalidates only that effect's sounds.
- Code is split into Core, FX and Control (see Project structure), with Core extracted from this repository later. Different uses of the platform become separate firmware projects on Core.

### Open questions

- How the amp build's specifics (mono FX loop, cab simulator) appear in the app.

### First task

On `usb-control`, read `AGENTS.md` and `docs/design/README.md`, then investigate phase 1: how logging uses USB, what framing to use and how to enter the bootloader. Propose a plan before changing code. Build both platforms; do not flash unless asked.

## Suggested first priorities

- [ ] Establish a repeatable hardware smoke checklist for both platforms, including jack normalization, independent amp DI, sound list restore and macro pickup.
- [x] Verify physical encoder-button labels against `controls.h` and the switch array. Checked on the pedal on 2026-12-11: button 4 is E1's push and button 5 E2's, in the order `Hardware::InitControls()` adds them, so the `controls.h` names had been the wrong way round; they were corrected without changing which button does what (E1's push edits and chooses in the sound menu, E2's push switches time and tempo and sets Start On).
- [ ] Check tuner entry from true bypass on hardware, including relay state and expected mute behaviour.
- [x] Harden preset reads/writes: validate counts, identifiers, finite/ranged values and strings; add sector-fit assertions, error reporting and readback/CRC checks. Done in phase 5, except that values read from flash are not range-checked and a failed save from the pedal's menu is only logged.
- [x] Add interruption-safe persistence (for example two reserved sectors with sequence numbers and commit validation), with a deliberate flash reservation and wear policy. Done in phase 5: two sectors per slot, the top 512 KiB of QSPI reserved.

## Real-time and maintainability work

- [ ] Define a foreground-to-audio parameter/state handoff with bounded updates; measure and address concurrent coefficient/lifecycle changes.
- [ ] Measure worst-case callback time and memory use per effect/compound for both builds. Record headroom rather than assuming every registered chain is affordable.
- [ ] Preallocate compound buffers for an explicit maximum block size; define behaviour when that maximum is exceeded.
- [ ] Measure/control input polling cadence independently of display work. Consider a bounded event queue if interrupt producers or greater foreground latency are introduced.
- [ ] Document SDRAM pool capacity versus all startup instances, and make resource exhaustion visible. Measured on stereo (2026-12-14, measurement check step 4): with every pool full, 84 KB of heap stays above the reserve and the build uses 31.5 of 64 MB of SDRAM, so the provisional pools (all but the delay's) could be made larger; to decide after the amp build's figures.
- [ ] Introduce focused host tests for parameter curves/quantization, sound list serialization and mode logic, plus dual-platform build automation.
- [ ] Check the README and VS Code dependency tasks with current implementation and deployment rules.
- [x] Extract storage and control/mode coordination from `Perspective` incrementally if ongoing work makes the class difficult to change safely. Done in December 2026 as five moves that changed no behaviour, each tried on the pedal before the next, into `pedal/`: storage (`PedalStore`), settings and the settings menu (`PedalSettings`), building the configuration and its costs (`EffectBuilder`), the sound list and its menu (`SoundList`), and the control-link messages (`AppLink`). `Perspective` keeps startup, the audio callback, the controls and their listeners, parameter editing, modes, the tuner, tap tempo, the metronome and volume mode.

## Possible musical features

- [x] Persist selected global settings separately from effect presets; decide desired startup behaviour and write frequency. Done ([presets and storage](docs/design/presets-and-storage.md#global-settings)). Decided in December 2026: the settings menu's values only, by stable ID, at `0x7AD000`; written on leaving the menu if any changed; applied at startup by the same code; the pedal still starts on the first sound, engaged, metronome off; not part of configurations.
- [x] Start on the last sound used, as an option; it would need a write on each sound change, which passes audio dry, so it would be deferred until the pedal is idle. Done (protocol version 11, [storage](docs/design/presets-and-storage.md#global-settings)). Decided in December 2026: a Start On setting, first or last; the position is kept with the settings and written once the pedal has stayed on a sound for five seconds and been quiet for one, or on entering the tuner.
- [x] Read and set the global settings from the control app (`GET_SETTINGS`, `SET_SETTING`), with the same stable IDs. Done in the firmware and test page (protocol version 11, [protocol](docs/protocol.md#settings)); DaisyControl not yet. Decided in December 2026: settings as parameter records; a change applies at once and is stored two seconds after the last one, at a quiet moment; the pedal sends `SETTINGS` when they change on it.
- [x] Make expression calibration configurable for different pedals. Done (protocol version 11, [storage](docs/design/presets-and-storage.md#expression-pedal-calibration)). Decided in December 2026: heel and toe settings, defaulting to the old fixed 30% and 95%; a sweep in the settings menu sets them, refused if under 20% of the range; the app can set them too.
- [x] Clear an effect's retained buffers once it is left, so switching back to it does not replay old audio (asked by the owner 2026-12-14, after a burst of old guitar on switching to a delay sound on stereo with v1.0.0). Done in the firmware ([leaving an effect](docs/design/audio-and-effects.md#leaving-an-effect)): a left effect's delay lines, reverb tank, pitch shifter and chorus buffers are cleared from the foreground, 16 KB a pass, and whatever is left when it is selected again is cleared in that switch while the audio passes dry; sounds on the same chain keep their tails. Checked by host tests (each effect with buffers plays exact silence after clearing, in passes and when selected again mid-clear; the factory chains; a selected effect is never cleared) and both builds. On a pedal (stereo, test build v1.0.0-6-g2e8ceb8-dirty, 2026-12-14): the owner found the burst of old guitar on switching back to a delay sound gone. Checked again with the protocol version 18 build (v1.0.0-13-g1214bd7, 2026-12-14): no burst of old audio on switching back; switches dry for at most 38 us; switching away from streets and straight back by footswitch logged no `cleared in the switch` line, the clearing having finished first, so that path ran only in the host tests; tails carry over between two sounds on the same chain. Released in v1.1.0 (2026-12-14). Not yet on the amp.
- [ ] Consider spillover/crossfades when switching effects, accounting for retained buffers, concurrent DSP cost and sound semantics.

## Proposal: standard chains from DaisyChains

Proposed by the owner 2026-12-15, not yet planned in detail or started. Chains are the user's choice and people should be able to share them, so chains get a library of their own, [DaisyChains](https://github.com/perspective-amplification/DaisyChains) (created empty), with Perspective Amplification's base set and a layout others can copy for their own libraries; DaisyControl gets a chain browser for them (see DaisyControl's roadmap, "Proposal: chain libraries").

For DaisyFX:

- The standard chains (`chains/fly.json`, `mysterious.json`, `parallel_delay.json`, `sandman.json`, `streets.json`) move to DaisyChains, which becomes where they are changed.
- `configs/default.json` still writes them out in full, as every configuration does. `tools/chains/chainc.py` checks those copies against DaisyChains (a checkout beside DaisyFX, as DaisyControl's CI does with DaisyFX) instead of against `chains/`.
- Decided 2026-12-15 (details in DaisyControl's roadmap): chains are CC BY 4.0, each with `author` and `licence`, so the release notice credits the authors of the chains in `default.json`. Each chain file states `"format": 1` and `"requires"`, the oldest DaisyFX release with every effect and parameter it uses; the app still checks a chain against the pedal's own effect list, which decides. DaisyFX's part: an effect or parameter added in a release is the point where `requires` moves on, so a release that adds one should make that visible (for example, an effect list published with the release, which DaisyChains' CI could check `requires` against; not yet planned).
- DaisyChains set up 2026-12-15 (3f8ef9e, published on its Pages site) with the five chains, credited to Perspective Amplification, `requires` 1.0.0, and records identical to those of `chains/` here. Next for DaisyFX: check `configs/default.json`'s copies against DaisyChains.
- Also decided 2026-12-15: a library publishes an `index.json` that a script in DaisyChains generates from the chain files, and DaisyControl fetches library data (JSON only) only when the user acts. Neither changes DaisyFX, whose firmware release index and binaries stay as they are.
- Done 2026-12-15: `docs/design/chain-json.md` gains the chain fields `format`, `author`, `licence` and `requires` ("Credits and versions"), which never reach the record; `chainc.py` checks them and, with `--chain`, checks chain files from anywhere, for DaisyChains' CI. Checked: the five chains and a copy of Fly with all four fields compile to the same records, the header is unchanged (`--check`), and bad values of each field are refused. DaisyControl reads them from its next release.
- Open: whether DaisyFX keeps a copy of the chain files (for building without DaisyChains) or only the copies in `default.json`.

## Decisions to make with the owner

Which hardware/build variant is the main development target? Which changes would improve actual playing most? What test hardware is available for repeatable audio and persistence checks?