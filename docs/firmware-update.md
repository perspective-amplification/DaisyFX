# Firmware update

How DaisyFX firmware is versioned, published and installed from the browser. The pedal side is the `ENTER_BOOTLOADER` message ([protocol](protocol.md)); the browser side is `tools/link-test/dfu-update.js`, which the control app (DaisyControl) can reuse.

## Versions

Release versions come only from git tags of the form `vMAJOR.MINOR.PATCH`. The Makefile passes `git describe --tags --match "v*" --always --dirty` to `version.cpp`, so a build of a tag reports `v0.2.0` and a development build reports something like `v0.2.0-3-g1a2b3c4-dirty`, or only the commit hash before the first release tag. The version is reported in `INFO` and stored in the firmware identity record.

## Firmware identity record

Each binary contains one 96-byte record, `kFirmwareIdentity` in `version.cpp`, so a file can be checked before it is flashed. Find it by searching the binary for the magic; a valid file contains it exactly once.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | Magic `PAFWID01` (ASCII, no terminator) |
| 8 | 1 | Platform: 1 stereo, 2 amp (as in `INFO`) |
| 9 | 3 | Reserved, zero |
| 12 | 20 | Firmware name, UTF-8, NUL-padded (`DaisyFX`) |
| 32 | 64 | Version, UTF-8, NUL-padded |

The layout is fixed. A new layout would use a new magic.

## Publishing a release

1. Make sure `main` builds for both platforms and has been checked on hardware.
2. Tag it and push the tag:
   ```sh
   git tag -a v0.2.0 -m "DaisyFX v0.2.0"
   git push origin v0.2.0
   ```
3. The `Release` workflow (`.github/workflows/release.yml`) builds both platforms with Arm GNU Toolchain 15.2.Rel1, checks each binary's identity record (platform, name and exact tag version), creates the GitHub release, and republishes the Pages site. The Pages job fetches the new release by its tag as well as listing all of them, since a release published seconds earlier may not be listed yet (v0.5.0 was not); if it cannot get the new release within a minute it fails rather than publish a site without it. If GitHub fails part way, for example an HTTP 500 creating the release, re-run the failed jobs. If only the Pages job failed, the release itself is complete: run the workflow by hand on `main` to publish the site, which also uses any later fix to the workflow (a re-run uses the tag's copy).

Each release holds `DaisyFX-<version>-stereo.bin`, `DaisyFX-<version>-amp.bin`, `release.json` (sizes and SHA-256 hashes) and `NOTICE.txt` (the GPL source link and the licences of everything in the firmware, including the display fonts as the OFL requires).

The Pages site is rebuilt from the published releases. It holds only the newest two versions, the latest and one to go back to (decided by the owner 2026-12-21: the only pedals are theirs, and older firmware does not work with the current app). Older versions stay on the [GitHub releases page](https://github.com/perspective-amplification/DaisyFX/releases), and their tags mark their source. The number is `--keep` in the workflow.

| Path | Contents |
| --- | --- |
| `/` | Landing page (`tools/site/index.html`) listing the releases |
| `firmware/index.json` | Release index, newest first: two releases |
| `firmware/<version>/` | Each of those releases' files |
| `link-test/` | The test page, which can update a pedal without a local server |

The site is at `https://perspective-amplification.github.io/DaisyFX/`. GitHub Pages allows cross-origin requests, and DaisyControl's own Pages site is on the same host. Release asset downloads from github.com cannot be fetched by a browser, which is why the app uses Pages.

One-time setup: in the repository settings, set Pages → Source to GitHub Actions. Run the workflow by hand to republish the site without building (for example after deleting a release).

`tools/release/make_release.py` does the checking and writes the files; it needs only Python 3. To try it locally, see its docstring.

### `index.json`

```json
{
  "schema": 1,
  "name": "DaisyFX",
  "releases": [
    {
      "version": "v0.2.0",
      "date": "2027-01-10",
      "source_url": "https://github.com/perspective-amplification/DaisyFX/tree/v0.2.0",
      "notice_url": "v0.2.0/NOTICE.txt",
      "files": [
        { "platform": "stereo", "platform_id": 1, "url": "v0.2.0/DaisyFX-v0.2.0-stereo.bin",
          "size": 251608, "sha256": "..." }
      ]
    }
  ]
}
```

URLs are relative to `index.json`. Apps must check `schema`, the size and the hash before using a file.

## Updating from the browser

Needs Chrome or Edge (WebUSB and Web Serial). On Windows, see the driver step below first.

1. Connect to the pedal on the test page (or in the app). `INFO` gives the pedal's firmware, version, platform and bootloader.
2. Choose a `.bin` file, or **Latest release** to download the newest release for the pedal's platform (size and hash are checked).
3. The page refuses a file without an identity record, for another platform or firmware, or too large for the 480 KB SRAM application limit. It warns if the pedal already runs that version. A file for the other platform is accepted only when the user has chosen to switch builds ([switching builds](#switching-builds)).
4. **Update pedal** sends `ENTER_BOOTLOADER`. The pedal restarts into the Daisy bootloader's update mode (USB `0483:df11`) and stays there.
5. The first time, the browser asks you to select the pedal in update mode. After that the page finds it automatically.
6. The page writes the file at `0x90040000`, erasing only the sectors it covers, then tells the bootloader to start it. This is the same as `make program-dfu`; the stored sounds, configuration and settings are not touched ([stored data](#stored-data)).

### Stored data

The storage area is never written by an update, so the stored sounds, configuration and settings stay where they are. What the new firmware makes of them:

- With no stored configuration, the pedal runs the new firmware's built-in one, and with no stored sound list (none is stored until a sound is saved or the list changed, from protocol version 22), its sounds. DaisyControl's Restore defaults returns a pedal to that.
- A newer release keeps them if it can still read them. While the only pedals are the owner's (decided 2026-12-15; [compatibility](protocol.md#compatibility)), a release may instead change a stored format with a deliberate reset, as its notes say ([storage compatibility rules](design/presets-and-storage.md#compatibility-rules)), so back up the sounds and the configuration in DaisyControl before updating. DaisyFX v1.0.0 to v1.1.0 kept them, migrating where a format changed.
- Going back to an older release is not promised to read what a newer one stored. Back up the sounds and the configuration first; nothing is erased, so updating forward again finds them.

### Switching builds

Every pedal runs either build, stereo or amp: they differ in routing, not hardware. An app may write the other platform's file in a normal update, but only when the user has chosen that build, never because of the file chosen, and with a confirmation that names the change (for example "from the stereo build to the amp build") and what it does to stored data. Every other check still applies: the identity record, the firmware name, the size, a release's hash, and the safety rules below. Without that choice, a file for the other platform is refused as before.

Stored data has one format on both builds, so a switch keeps it:

- The sounds and the configuration are kept and used as they are. Each chain is measured again at the next start, now on the new build, whose figures differ (the amp build runs a chain in mono); a chain at or over the keep level is left out, as at any startup ([configurations](design/configurations.md)).
- The settings are kept by ID ([global settings](design/presets-and-storage.md#global-settings)). The stereo build ignores the amp build's cab settings (IDs 4 to 6 and 11), and drops them the next time it writes its settings; the amp build then starts its cab from the defaults.
- The cab impulse responses are kept by both builds, though only amp plays them.

Recovery, which cannot ask the pedal, already has the user choose the build.

### Safety rules

`dfu-update.js` enforces these itself:

- It only writes the application region in external flash, from `0x90040000`. It never writes internal flash, where the bootloader lives: the pedal's BOOT and RESET buttons are not accessible, so a damaged bootloader could not be repaired without opening the pedal. Installing the bootloader stays a bench job (`make program-boot`).
- The last sector it erases must end at or before `0x90780000`, where the area reserved for presets and settings starts.
- The DFU interface's memory map must cover the region as writable and erasable.

## Windows driver

WebUSB needs the WinUSB driver for the bootloader's update mode; Windows does not install it by itself. Once per computer:

1. Put the pedal in update mode: on the test page, connect and click **Enter bootloader**.
2. Run [Zadig](https://zadig.akeo.ie/), choose **DFU in FS Mode**, select **WinUSB** and click **Replace Driver** (or **Install Driver**).

If Windows later reverts the driver, repeat this. On Windows 11, an installed Guillemot DFU driver can claim the device first; uninstall it and repeat. See the [Daisy wiki](https://github.com/electro-smith/DaisyWiki/wiki/Using-Zadig-to-Reset-USB-Driver-(Windows-Only)). Use a data cable, not a charge-only cable.

The serial link (the control protocol) uses Windows' built-in driver and needs no setup.

## Recovery

The Daisy bootloader runs before the firmware on every power-up and waits 2.5 seconds for an update. If there is no valid firmware it waits indefinitely. So a failed or broken update can be repaired without the BOOT button:

1. Choose the firmware file on the test page. It cannot ask the pedal, so make sure the file is for the right platform.
2. Remove all power from the Daisy Seed: unplug the USB cable and switch off the pedal's power supply. The Seed is powered by either, so switching off the supply alone does not restart it while USB is connected.
3. Click **Recover pedal**, then plug the USB cable back in. The Seed starts from USB power; the supply can stay off.
4. The page catches the bootloader during its 2.5-second window and writes the file. Switch the supply back on afterwards.

The page can only catch the pedal automatically if the browser was already allowed to use it in update mode, which happens during the first normal update. Do one normal update before relying on recovery. If the firmware was erased or never written, the bootloader waits indefinitely, and you can click **Select pedal in update mode** instead.

If recovery fails, `make program-dfu` works in the same window: with all power removed, start it just before plugging the USB cable back in.
