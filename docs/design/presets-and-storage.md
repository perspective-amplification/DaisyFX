# Presets and QSPI storage

Sources: `preset.h/.cpp`, `core/storage/` and `LoadSounds()`, `ReadPresetsForConversion()` and `ReadLegacyPresets()` in `perspective.cpp`.

Since sounds ([sounds](sounds.md)) the pedal no longer plays or saves presets: it reads them once, when no sound list is stored, and converts them to sounds. The preset record remains the format `ApplySound()` applies values through, and the slot store also holds the sound list. This document describes the preset slots as earlier firmware wrote them.

## RAM model

The bank has 16 slots, each containing an occupied flag, the effect's type key (up to 15 characters), the effect's schema version, a 24-byte name (including terminator), a value count and up to 64 (node, parameter ID, float value) entries. Node 0 is the effect itself; only node 0 values are saved and applied at present. `PresetBank::Save()` clamps counts and terminates the copied name; out-of-range mutations are ignored. `Get()` falls back to slot zero for an invalid index.

`ApplyPresetValues()` sets every parameter to its default, then applies the stored values by ID (IDs the effect does not have are ignored); the caller runs `Update()`. Hidden toggle parameters are stored like any other and consume storage capacity. Parameters beyond the 64-value limit are not preserved.

## Flash format

The top 512 KiB of the 8 MiB QSPI device, `0x780000`-`0x7FFFFF`, is reserved for settings and presets; firmware updates never erase it (`tools/link-test/dfu-update.js`). Firmware is also stored in QSPI, below it (at most 480 KiB from `0x40000`).

| QSPI offset | Contents |
| --- | --- |
| `0x780000`-`0x7ACFFF` | Unused, reserved for global settings |
| `0x7AD000`-`0x7AEFFF` | The settings menu's values ([global settings](#global-settings)): one slot, two copies of one sector |
| `0x7AF000`-`0x7CEFFF` | The configuration ([configurations](configurations.md#storing-and-uploading)): one slot, two copies of sixteen sectors |
| `0x7CF000`-`0x7DEFFF` | The sound list ([sounds](sounds.md)): one slot, two copies of eight sectors |
| `0x7DF000`-`0x7FEFFF` | Preset slots: two 4 KiB sectors per slot, slot 0 first; read once to convert |
| `0x7FF000` | Format 2 bank (v0.2.0 and v0.3.0), read once to migrate and not written again |

Each slot is stored by `storage::SlotStore` (`core/storage/slotstore.h`) as a record in one of its two copies, A and B. A copy is one 4 KiB sector for presets, or several for a larger record (eight for the sound list, holding up to 32 KiB less the header); slot `n`'s copy `c` starts `(2n + c)` copies from the store's base. A copy starts with a 20-byte header, then the payload:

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

All values are little-endian. A preset slot's payload is the preset record defined in the [protocol](../protocol.md#preset-record), so flash and backups share one portable format.

Saving a slot erases, in the copy that does not hold the newest valid record, the sectors the new record needs, writes the payload, then the header with the next sequence number, and reads it all back. Bytes past the record, left from a longer one, are not covered by the CRC. Loading uses the valid copy with the higher sequence number; a copy whose magic, slot, length or CRC does not check out is ignored. A save cut short by a power cut therefore leaves the previous copy in use, and only that save is lost. Deleting writes a record with the deleted flag. Saves alternate between the copies, so they share the wear.

Writes switch QSPI from MEMORY_MAPPED to INDIRECT_POLLING mode and back (`storage::QspiFlash`), then invalidate the data cache over the changed bytes so the read-back sees flash. This relies on `BOOT_SRAM` execution: changing to execute-in-place QSPI firmware requires redesigning this operation. The foreground sets `switchingEffect_` around each write; the callback responds with passthrough on the main path, while amp cab processing continues. This is not a guarantee of inaudible flash writes or a synchronized audio suspension.

## Startup and conversion

Only when no sound list is stored are the presets read, to convert them ([sounds](sounds.md#startup)). Each slot is read; a slot whose record does not decode, or with no valid copy, is empty. If no slot has a valid copy (saved or deleted), the slots were never set up, and the format 2 bank at `0x7FF000` is read instead if its magic (`PRST`) and version (2) match. Presets saved by v0.1.0 (format 1) are not converted.

Nothing is written to the preset slots or the format 2 sector, so earlier firmware flashed back finds its presets as they were.

## Compatibility rules

- Saved effect identity is the type key. The order of chains in the configuration can change freely; changing a key orphans its presets.
- Parameter identity is the ID given to `AddParameter()`. Order does not matter. A new parameter needs a new ID, and older presets give it its default. Reusing or renumbering an ID silently reinterprets values.
- Enum option ordering is persisted through the stored option index. Reordering options, or changing an existing parameter's meaning or range, needs a bump of that effect's schema version (`SetSchemaVersion()`), which invalidates its saved presets.
- A preset whose effect key or schema version does not match becomes an invalid sound when converted: it is kept, and passes audio through.
- The record format has no version of its own. Changing it, or the slot header, needs a new slot format (`SlotStore::kFormat`) and a migration; the protocol version changes with the record.
- Global settings, current mode, expression volume state and current selection are not serialized.

## Limits

Presets read from flash are checked only for a well-formed record; a sound's key and schema version are checked when it is selected, and its values are applied as stored, clamped by each parameter.

## Global settings

The settings menu's values are stored as one slot of the slot store at `0x7AD000`, one sector a copy (`globalsettings.h/.cpp`, `Perspective::LoadSettings()` and `SaveSettings()`). The record is a format byte (1), a count, then (ID u8, value f32) pairs. Each setting's ID is its stable index (`kSettingsParam...` in `perspective.h`): tuner reference 0, metronome level 1, metronome sound 2, bypass type 3, and on the amp build cab rolloff 4, presence 5 and level 6. Never renumber one; a new setting takes the next ID. An unknown ID is ignored, a missing one keeps its default and a value is clamped to its range, so a setting can be added without a migration and a record from the other build loads.

Leaving the settings menu writes the record if any value changed since entering it, with the effect passing audio through dry during the write, as a sound save does. Startup reads it after building the tuner and the cab sim and applies it through `ApplySettings()`, the same code leaving the menu runs. A record that does not read is logged and the defaults apply; a failed write is logged and the values apply until the next restart. Settings belong to the pedal, so configurations do not carry them, and the control protocol does not read or set them yet.
