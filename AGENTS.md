# DaisyFX firmware

This repository contains the working C++ firmware for a flexible Daisy Seed guitar multi-effects pedal and an amp-integrated variant. It follows the [Perspective Amplification software standard](https://github.com/perspective-amplification/standards/blob/main/software-repo-standard.md); the hardware lives in [DaisyPlatform](https://github.com/perspective-amplification/DaisyPlatform). Preserve working audio and physical control behaviour. Start with [docs/design/README.md](docs/design/README.md) for the implementation map and constraints.

## Working conventions

- Read the relevant implementation before editing. Header comments include historical descriptions; executable code takes precedence.
- Keep changes focused; do not refactor DSP algorithms or change sounds incidentally. Explain audible changes and compatibility consequences.
- Do not edit the `dependencies/` submodules or generated `build-*` outputs for routine application work. Add new application `.cpp` files to the explicit `CPP_SOURCES` list in `Makefile`.
- The standard chains (Sandman, Fly, Mysterious, Parallel Delay, Streets, Exciter, Wet/Dry/Wet, Waterfall, How Soon, Ducked Ambience, Slide Harmony, Synth Lead) are JSON files in the chain library [DaisyChains](https://github.com/perspective-amplification/DaisyChains), where they are changed (expected at `../DaisyChains`, a sibling of this repository; its working copy may be ahead of the published branch, so say which you read), and the built-in configuration, which lists the effects the pedal builds, is `configs/default.json`, with every chain written out in full (no chain is named only by key). `effects/defaultconfiguration.h` is generated from it: do not edit it. A standard chain is changed in DaisyChains first, then copied into `configs/default.json` with its credits (`author`, `licence`; `chainc.py` fails if the copy's record or credits differ from DaisyChains); run `python tools/chains/chainc.py` and commit the header. The change reaches pedals only with a firmware release, whose `NOTICE.txt` credits the chains' authors. The firmware has no header of chains: it builds every chain from its configuration's record. A new effect is listed in `configs/default.json` and `CreatePrimitiveEffect()`. See [chains.md](docs/design/chains.md) and [configurations.md](docs/design/configurations.md).
- Use the existing `perspective` namespace, file naming and nearby formatting. C++20 is enabled; RTTI and exceptions are disabled. Do not introduce `dynamic_cast` or exceptions.
- Keep design documents aligned with changes to routing, controls, effect lifecycle or persistence. Future ideas belong in `roadmap.md`; do not describe them as implemented.

## Build and verification

Run from the repository root (clone with `--recurse-submodules`):

```sh
make PLATFORM=stereo
make PLATFORM=amp
```

The default is stereo; VS Code's default build task is amp. Each variant uses its own `build-<platform>` directory. Let the Makefile manage dependency builds and their `BUILD_DIR=build` overrides. Required tools are GNU Make and the ARM GNU `arm-none-eabi` toolchain. See [build-and-validation.md](docs/design/build-and-validation.md).

The control-link test page (`tools/link-test/index.html`) is served locally with `python -m http.server 8000 --bind 127.0.0.1 --directory tools/link-test` and opened at `http://localhost:8000/` in Chrome or Edge (Web Serial and WebUSB need a secure context). Keep it in step with protocol changes (`PROTOCOL_VERSION`, message and error codes) so they can be exercised on hardware.

For code changes, build both variants when shared code changes, and report exact commands and results. There is no application-owned automated test suite in this tree; dependency tests are not firmware tests. Use targeted host tests for substantial pure-logic changes where practical and describe required hardware checks. Documentation-only changes need link/source consistency checks, not new tests. Never report hardware validation unless performed. Do not flash a pedal unless requested; programming commands alter attached hardware.

## Invariants to protect

- Audio runs in the libDaisy callback; controls and event dispatch run in the foreground `Perspective::Exec()`. `UPDATE_RATE` is a nominal configuration value, not proof of a timer-driven control loop.
- Firmware updates must never write internal flash or erase the reserved storage area; `tools/link-test/dfu-update.js` enforces this. Keep the `FirmwareIdentity` layout in `version.h` fixed.
- Log with `perspective::logging` (`core/link/log.h`), never libDaisy's `PrintLine`/`StartLog`: the control link must be the only writer to the USB port.
- Keep callback work bounded. Do not add allocation, display calls, logging, flash writes or blocking work to audio processing. Existing `CompoundEffect::EnsureBufferSize()` can allocate above its 128-sample capacity; preserve or improve this deliberately rather than copying it as a pattern.
- Foreground code and audio share state and DSP objects. Call the current effect's `Update()` only through `Perspective::UpdateCurrentEffect()`, which holds interrupts off while it runs, and keep `Update()` short (it measures 12 µs or less) with no display, logging, allocation or blocking work; the `Timing:` debug log shows its duration. Other foreground changes (metronome, effect transitions) are not held; tap tempo sets a parameter and then goes through `UpdateCurrentEffect()`. `switchingEffect_` is a plain flag, not a general synchronization mechanism; marking fields `volatile` does not solve synchronization.
- Stereo effects must maintain appropriate independent channel state or intentionally linked stereo state. The base `Effect::ProcessStereo()` calls mono processing twice on the same object and is unsafe for ordinary stateful mono implementations.
- Amp input/output channel 0 is the mono FX loop. Channel 1 independently processes input 1 through the cab simulator, including while the FX loop is bypassed, tuning, switching or on an invalid sound. Do not derive its input from FX output 0.
- Parameter kind and physical binding are independent. Route controls by `ControlBinding`; use `ParameterKind` for edit semantics. Include `controls.h` directly when using control indices. Knob and encoder indices occupy separate spaces; preserve the existing encoder-button mapping until wiring is verified.
- Sounds and the control protocol identify effects by type key (the first `Effect` constructor argument) and parameters by the stable ID given to `AddParameter(id, ...)`. Never change a key or reuse or renumber an ID: give a new parameter a new ID. If an existing parameter's meaning or range changes, or enum options are reordered, bump that effect's schema version (`SetSchemaVersion()`), which makes its saved sounds invalid. Changing a stored record's format needs a new format number and a migration; changing the slot header needs a new `SlotStore::kFormat`.
- The top 512 KiB of QSPI (`0x780000`-`0x7FFFFF`) is reserved for storage: the settings menu's values at `0x7AD000` (one slot of two one-sector copies), the configuration at `0x7AF000` (one slot of two 16-sector copies), and the sound list at `0x7CF000` (one slot of two eight-sector copies); `0x7DF000`-`0x7FFFFF`, where earlier firmware kept presets, is unused and left as it is. The build uses `APP_TYPE=BOOT_SRAM`: firmware is stored in QSPI and runs in SRAM. Preserve the reserved area and the execution assumption used when switching QSPI modes.
- Effects are instantiated and initialized at startup. `Effect` deletes its parameter pointers; `CompoundEffect` deletes its child effects. Do not share owned parameter pointers between parent and child. Delay pools have finite capacity and stay claimed for instance lifetime.

## Entry points

| Concern | Start here |
| --- | --- |
| Startup, modes, audio routing, controls | `application.cpp`, `perspective.h/.cpp` |
| Persistence: what is stored where | `pedal/pedalstore.h/.cpp`, `core/storage/` |
| Settings: values, the settings menu, calibration, when they are written | `pedal/pedalsettings.h/.cpp`, `globalsettings.h/.cpp` |
| Hardware, pins, display, input polling | `hardware.h/.cpp`, `hardware_pins.h`, `controls.h` |
| Events, knobs, switches, encoders | `ui/` |
| Effect contracts, registration, composition | `effects/effect.*`, `effects/effectfactory.h`, `effects/primitivefactory.*`, `effects/compoundeffect.*` |
| Configurations: record, built-in default, upload, limits | `core/config/`, `configs/default.json`, `pedal/effectbuilder.*`, `ConfigurationFits()` in `effects/primitivefactory.*`, `configlimits.h/.cpp` |
| Chains: record, blocks, standard chains | `core/chain/`, `effects/chaineffect.*`, `effects/blockeffect.*`, `tools/chains/chainc.py`; the chain files in DaisyChains |
| Parameter semantics | `parameters/` |
| Sounds: applying, checking, capturing | `sounds.h/.cpp` |
| Sound list and sound menu | `pedal/soundlist.h/.cpp`, `Perspective::SelectSound()` |
| Platform and build selection | `platform.h`, `Makefile` |
| Control link (USB), logging, firmware version | `core/link/`, `docs/protocol.md`, `version.cpp` |
| Effect description, editing and notifications for the control app | `core/describe/`, `pedal/applink.h/.cpp` (`AppLink::HandleMessage()`, `AppLink::Service()`; what it needs from the pedal is `PedalControl`, which `Perspective` implements) |
| Releases and browser firmware update | `docs/firmware-update.md`, `.github/workflows/release.yml`, `tools/release/`, `tools/link-test/dfu-update.js` |

## Targeted syntax checks

Useful when iterating on one file — much faster than a full link, and catches header/type errors immediately. Grab the real per-file compile command with a dry run, then add `-fsyntax-only`:

```sh
make -n | grep -m1 <somefile>.cpp   # copy the exact arm-none-eabi-g++ invocation
# append -fsyntax-only, drop -o and the .lst/.d flags if you like
```

The toolchain is `arm-none-eabi-g++`/`gcc` (ARM GNU Toolchain), built with `-std=gnu++20`, RTTI and exceptions disabled (`-fno-rtti -fno-exceptions`) — no `dynamic_cast`, no `throw`.

## Reference notes

### Parameter system (`parameters/`)

A parameter's **kind** and its **physical control binding** are orthogonal, set independently:

- `ParameterKind` (`EffectParameter::GetKind()`): `VALUE` (continuous float), `ENUM` (named option, stored as index `[0, count)` — also used for booleans as a 2-option enum), `TIME` (ms, optionally BPM-synced), `INTEGER` (whole number).
- `ControlBinding` (`EffectParameter::GetControlBinding()`): `NONE`, `POTENTIOMETER`, `ENCODER`, `BUTTON` — set via `BindPotentiometer(index, curve)` / `BindEncoder(index, stepSize, reversed)` / `BindButton(index)` in the owning effect's `Init()`, independent of kind.

Concrete classes: `ValueParameter`, `EnumParameter`, `TimeParameter`, `IntegerParameter` (all in `parameters/`). There is no separate toggle or discrete-pot class — those collapsed into `EnumParameter` (2-option enum for booleans; any option count for discrete pots/encoders, with a per-instance `SetWrap(bool)`, default wrap).

`TimeParameter` doesn't store its own tempo/time mode — it derives `GetDisplayMode()` live from a linked mode-toggle `EnumParameter` (`SetModeToggle`/`GetModeToggle`), option index 1 = tempo mode. Every effect with a `TimeParameter` must link a mode toggle in `Init()` or it's permanently in time mode.

UI routing (`perspective.cpp`) dispatches on `GetControlBinding()` to decide *whether* an event applies to a parameter, then calls the uniform virtuals (`SetNormalizedValueWithCurve`, `Increment`/`Decrement`, `OnButtonPress`) that every kind implements — it never dispatches on `GetKind()` for that. `GetKind()` is used where the *edit semantics* differ (e.g. `AdjustSelectedParameter`'s encoder-2 "edit selected parameter" path).

`ApplyPotCurve(PotCurve, normalized)` (in `effectparameter.h/.cpp`) is the free function for pot tapers — use it instead of hand-rolling a curve.

### Sounds (`sounds.h`, save/load in `perspective.cpp`)

A sound stores its chain's **type key and schema version**, and each value as a **(node, ID, float) entry** using the parameter's stable ID from `AddParameter(id, param)`. No type or physical index is serialized. This means:

- Parameter order does not matter. Adding a parameter with a new ID is safe: older sounds give it its default (`ApplySound()`), and IDs the effect no longer has are ignored.
- Reusing or renumbering an ID, or changing a key, silently reinterprets saved values. Changing an existing parameter's meaning or range, or reordering enum options (stored as the option index), needs a schema version bump for that effect; sounds with another schema version show as invalid.
- The sound list is one record (`config::EncodeSoundList()`), stored by `storage::SlotStore` with a CRC and two copies, and sent over the control link in pages. See `docs/design/sounds.md` and `docs/design/presets-and-storage.md`.
- Parameter IDs are unique within an effect, not across a compound and its children. Every parameter of every effect, child effects included, needs one.

### Physical control indices (`controls.h`)

Plain `#define` constants (`KNOB_1_IDX`, `ENCODER_1_IDX`, `MACRO_KNOB_MIX_IDX`, etc.) — note `KNOB_1_IDX == ENCODER_1_IDX == 0` (they're separate index spaces disambiguated by which `UIEventType` fired, not by value). Any file using these must `#include "controls.h"` (or `"../controls.h"` from `effects/`) directly — it is *not* pulled in transitively through the parameter headers.

Knobs 1–5 are statically dedicated to macro roles (Mix/Depth/Rate/Feedback/Subdivision) via `MacroRole` tagging on a parameter (`SetMacroRole`) — the pairing between a macro role and its physical knob is convention (matching index + role in each effect's `Init()`), not enforced by the type system.

From protocol version 14, `INFO` reports this pairing to the control app (`describe::RoleKnobs()`).

## Licence

GPL-3.0-or-later. New `.cpp`/`.h` files start with the SPDX header used by the existing sources. Third-party code is recorded in [docs/third-party.md](docs/third-party.md).
