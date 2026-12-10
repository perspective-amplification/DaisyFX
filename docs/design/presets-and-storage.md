# QSPI storage

Sources: `core/storage/`, and `LoadSounds()`, `LoadEffects()` and `LoadSettings()` in `perspective.cpp`.

The pedal stores three things in QSPI flash: the configuration, the sound list and the settings menu's values. Each is one slot of the slot store described here. Earlier firmware also stored presets; since sounds ([sounds](sounds.md)) replaced them, and once no pedal had presets left to convert, the firmware stopped reading them.

## Flash format

The top 512 KiB of the 8 MiB QSPI device, `0x780000`-`0x7FFFFF`, is reserved for storage; firmware updates never erase it (`tools/link-test/dfu-update.js`). Firmware is also stored in QSPI, below it (at most 480 KiB from `0x40000`).

| QSPI offset | Contents |
| --- | --- |
| `0x780000`-`0x7ACFFF` | Unused, reserved for global settings |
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

Saving a slot erases, in the copy that does not hold the newest valid record, the sectors the new record needs, writes the payload, then the header with the next sequence number, and reads it all back. Bytes past the record, left from a longer one, are not covered by the CRC. Loading uses the valid copy with the higher sequence number; a copy whose magic, slot, length or CRC does not check out is ignored. A save cut short by a power cut therefore leaves the previous copy in use, and only that save is lost. Deleting writes a record with the deleted flag. Saves alternate between the copies, so they share the wear.

Writes switch QSPI from MEMORY_MAPPED to INDIRECT_POLLING mode and back (`storage::QspiFlash`), then invalidate the data cache over the changed bytes so the read-back sees flash. This relies on `BOOT_SRAM` execution: changing to execute-in-place QSPI firmware requires redesigning this operation. The foreground sets `switchingEffect_` around each write; the callback responds with passthrough on the main path, while amp cab processing continues. This is not a guarantee of inaudible flash writes or a synchronized audio suspension.

## Compatibility rules

- Sounds identify their chain by type key, so changing a key orphans the sounds on it. The order of chains in the configuration can change freely.
- Parameter identity is the ID given to `AddParameter()`. Order does not matter. A new parameter needs a new ID, and older sounds give it its default. Reusing or renumbering an ID silently reinterprets values.
- Enum option ordering is persisted through the stored option index. Reordering options, or changing an existing parameter's meaning or range, needs a bump of that effect's schema version (`SetSchemaVersion()`), which makes its saved sounds invalid: they are kept and pass audio through.
- A record format change needs a new format number for that record, and a change to the slot header a new slot format (`SlotStore::kFormat`), each with a migration or a deliberate reset.
- The current mode, expression volume state and current selection are not serialized.

## Global settings

The settings menu's values are stored as one slot of the slot store at `0x7AD000`, one sector a copy (`globalsettings.h/.cpp`, `Perspective::LoadSettings()` and `SaveSettings()`). The record is a format byte (1), a count, then (ID u8, value f32) pairs. Each setting's ID is its stable index (`kSettingsParam...` in `perspective.h`): tuner reference 0, metronome level 1, metronome sound 2, bypass type 3, and on the amp build cab rolloff 4, presence 5 and level 6. Never renumber one; a new setting takes the next ID. An unknown ID is ignored, a missing one keeps its default and a value is clamped to its range, so a setting can be added without a migration and a record from the other build loads.

Leaving the settings menu writes the record if any value changed since entering it, with the effect passing audio through dry during the write, as a sound save does. Startup reads it after building the tuner and the cab sim and applies it through `ApplySettings()`, the same code leaving the menu runs. A record that does not read is logged and the defaults apply; a failed write is logged and the values apply until the next restart. Settings belong to the pedal, so configurations do not carry them, and the control protocol does not read or set them yet.
