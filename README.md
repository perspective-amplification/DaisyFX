# DaisyFX

Firmware for a Daisy Seed (STM32H750) guitar multi-effects pedal, with a second build for an amp-integrated variant (mono FX loop plus an always-on cab simulator). It is the firmware half of the Perspective Amplification Daisy platform.

| | |
| --- | --- |
| Hardware | [DaisyPlatform](https://github.com/perspective-amplification/DaisyPlatform) (CERN-OHL-S-2.0) |
| Licence | GPL-3.0-or-later (see [LICENSE](LICENSE)) |
| Standard | [software-repo-standard](https://github.com/perspective-amplification/standards/blob/main/software-repo-standard.md) |

## Effects

Chorus, delay (several variants), flanger, phaser, reverb, wah (manual, auto, motor), tremolo, compressor, noise gate, drive, tone stack, cab simulation, tuner, compound effects and more. See `effects/` and [docs/design/audio-and-effects.md](docs/design/audio-and-effects.md).

## Building

Requirements: GNU Make and the ARM GNU `arm-none-eabi` toolchain.

```sh
git clone --recurse-submodules https://github.com/perspective-amplification/DaisyFX.git
cd DaisyFX
make PLATFORM=stereo   # pedal: build-stereo/Perspective.*
make PLATFORM=amp      # amp:   build-amp/Perspective.*
make PLATFORM=stereo program-dfu   # flash via the Daisy bootloader (alters attached hardware)
```

Display fonts are not included: see [fonts/README.md](fonts/README.md) before the first build.

Details, deployment assumptions (`BOOT_SRAM`, presets and settings in the top 512 KiB of QSPI) and hardware checks are in [docs/design/build-and-validation.md](docs/design/build-and-validation.md).

## Test page

`tools/link-test/index.html` talks to the pedal over USB from Chrome or Edge. It shows firmware information and live logs, lists, describes and edits effects, backs presets up and restores them, and updates firmware. The browser only allows USB access from a secure page, so serve it locally from the repository root:

```sh
python -m http.server 8000 --bind 127.0.0.1 --directory tools/link-test
```

Then open http://localhost:8000/ and click **Connect**. Stop the server with Ctrl+C. After changing the page, reload with Ctrl+Shift+R so the browser does not use a cached copy. Each release also publishes the page at https://perspective-amplification.github.io/DaisyFX/link-test/; use the local copy to test firmware newer than the latest release. See [docs/design/build-and-validation.md](docs/design/build-and-validation.md#control-link-test-page) and [docs/firmware-update.md](docs/firmware-update.md).

## Documentation

Design notes start at [docs/design/README.md](docs/design/README.md). Future work is in [roadmap.md](roadmap.md). Contributor and agent guidance is in [AGENTS.md](AGENTS.md).

## Licence

GPL-3.0-or-later. Third-party components keep their own licences: see [docs/third-party.md](docs/third-party.md).
