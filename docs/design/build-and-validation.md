# Build, deployment and validation

## Build configuration

Run GNU Make from the repository root with ARM GNU GCC/G++ available on PATH:

```sh
make PLATFORM=stereo
make PLATFORM=amp
```

`PLATFORM` defaults to stereo and accepts only stereo or amp. `platform.h` requires exactly one build define; its IntelliSense-only fallback must not be used to select actual firmware. Build outputs are `build-stereo/Perspective.*` and `build-amp/Perspective.*`. The Makefile re-invokes itself with a command-line `BUILD_DIR` so the included libDaisy core rules cannot overwrite it. Avoid manually sharing one object directory between platforms.

The Makefile passes `git describe --tags --match "v*" --always --dirty` to `version.cpp`, which it rebuilds on every build; the result is the firmware version, reported to the control app and stored in the binary's identity record. Release versions come only from `vMAJOR.MINOR.PATCH` tags. As a result, every build relinks. Releases are built and published by GitHub Actions: see [firmware update](../firmware-update.md).

The application uses C++20, `-O3`, no RTTI and no exceptions. Application and graphics sources are explicitly enumerated. `libs` builds libDaisy, DaisySP and DaisySP-LGPL; dependency sub-makes pin their own `BUILD_DIR=build` rather than inheriting the platform directory.

VS Code defines separate platform tasks, with amp as its default build. Some ancillary dependency tasks still use sibling paths (`../libDaisy`, `../DaisySP`) rather than the paths used by the Makefile; use the Makefile as the build authority.

For a targeted compiler check, obtain the real command with `make -n PLATFORM=<variant>`, select the relevant application compilation invocation and adapt it to `-fsyntax-only`. Preserve defines and includes. A syntax check does not validate linking or resource fit.

## Deployment assumptions

`APP_TYPE=BOOT_SRAM` links with libDaisy's SRAM linker script. The Daisy bootloader loads the image from external QSPI into SRAM for execution. This differs from executing the application directly from QSPI, even though its persistent program image resides there.

The board must have the Daisy bootloader installed. Programming uses the bootloader's DFU mode and the appropriate platform:

```sh
make PLATFORM=stereo program-dfu
make PLATFORM=amp program-dfu
```

`make PLATFORM=stereo CPU_LIMIT_TEST=1` (or `amp`) builds the [measurement check](../measurement-check.md)'s test firmware into `build-<platform>-cputest/`: chains are left out only at 96% (`configlimits.h`), and its version ends in `-cputest`, which `tools/release/make_release.py` refuses. It is for step 7 of the check only, never for release or playing.

`make PLATFORM=amp CAB_IR_TEST=1` builds the check's other test firmware (step 9) into `build-amp-cabirtest/`: it times convolution with a cab impulse response (`effects/cabconvolver.h`, `pedal/cabirtest.h`) and plays one in the cab simulator's place. Its version ends in `-cabirtest`, which the release tool refuses too. The convolver and CMSIS-DSP's FFT are compiled only into this build. `tests/host/cabconvolvertests.cpp` checks the convolver on a PC.

These are hardware-changing commands, not verification steps. Enter the installed bootloader's programming mode first. The vendored core Makefile rejects its `program` (OpenOCD) target for this application type; older README/ST-Link task descriptions are therefore not a working deployment recipe. Bootloader installation is a separate board provisioning action, not an ordinary application update.

## Validation strategy

Host tests cover the control link's pure logic (COBS, CRC, framing, connection and message handling) in `tests/host/linktests.cpp`, which needs no Daisy headers, parameter IDs, presets by ID, the effect description serialiser and captured type descriptions in `tests/host/describetests.cpp`, knob values, knob pickup, change tracking for the control app and the settings menu's selection, editing, scrolling and pickup (`SettingsMenu`) in `tests/host/edittests.cpp`, the chain record, blocks (split blocks included) and `ChainEffect` with stand-in effects in `tests/host/chaintests.cpp`, the standard chains built from the real primitives in `tests/host/factorychaintests.cpp`, the effects with their own external-RAM buffers, and the delay's Tone (off, bit for bit the delay without it), in `tests/host/effecttests.cpp`, the filter effect's response for every type and slope, and sweeping and changing it as it plays, in `tests/host/filtertests.cpp`, the detune effect's pitch, jumps, sides and plain delay in `tests/host/detunetests.cpp`, the configuration record, the built-in default, the sound list, the sound helpers (`sounds.cpp`) every effect type's description by key, and every effect type on each side of a split against the same effect alone in mono, in `tests/host/configtests.cpp`, the slot store, including slots of several sectors, in `tests/host/storagetests.cpp`, the pedal's three stores at their fixed addresses, the flag a write sets to pass audio dry, and the upload marker and the CPU level it selects for each copy (protocol version 18) in `tests/host/pedalstoretests.cpp` (both against the fake flash in `tests/host/fakeflash.h`), and switch debouncing, against a pin and clock the tests set, in `tests/host/switchtests.cpp`, and the play timing of the measurement check (the callback's longest run, runs over a block, the foreground loop's longest pass) and the CPU levels of the normal and test builds in `tests/host/timingtests.cpp`, and when a display row needs drawing again in `tests/host/showntexttests.cpp`, and the tuner's cents bar redrawn in part against the same bar drawn whole in `tests/host/tunermetertests.cpp`. Most build the effect and parameter base classes against a minimal libDaisy stand-in in `tests/host/stubs/`. Build commands for g++ and MSVC are at the top of each file. The standard chain tests also build the real effects their chains use, with DaisySP compiled for the host (its build commands are at the top of the file; MSVC builds all of DaisySP except the ladder filter, which no effect uses). After changing a standard chain (in DaisyChains, then its copy in `configs/default.json`), run `python tools/chains/chainc.py` to regenerate `effects/defaultconfiguration.h`, which carries them; `--check` fails if it is out of date, and compares the copies with DaisyChains when a checkout is beside this repository (it says when none is). There is no other application-owned test suite in this source tree. For shared code changes, build both platform variants and inspect compiler/linker diagnostics and memory usage. Do not infer audio quality or timing safety from successful compilation. Documentation-only work should check paths, links and agreement with source without adding implementation-mirroring tests.

The [smoke checklist](../smoke-checklist.md) gives the steps for a pedal's basic functions on both builds. The table lists what else to check after a change in an area.

| Area changed | Useful hardware checks |
| --- | --- |
| Routing | Stereo inputs; left-only input; right output disconnected; independent amp input 1 DI processing |
| Effects | Impulse/silence/tone/guitar input; extreme parameter values; channel isolation; compound gain and tails |
| Controls | Fast/slow detents; button labeling; short presses give one event each (no double steps), quick repeated taps all count, holds and paired holds; leaving the tuner with switch 1 does not step to the next sound; pickup after sound changes and after the app sets a knob's parameter, approaching from either side and turning quickly through the value; encoder 2's push switches a selected delay time between time and tempo and does nothing on other rows, and no footswitch or encoder 1's push changes a parameter; two parameters on one knob (a chain from the app) each take over only once the knob reaches their own value; the status line stays shown with the most parameters an effect has, and an effect or chain with more than eight shown parameters hides the rest |
| Modes | Tuner exit, returning to bypass if the pedal was bypassed; settings applied as they change; bypass relay interaction |
| Sounds | First start stores the configuration's sounds as the list; restart keeps it and starts at sound 1; stepping both ways, wrapping; tails carry over between sounds on one chain; tempo carries over unless the sound uses its own; `*` after an edit, dropped on leaving; an invalid sound passes audio through; each menu item, including moving back with a hold and refusing to delete the last sound; audio during a save |
| Expression | Calibrated sweep; a sweep in settings (encoder 1's push), a short one refused, and the new range applying to volume mode and a wah; insertion; volume mode eligibility; change to wah/expression effects |
| Persistence | Sound list saves survive restart; a cut during a save keeps the previous list; with Start On at Last, the pedal starts on the sound left playing for five seconds and quiet for one, or entered the tuner from; settings set from the test page are stored a couple of seconds later and survive restart |
| Firmware update | Update from `tools/link-test` (file and latest release); sounds kept; wrong-platform file refused; recovery by unplugging USB and the supply, then reconnecting USB; Windows driver step |
| Control link | Connect from `tools/link-test`; version and platform shown; logs stream; ping; bootloader entry and recovery; audio and controls unaffected while connected, during a sound list save and after closing the page |
| Live editing | Follow the pedal on the test page: knobs, encoders, footswitches and the sound number show in the page; the selected row follows encoder 1, "E2 editing it" follows encoder 2's edit mode, and the knobs listed as waiting for pickup clear as each is picked up and return after a sound change or an edit from the page; none is selected in the tuner or the sound menu, and in settings the page has the settings menu's; settings changed in the menu show on the page at once, and ones changed from the page show in the menu; edits from the page sound, show on the display, re-arm pickup and set the `*`; sound, effect and bypass changes and Save sound from the page; refused parameter edits in the tuner, settings and sound menu; list, back up and restore sounds, including a restore with a sound on a chain the pedal does not build; change settings, restart and check they are kept and the bypass type applies at power-up, and that leaving settings unchanged writes nothing (the log); edit a chain's inner parameters from the live panel (`configs/examples/open-delay.json`), save the sound and check another sound returns them to their defaults; upload `configs/examples/start-values.json` and check the chain view lists its starting values, the delay starts at 30% mix and feedback, Washy keeps its feedback and Start returns it to 30%; show limits and costs, checking the startup log for how long measuring the effect types took and the bytes their descriptions take; describe each effect type by key, including one the configuration does not list (`phaser` with `configs/examples/small.json`) and the reverb while a configuration uses all four reverbs, check a typed unknown key is refused with `BAD_PAYLOAD` and that audio is undisturbed while describing; show, download and upload the configuration (a file from `chainc.py --config`), the restart, the sounds it replaces, a refused upload (33 delays) leaving the pedal as it was, and a stored configuration that cannot be built falling back with source 2 or 3; `Timing:` debug logs for each effect |
| Configuration CPU levels (protocol version 18) | Upload a configuration with a chain measured between 85% and 92% (`configs/examples/load-ladder.json` with its top chain raised, or one built in the chain editor), with the Log tab open: the first startup logs `Configuration: first startup after an upload (copy N)` and leaves that chain out (`at or over 85%; left out`), falling back to the copy before; that the marker survives the reset after an upload is seen in that line, and is not yet checked on hardware. Then upload one whose chains are all under 85% but one near it, power-cycle the pedal (USB and supply both off) and restart it from the page: no `first startup` line, and a chain that now measures 85% to 91% is kept with `over the 85% it was checked against when uploaded; kept`, the configuration in use (source 1). The power cycle checks the marker does not survive it; a firmware update keeps the configuration the same way. `Show limits` on the test page gives both levels |
| Timing/resources | Worst-case compound CPU load; rapid edits and switching; flash save under audio; pool exhaustion and memory fit. The [measurement check](../measurement-check.md) gives the steps for both builds |

For persistence format changes, add meaningful host tests for bounds, invalid fields and migration, then validate power interruption/recovery on a controlled test device. Keep board-specific tests explicit about hardware revision and build variant.

## Control link test page

`tools/link-test/index.html` connects over Web Serial (Chrome or Edge) and shows firmware information and live logs, pings, sets the log level and enters the bootloader. It lists, describes and edits effects (Effects and Live editing), describes any effect type by key (Effects, Describe type), and backs presets up to a JSON file and restores them (Presets). It also updates firmware over WebUSB ([firmware update](../firmware-update.md)); it is published with each release at `https://perspective-amplification.github.io/DaisyFX/link-test/`. Web Serial needs a secure context, so serve it locally:

```sh
python -m http.server 8000 --bind 127.0.0.1 --directory tools/link-test
```

Then open `http://localhost:8000/`. Its **Codec self-test** checks the page's encoder against the reference frames printed by the host tests.

## Documentation review environment

On 9 November 2026, GNU Make and `arm-none-eabi-g++` were found on PATH. Source and build-rule inspection established the configuration above; hardware behaviour has not been validated as part of writing these documents.
