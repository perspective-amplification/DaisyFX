# Sounds

Status: roadmap phase 7. Sounds on the pedal and in the control app (protocol version 6) are in place (December 2026). DaisyControl, in its own repository, does not use them yet.

Sources: `sounds.h/.cpp`, the sound functions in `perspective.cpp` (`LoadSounds()`, `SelectSound()`, the sound menu), `core/config/` (the sound and sound list records) and `core/storage/slotstore.*`.

## The list

A sound is a chain with the values to apply to it: the same record as a sound in a [configuration](configurations.md) (`config::Sound`), with a chain key, a name, flags, the chain's schema version and up to 64 (node, parameter ID, value) entries. The pedal steps through one list of up to 64 sounds. It replaces the effect mode, the preset mode and the 16 preset slots of earlier firmware.

A sound saved from the pedal stores every parameter of its chain except internal ones, as a preset did, and then the chain's editable inner parameters ([chains](chains.md#inner-parameters)) that differ from their defaults, while it has room (`CaptureSound()`; any left out are logged). Applying a sound sets each editable inner parameter to its saved value or its default, so one sound's inner settings do not carry into the next. A sound with no values, as in the built-in configuration, plays the chain at its defaults.

## Startup

1. If the stored list (below) is valid, the pedal uses it. A sound whose chain is not built, or whose values were saved with another schema version, is kept and shows as invalid.
2. Otherwise it makes a list and stores it:
   - the presets saved by earlier firmware come first, in slot order, read from the preset slots or, if those were never set up, from the format 2 bank;
   - a preset whose values all equal its chain's defaults, such as the factory Sandman preset, is left out, since the configuration's own sound for that chain plays the same;
   - then the configuration's sounds, the last of them dropped if the list would pass 64.

   The preset slots are read, not changed, so firmware from before sounds flashed back finds its presets as they were.
3. The pedal starts at sound 1, every time.

## Switching

Footswitch 1 steps to the next sound and footswitch 2 to the previous one, both wrapping. `SelectSound()`:

- If the sound's chain differs from the current one, switches to it as effect switching always has (`OnSelected()`, audio passing through dry from the start of the switch until the values are applied).
- Sets every parameter to its default, then the sound's values (`ApplySound()`, which uses `ApplyPresetValues()`), and runs `Update()`. On the same chain the chain keeps playing, so delay and reverb tails carry over; the values are applied and `Update()` runs through `UpdateCurrentEffect()`, with audio held off.
- Carries the tempo over: unless the sound has the use-tempo flag (`kSoundUseTempo`), the tempo playing before is applied with `SetTempo()`, as tap tempo does, reaching a chain's tempo control or its children's. The tempo is noted on leaving a sound with a tempo parameter and on each tap, so it survives passing through sounds with no tempo. Before any is known, a sound plays its own.
- Re-arms knob pickup and clears the parameter selection.

The title row shows `3/24 Sandman solo`: the position, the count and the sound's name, or its chain's name if it has none. Once the values differ from the saved sound (`SoundDiffers()`), an `*` follows; the tempo does not count unless the sound uses its own. Edits are not kept: leaving the sound and coming back applies its saved values.

An invalid sound shows `?? Invalid ??`, leaves no current effect and passes audio through dry (earlier firmware muted an empty or invalid preset). The controls other than the footswitches do nothing while it is selected. On the amp, channel 2 carries on through the cab simulator throughout.

## The sound menu

Holding footswitch 1 opens the menu in the bottom row; holding it again leaves without changing anything. Encoder 2 turns through the items and its push chooses one.

| Item | Effect |
| --- | --- |
| Save | Stores the current values in this sound |
| Save as new | Stores them in a new sound after this one, named after it (`Lead 2`, `Lead 3`); this sound keeps its saved values |
| New sound | Turn to choose a chain, push to add a sound on it at its defaults after this one |
| Move | Turn to move the sound up or down the list, push to keep it there; holding footswitch 1 puts it back |
| Revert | Applies the saved values again |
| Delete | Push again to confirm; turning away cancels. The last sound cannot be deleted |

The list holds 64 sounds; Save as new and New sound show `List full` when it is full. Save and Save as new show `Invalid` on an invalid sound. While the menu is open, footswitches 1 and 2 do not step through sounds, the knobs, encoder 1 and parameter editing do nothing, and the tuner and settings cannot be entered; bypass, tap tempo, the metronome and expression volume (footswitches 3 and 4) keep working.

A change is written to flash from the foreground loop after the menu action, with audio passing through dry during the write. A full list erases seven sectors; how long that takes on the pedal has not been measured. A failed write is logged; the list in RAM keeps the change until restart.

## Storage

The list is one record, stored as a single slot by `storage::SlotStore` at `0x7CF000`-`0x7DEFFF`, below the preset slots ([presets and storage](presets-and-storage.md)). The slot has two copies of eight 4 KiB sectors each, so a list of up to 32 KiB less the header fits; a save erases only the sectors the record needs in the copy it writes.

| Field | Type | Notes |
| --- | --- | --- |
| format | u8 | `config::kSoundListFormat`, 1 |
| count | u8 | Sounds, 1-64 |
| sounds | | Each as in a configuration record |

The longest list, 64 sounds of 64 values each with the longest key and name, is 27,394 bytes (`config::kMaxSoundListBytes`).

## Control app

Protocol version 6 ([sounds](../protocol.md#sounds)) reads the list in pages (`GET_SOUNDS`), replaces it whole (`PUT_SOUNDS`), selects a sound (`SELECT_SOUND`) and saves the current one (`SAVE_SOUND`). `STATE` reports the sound's position, the count and whether the values differ from the saved sound.

- Reading: the list is encoded into a buffer in external RAM once per list version, which changes with every change to the list, so pages are consistent and an app can tell if the list changed between them.
- Replacing: pages collect in a second buffer in external RAM (`SoundListUpload`). The last page is decoded and checked (`FindUnfitSound()`): the sounds that would be invalid at startup are kept as invalid, those whose values do not fit a matching chain refuse the whole list. The pedal writes the list before replying and keeps the previous one if the write fails, then selects the sound at the same position.
- `SAVE_SOUND` is the menu's Save, written before replying.
- `SELECT_EFFECT` still selects the first valid sound on that chain. `SET_PARAMETER`, `SELECT_SOUND`, `PUT_SOUNDS` and `SAVE_SOUND` are refused with `BAD_STATE` while the sound menu is open.
- `LOAD_PRESET`, `GET_PRESET`, `PUT_PRESET` and `DELETE_PRESET` reply `NOT_SUPPORTED`.

The test page (`tools/link-test/index.html`) lists the sounds, backs them up to a JSON file and restores one, and its live panel selects and saves sounds and shows the edited flag.

## Tests

`tests/host/storagetests.cpp` covers multi-sector slots (a record larger than a sector, erasing only what it needs, a power cut during a long write). `tests/host/configtests.cpp` covers the sound list record, capturing, applying and comparing values, tempo parameters, names for copies, converting presets, reading the list in pages, collecting an upload and what an uploaded list may hold. Switching, the menu and flash writes need checking on the pedal.
