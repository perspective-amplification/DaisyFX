# Third-party components

All are pinned as git submodules under `dependencies/` and are not modified here. Check the licence in each submodule before redistributing binaries.

| Component | Used for | Licence | Pinned commit when imported |
| --- | --- | --- | --- |
| [libDaisy](https://github.com/electro-smith/libDaisy) | Daisy Seed hardware abstraction | MIT | `9498417add4a4c76bc10737d5e9f43750a4da639` |
| [DaisySP](https://github.com/electro-smith/DaisySP) | DSP modules (including DaisySP-LGPL) | MIT; DaisySP-LGPL is LGPL | `599511b740f8f3a9b8db72a0642aa45b8a23c3a3` |
| [DaisySeedGFX2](https://github.com/DADDesign-Projects/DaisySeedGFX2) | TFT display layers | MIT (Copyright 2024 DADDesign-Projects) | `5bf52132ca6fc22baa34c7defadd7f32ecfea509` |
| [CMSIS-DSP](https://github.com/ARM-software/CMSIS-DSP) | DSP headers; its real FFT in the cab IR test build | Apache-2.0 | `83a2d7bc98c81b4bbe4a6f48b1f2ecf179868a0b` |

These licences are compatible with distributing the combined firmware under GPL-3.0-or-later (Apache-2.0 is compatible with GPLv3; LGPL components may be combined with GPLv3 code).

Display bus settings live in `dependencies/UserConfig.h`, which is part of this repository (not the DaisySeedGFX2 submodule). DaisySeedGFX2's `TFT_SPI.h` includes `../UserConfig.h`, so this file overrides the library's own copy without modifying the submodule. It is derived from DaisySeedGFX2's MIT-licensed `UserConfig.h` (Copyright 2024 DADDesign-Projects).

Pinned commits above are those used by the previous DaisyPlatform repository. The submodules were re-added in December 2026 at newer upstream commits for libDaisy, DaisySP and CMSIS-DSP; see `git submodule status` for the current pins.

Removed since the DaisyPlatform repository: NeuralAmpModelerCore, cycfi/q, cycfi/infra, CloudSeedCore and DaisyCloudSeed (none were linked into the build).

## Browser tools

`tools/link-test/vendor/webdfu/` holds `dfu.js` and `dfuse.js` from [webdfu](https://github.com/devanlai/webdfu) (ISC, Copyright 2016 Devan Lai), commit `56d5d1d961587aca381a1ce97acbc8ff5d807acd`, with one bug fix recorded in its README. They run in the browser and are not part of the firmware.

The link test page follows Perspective Amplification's [web app style standard](https://github.com/perspective-amplification/standards/blob/main/webapp-style/webapp-style-standard.md). It uses these files, which run in the browser and are not part of the firmware:

| Files | What | Licence | Source |
| --- | --- | --- | --- |
| `tools/link-test/vendor/fonts/inter/` (Regular, SemiBold and Bold `.woff2`) | Inter, the page's text | SIL OFL 1.1 (`LICENSE.txt` beside them) | [Inter](https://github.com/rsms/inter) release v4.1, `web/` in `Inter-4.1.zip`, unchanged |
| `tools/link-test/vendor/fonts/jetbrains-mono/` (Regular and Bold `.woff2`) | JetBrains Mono, the log and values | SIL OFL 1.1 (`OFL.txt` beside them) | [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) release v2.304, `fonts/webfonts/` in `JetBrainsMono-2.304.zip`, unchanged |
| `tools/link-test/vendor/pa-style/pa-tokens.css` | The standard's colours, type, spacing and components | The project's own | [standards](https://github.com/perspective-amplification/standards) `webapp-style/pa-tokens.css` at commit `b2493c3aa6a85ae1fbe7ab03aeb62f4c8ad4174e`, unchanged |
| `tools/link-test/brand/mark-on-dark.svg`, `favicon.svg` | The brand mark and favicon | The project's own; the website repository states no licence for them | The website repository's `assets/logo/` at commit `b43fa6074138408fdaa4256ab8112a72ffea6d75`, unchanged |

## Fonts

The display uses bitmap-font headers generated from outline fonts and stored in `fonts/` (see [fonts/README.md](../fonts/README.md)). Record each font used, its licence and its source here when the headers are added:

| Header | Font | Licence | Source |
| --- | --- | --- | --- |
| `font_body_14.h` | DaisyFX Body: Liberation Sans Regular 2.1.5, with note glyphs from Bravura Text | SIL OFL 1.1 (both) | [Liberation Fonts](https://github.com/liberationfonts/liberation-fonts), [Bravura](https://github.com/steinbergmedia/bravura); built by `fonts/build_body_font.py`; licences in `fonts/Liberation Sans/LICENSE` and `fonts/Bravura/OFL.txt` |
| `font_display_72.h` | Cabin Bold 1.005 (`fonts/font_display.ttf`), characters 35-71 | SIL OFL 1.1, Reserved Font Name Cabin | [Cabin](https://github.com/impallari/Cabin); licence in `fonts/Cabin/OFL.txt` |

Liberation Sans before version 2.0 was licensed under GPLv2 with exceptions, which does not suit this GPL-3.0-or-later firmware. Use 2.x only.

The OFL requires each copy of the fonts, including embedded ones, to carry their copyright notices and licence. Published firmware binaries must be accompanied by these licence files.

