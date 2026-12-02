# Build, deployment and validation

## Build configuration

Run GNU Make from the repository root with ARM GNU GCC/G++ available on PATH:

```sh
make PLATFORM=stereo
make PLATFORM=amp
```

`PLATFORM` defaults to stereo and accepts only stereo or amp. `platform.h` requires exactly one build define; its IntelliSense-only fallback must not be used to select actual firmware. Build outputs are `build-stereo/Perspective.*` and `build-amp/Perspective.*`. The Makefile re-invokes itself with a command-line `BUILD_DIR` so the included libDaisy core rules cannot overwrite it. Avoid manually sharing one object directory between platforms.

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

These are hardware-changing commands, not verification steps. Enter the installed bootloader's programming mode first. The vendored core Makefile rejects its `program` (OpenOCD) target for this application type; older README/ST-Link task descriptions are therefore not a working deployment recipe. Bootloader installation is a separate board provisioning action, not an ordinary application update.

## Validation strategy

There is no application-owned test target or test suite in this source tree. For shared code changes, build both platform variants and inspect compiler/linker diagnostics and memory usage. Do not infer audio quality or timing safety from successful compilation. Documentation-only work should check paths, links and agreement with source without adding implementation-mirroring tests.

| Area changed | Useful hardware checks |
| --- | --- |
| Routing | Stereo inputs; left-only input; right output disconnected; independent amp input 1 DI processing |
| Effects | Impulse/silence/tone/guitar input; extreme parameter values; channel isolation; compound gain and tails |
| Controls | Fast/slow detents; button labeling; short releases, holds and paired holds; pickup after preset/effect changes |
| Modes | Tuner exit; preset entry/restore; empty-slot mute; settings apply-on-exit; bypass relay interaction |
| Expression | Calibrated sweep; insertion; volume mode eligibility; change to wah/expression effects |
| Persistence | Save/overwrite/delete; restart; invalid version; unchanged old preset layout |
| Timing/resources | Worst-case compound CPU load; rapid edits and switching; flash save under audio; pool exhaustion and memory fit |

For persistence format changes, add meaningful host tests for bounds, invalid fields and migration, then validate power interruption/recovery on a controlled test device. Keep board-specific tests explicit about hardware revision and build variant.

## Documentation review environment

On 9 November 2026, GNU Make and `arm-none-eabi-g++` were found on PATH. Source and build-rule inspection established the configuration above; hardware behaviour has not been validated as part of writing these documents.
