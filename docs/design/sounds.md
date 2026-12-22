# Sounds

Status: roadmap phase 7. Sounds on the pedal and in the control app (protocol version 6) are in place (December 2026), and DaisyControl, in its own repository, uses them.

Sources: `sounds.h/.cpp`, `pedal/soundlist.h/.cpp` (the list, which sound plays, edits, storing and the sound menu), `Perspective::SelectSound()` (switching to a sound), `core/config/` (the sound and sound list records) and `core/storage/slotstore.*`.

## The list

A sound is a chain with the values to apply to it: the same record as a sound in a [configuration](configurations.md) (`config::Sound`), with a chain key, a name, flags, the chain's schema version and up to 64 (node, parameter ID, value) entries. The pedal steps through one list of up to 64 sounds. It replaces the effect mode, the preset mode and the 16 preset slots of earlier firmware; their presets are not read.

A sound saved from the pedal stores every parameter of its chain except internal ones, and then the chain's editable inner parameters ([chains](chains.md#inner-parameters)) that differ from their defaults, while it has room (`CaptureSound()`; any left out are logged). Applying a sound sets each editable inner parameter to its saved value or its default, so one sound's inner settings do not carry into the next. A sound with no values, as in the built-in configuration, plays the chain at its defaults.

## Startup

1. If the stored list (below) is valid, the pedal uses it. A sound whose chain is not built, or whose values were saved with another schema version, is kept and shows as invalid. So, from protocol version 15, is a sound whose chain is built with the same schema version but whose values do not fit it (`CheckSound()`: a parameter ID the chain lacks, or a value it cannot take), which only an uploaded configuration can store, since `PUT_SOUNDS` refuses one; before, such a sound was played with whatever its values did. `SoundList::LogInvalid()` logs each invalid sound, its position, name and why, and the count.
2. Otherwise it uses the configuration's sounds as the list, the last of them dropped if there are more than 64, without storing them. The list is stored the first time it changes (a save, the sound menu, `PUT_SOUNDS`), or when a configuration without sounds is uploaded, which must leave the list as it is (`SoundList::EnsureStored()`). So a pedal whose sounds nobody has changed gets a new firmware's built-in sounds with its chains; before protocol version 22 the first startup stored them, and they stayed. `RESTORE_DEFAULTS` deletes a stored list ([configurations](configurations.md#storing-and-uploading)).
3. The pedal starts at sound 1, or with the Start On setting at Last, the last sound used, if the list still has it ([storage](presets-and-storage.md#global-settings)).

## Switching

Footswitch 1 steps to the next sound and footswitch 2 to the previous one, both wrapping. `SelectSound()`:

- If the sound's chain differs from the current one, switches to it as effect switching always has (`OnSelected()`, audio passing through dry from the start of the switch until the values are applied). The chain left has its delay lines and reverb cleared from the foreground, so coming back to it later plays none of what it held ([leaving an effect](audio-and-effects.md#leaving-an-effect)).
- Sets every parameter to its default, then the sound's values (`ApplySound()`), and runs `Update()`. On the same chain the chain keeps playing, so delay and reverb tails carry over; the values are applied and `Update()` runs through `UpdateCurrentEffect()`, with audio held off.
- Carries the tempo over: unless the sound has the use-tempo flag (`kSoundUseTempo`), the tempo playing before is applied with `SetTempo()`, as tap tempo does, reaching a chain's tempo control or its children's. The tempo is noted on leaving a sound with a tempo parameter and on each tap, so it survives passing through sounds with no tempo. Before any is known, a sound plays its own.
- Re-arms knob pickup and clears the parameter selection.

The title row shows `3/24 Sandman solo`: the position, the count and the sound's name, or its chain's name if it has none. Once the values differ from the saved sound (`SoundDiffers()`), an `*` follows; the tempo does not count unless the sound uses its own. Edits are not kept: leaving the sound and coming back applies its saved values.

An invalid sound (`SoundIsPlayable()` false: any of the three reasons under [startup](#startup)) shows `?? Invalid ??`, leaves no current effect and passes audio through dry (earlier firmware muted an empty or invalid preset). The controls other than the footswitches do nothing while it is selected. On the amp, channel 2 carries on through the cab simulator throughout.

## The sound menu

Holding footswitch 1 opens the menu in the bottom row; holding it again leaves without changing anything. Encoder 2 turns through the items and encoder 1's push chooses one (button 4, the push that otherwise starts and ends editing; checked on the pedal on 2026-12-11). "Push" below is that push.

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

The list is one record, stored as a single slot by `storage::SlotStore` at `0x7CF000`-`0x7DEFFF` ([storage](presets-and-storage.md)). The slot has two copies of eight 4 KiB sectors each, so a list of up to 32 KiB less the header fits; a save erases only the sectors the record needs in the copy it writes.

| Field | Type | Notes |
| --- | --- | --- |
| format | u8 | `config::kSoundListFormat`, 1 |
| count | u8 | Sounds, 1-64 |
| sounds | | Each as in a configuration record |

The longest list, 64 sounds of 64 values each with the longest key and name, is 27,394 bytes (`config::kMaxSoundListBytes`).

## Control app

Protocol version 6 ([sounds](../protocol.md#sounds)) reads the list in pages (`GET_SOUNDS`), replaces it whole (`PUT_SOUNDS`), selects a sound (`SELECT_SOUND`) and saves the current one (`SAVE_SOUND`). `STATE` reports the sound's position, the count, whether the sound is invalid (flag bit 1, with effect index 255), whether the values differ from the saved sound and (protocol version 15) whether the sound menu is open (flag bit 6). Opening or closing the menu changes `STATE`'s bytes (bit 6, and the selected row goes to 255), so a subscribed app is sent it; the mode stays 0 (play).

- Reading: the list is encoded into a buffer in external RAM once per list version, which changes with every change to the list, so pages are consistent and an app can tell if the list changed between them. From protocol version 16 the version starts at a random value at each startup (`SoundListVersionStart()` of `daisy::Random::GetValue()`, 1 if the RNG gives 0, set by `Perspective::Init()` before the list loads), so a version an app read before a restart does not match the list after it, except by a 1 in 65536 chance.
- Replacing: each page names the list version it replaces (protocol version 15). Pages collect in a second buffer in external RAM (`SoundListUpload`, through `link::PagedUpload::AcceptVersioned()`); a page whose version is not the list's current one gets `CHANGED`, the pages collected so far are discarded and nothing is written, so a list changed on the pedal after the app read it is not overwritten. The check cannot be skipped. The last page is decoded and checked (`FindUnfitSound()`): sounds whose chain is not built or that have another schema version are kept as invalid, and one whose values do not fit a chain built with its schema version refuses the whole list. The pedal writes the list before replying and keeps the previous one if the write fails, then selects the sound at the same position.
- `PUT_CONFIGURATION` also names the list version (protocol version 16): a configuration with sounds is refused with `CHANGED` if the list has changed since, and nothing is written ([configurations](configurations.md#storing-and-uploading)).
- `SAVE_SOUND` is the menu's Save, written before replying.
- `SELECT_EFFECT` still selects the first valid sound on that chain, `SELECT_SOUND` selects an invalid sound as the footswitches do, and passes audio through. `SET_PARAMETER`, `SELECT_SOUND`, `PUT_SOUNDS` and `SAVE_SOUND` are refused with `BAD_STATE` while the sound menu is open.
- The preset messages (`LOAD_PRESET`, `GET_PRESET`, `PUT_PRESET`, `DELETE_PRESET` and `PRESET`) are retired from protocol version 17: the pedal answers them `UNKNOWN_TYPE`, as any type it does not handle, and the numbers stay reserved. From version 6 to 16 it replied `NOT_SUPPORTED`.

The test page (`tools/link-test/index.html`) lists the sounds, backs them up to a JSON file and restores one, and its live panel selects and saves sounds and shows the edited flag and the open menu. A restore reads the pedal's list first, shows it, and sends its list version; `CHANGED` is reported as the list having changed since.

## Tests

`tests/host/storagetests.cpp` covers multi-sector slots (a record larger than a sector, erasing only what it needs, a power cut during a long write), and `tests/host/pedalstoretests.cpp` storing and loading the list at its address. `tests/host/configtests.cpp` covers the sound list record, capturing, applying and comparing values, tempo parameters, names for copies, checking a sound's values, which sounds are playable (an unfit one is not, as an unfit configuration sound at startup), reading the list in pages, collecting an upload, its list version check and what an uploaded list may hold. `tests/host/describetests.cpp` covers the `STATE` flags, the sound menu's bit included. Switching, the menu and flash writes need checking on the pedal.
