# QSPI storage

Sources: `core/storage/`, `pedal/pedalstore.h/.cpp`, `EffectBuilder::Build()` (the configuration), `SoundList::Load()` (the sound list) and `PedalSettings::Load()` (the settings).

The pedal stores three things in QSPI flash: the configuration, the sound list and the settings menu's values. Each is one slot of the slot store described here, at a fixed address. `PedalStore` holds the three stores and their addresses, encodes and decodes the sound list and the settings on the way, and, for a write made with `dry`, sets the flag the audio callback reads (`switchingEffect_`) so audio passes through dry while it takes, then puts the flag back as it was. `Perspective` decides when to write and what to do when a write fails. Earlier firmware also stored presets; since sounds ([sounds](sounds.md)) replaced them, and once no pedal had presets left to convert, the firmware stopped reading them.

## Flash format

The top 512 KiB of the 8 MiB QSPI device, `0x780000`-`0x7FFFFF`, is reserved for storage; firmware updates never erase it (`tools/link-test/dfu-update.js`). Firmware is also stored in QSPI, below it (at most 480 KiB from `0x40000`).

| QSPI offset | Contents |
| --- | --- |
| `0x780000`-`0x79FFFF` | The cab impulse responses ([below](#cab-impulse-responses)): eight slots, two copies of two sectors each |
| `0x7A0000`-`0x7ACFFF` | Unused, reserved for global settings |
| `0x7AD000`-`0x7AEFFF` | The settings menu's values ([global settings](#global-settings)): one slot, two copies of one sector |
| `0x7AF000`-`0x7CEFFF` | The configuration ([configurations](configurations.md#storing-and-uploading)): one slot, two copies of sixteen sectors |
| `0x7CF000`-`0x7DEFFF` | The sound list ([sounds](sounds.md)): one slot, two copies of eight sectors |
| `0x7DF000`-`0x7FFFFF` | Unused. Earlier firmware kept presets here (16 slots of two sectors a copy, and the format 2 bank at `0x7FF000`); nothing reads or writes it now, so firmware from before sounds flashed back finds its presets as they were |

Each slot is stored by `storage::SlotStore` (`core/storage/slotstore.h`) as a record in one of its two copies, A and B. A copy is one 4 KiB sector, or several for a larger record (sixteen for the configuration, eight for the sound list, holding up to 32 KiB less the header); slot `n`'s copy `c` starts `(2n + c)` copies from the store's base. A copy starts with a 20-byte header, then the payload:

| Field | Type | Notes |
| --- | --- | --- |
| magic | u32 | `0x544F4C53` (`SLOT`) |
| format | u16 | 1 |
| slot | u8 | Which slot this belongs to |
| flags | u8 | Bit 0: slot deleted (no payload) |
| sequence | u32 | Increases with each save of the slot |
| length | u16 | Payload bytes |
| reserved | u16 | 0 |
| CRC | u32 | CRC-32 (IEEE) of the 16 bytes before it and the payload |

All values are little-endian. A slot's payload is the record the control protocol carries for it: the configuration record, the sound list record, or the settings record below.

Saving a slot erases, in the copy that does not hold the newest valid record, the sectors the new record needs, writes the payload, then the header with the next sequence number, and reads it all back. Bytes past the record, left from a longer one, are not covered by the CRC. Loading uses the valid copy with the higher sequence number; a copy whose magic, slot, length or CRC does not check out is ignored. A save cut short by a power cut therefore leaves the previous copy in use, and only that save is lost. Deleting writes a record with the deleted flag (`RESTORE_DEFAULTS`, for the sound list and the configuration). Saves alternate between the copies, so they share the wear.

Writes switch QSPI from MEMORY_MAPPED to INDIRECT_POLLING mode and back (`storage::QspiFlash`), then invalidate the data cache over the changed bytes so the read-back sees flash. This relies on `BOOT_SRAM` execution: changing to execute-in-place QSPI firmware requires redesigning this operation. The foreground sets `switchingEffect_` around each write; the callback responds with passthrough on the main path, while amp cab processing continues. This is not a guarantee of inaudible flash writes or a synchronized audio suspension.

## Compatibility rules

- Sounds identify their chain by type key, so changing a key orphans the sounds on it. The order of chains in the configuration can change freely.
- Parameter identity is the ID given to `AddParameter()`. Order does not matter. A new parameter needs a new ID, and older sounds give it its default. Reusing or renumbering an ID silently reinterprets values.
- Enum option ordering is persisted through the stored option index. Reordering options, or changing an existing parameter's meaning or range, needs a bump of that effect's schema version (`SetSchemaVersion()`), which makes its saved sounds invalid: they are kept and pass audio through. While the only pedals are the owner's (decided 2026-12-15; [compatibility](../protocol.md#compatibility)), an effect may be changed this way, saying so in the release notes; DaisyFX v1.0.0 to v1.1.0 changed a released effect only by adding parameters or as a new effect type, or with a migration.
- A record format change needs a new format number for that record, and a change to the slot header a new slot format (`SlotStore::kFormat`), each with a migration or a deliberate reset, which the release notes say, so the sounds and configuration are backed up in DaisyControl first ([firmware update](../firmware-update.md#stored-data)). A reset is allowed while the only pedals are the owner's (decided 2026-12-15); DaisyFX v1.0.0 to v1.1.0 required a migration.
- Going back to an older firmware is not promised to read what a newer one stored; nothing is erased, so going forward again finds it.
- The current mode, expression volume state and current selection are not serialized.

## Global settings

The settings menu's values are stored as one slot of the slot store at `0x7AD000`, one sector a copy (`globalsettings.h/.cpp`; `PedalSettings`, which holds the settings and decides when to write them; `PedalStore`, which writes them). The record is a format byte (1), a count, then (ID u8, value f32) pairs. Each setting has a stable ID (`settings::kId...` in `globalsettings.h`): tuner reference 0, metronome level 1, metronome sound 2, bypass type 3, on the amp build cab rolloff 4, presence 5 and level 6, then on both builds Start On 7 (first or last sound), the sound to start on 8 (internal: not shown or set by the app), and the expression pedal's heel 9 and toe 10 (fractions of the input's range), and on the amp build what the cab plays through, 11 (0 the filters, else an impulse response's slot, from 1). Never renumber one; a new setting takes the next ID. An unknown ID is ignored, a missing one keeps its default and a value is clamped to its range, so a setting can be added without a migration and a record from the other build loads.

Leaving the settings menu writes the record if any value changed since entering it, with the effect passing audio through dry during the write, as a sound save does. Startup reads it after building the tuner and the cab sim and applies it through `ApplySettings()`, the same code a change in the menu or from the app runs. A record that does not read is logged and the defaults apply; a failed write is logged and the values apply until the next restart. Settings belong to the pedal, so configurations do not carry them. The control app reads and sets them by ID (`GET_SETTINGS`, `SET_SETTING`, [protocol](../protocol.md#settings) version 11).

Two writes are held for a quiet moment instead of happening at once, because a write passes audio through dry: a change from the app, written two seconds after the last one, and the sound to start on, written once the pedal has stayed on another sound for five seconds while Start On is Last. Either goes when the pedal has been quiet for a second, input and output below about -60 dBFS (`settings::QuietWrite`, run by `PedalSettings::ServiceWrite()`; the audio callback keeps the loudest sample for it, a couple of comparisons a sample). Entering the tuner writes a held change at once, without passing audio dry, since the tuner mutes the output. Leaving the settings menu writes everything, a held change from the app included. So a sound chosen and powered off within seconds, or before a quiet moment, is not the one the pedal starts on.

At startup, with Start On set to Last, the pedal starts on the stored sound if the list still has one at that position, otherwise on sound 1. Positions follow the list: moving or deleting a sound before it changes which sound that is.

## Expression pedal calibration

The expression input reads a fraction of its range; heel and toe settings map their span to 0-1 (`Knob::SetOffset()`, `SetScale()`, applied by `PedalSettings::ApplyExpressionCalibration()` with the other settings). They default to 30% and 95%, the sweep measured on the first pedal, which was fixed in code before version 11. In the settings menu, pushing encoder 1 with the `Exp Pedal` row selected starts a sweep: the title row shows `Sweep pedal` and the lowest and highest readings so far; rock the pedal from heel to toe and push encoder 1 again. The readings, with 2% trimmed off each end so the ends are reached reliably, become heel and toe (`settings::ExpSweep`). A sweep spanning less than 20% once trimmed shows `Sweep too short` and keeps the previous calibration; leaving the menu during a sweep keeps it too. The row shows the range, for example `30-95%`. The app can set heel and toe directly; it is refused a pair less than 20% apart, or either while a sweep is under way, and a stored pair like that is replaced by the defaults when applied.

## Cab impulse responses

Each slot holds one record as `PUT_CAB_IR` sends it ([protocol](../protocol.md#put_cab_ir-0x37)): a format byte (1), a name, a gain and up to 2048 samples of 24 bits (`core/config/cabir.h`), at most 6175 bytes of the 8172 a copy holds. `CabIrs` (`pedal/cabirs.h`) reads what the slots hold at startup, and the samples only when the cab switches to them. An upload writes the older copy, so a power cut in it leaves the slot as it was; `DELETE_CAB_IR` erases both.

Both builds keep them, though only amp plays them. Restoring the defaults leaves them, as it does the settings: the pedal cannot send an IR back, so one deleted by mistake could not be backed up first.
