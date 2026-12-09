# Presets and QSPI storage

Sources: `preset.h/.cpp`, `core/storage/` and the preset/cache/flash methods in `perspective.cpp`.

## RAM model and interaction

The bank has 16 slots, each containing an occupied flag, the effect's type key (up to 15 characters), the effect's schema version, a 24-byte name (including terminator), a value count and up to 64 (node, parameter ID, float value) entries. Node 0 is the effect itself; only node 0 values are saved and applied at present. `PresetBank::Save()` clamps counts and terminates the copied name; out-of-range mutations are ignored. `Get()` falls back to slot zero for an invalid index.

Entering PRESET caches the current effect index and up to 64 parameter values, then loads the selected slot. Leaving restores that cache. An empty slot mutes the main audio path; the amp DI path continues. The preset edit menu supports SAVE, OVERWRITE, DELETE and CANCEL. Actions mark the slot in `pendingPresetSaves_`; the foreground loop writes one marked slot per pass. The app can also read and write slots (`GET_PRESET`, `PUT_PRESET`, `DELETE_PRESET` in the [protocol](../protocol.md)); those write straight away and reply with the result.

Loading looks the effect up by key. If no registered effect has that key, or its schema version differs from the preset's, the slot shows as invalid and mutes like an empty slot. Otherwise `ApplyPresetValues()` sets every parameter to its default, then applies the stored values by ID (IDs the effect does not have are ignored), followed by `Update()`. Hidden toggle parameters are stored like any other and consume storage capacity. Parameters beyond the 64-value limit are not preserved by either presets or the temporary mode cache. The mode cache itself holds values by position, which is safe because it lives only while the firmware runs.

## Flash format

The top 512 KiB of the 8 MiB QSPI device, `0x780000`-`0x7FFFFF`, is reserved for settings and presets; firmware updates never erase it (`tools/link-test/dfu-update.js`). Firmware is also stored in QSPI, below it (at most 480 KiB from `0x40000`).

| QSPI offset | Contents |
| --- | --- |
| `0x780000`-`0x7DEFFF` | Unused, reserved for global settings and chains |
| `0x7DF000`-`0x7FEFFF` | Preset slots: two 4 KiB sectors per slot, slot 0 first |
| `0x7FF000` | Format 2 bank (v0.2.0 and v0.3.0), read once to migrate and not written again |

Each slot is stored by `storage::SlotStore` (`core/storage/slotstore.h`) as a record in one of its two sectors, A and B. A sector starts with a 20-byte header, then the payload:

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

All values are little-endian. The payload is the preset record defined in the [protocol](../protocol.md#preset-record), so flash and backups share one portable format.

Saving a slot erases the sector that does not hold the newest valid copy, writes the payload, then the header with the next sequence number, and reads it all back. Loading uses the valid copy with the higher sequence number; a copy whose magic, slot, length or CRC does not check out is ignored. A save cut short by a power cut therefore leaves the previous copy in use, and only that save is lost. Deleting writes a record with the deleted flag. Each save erases one sector, so a slot's two sectors share the wear.

Writes switch QSPI from MEMORY_MAPPED to INDIRECT_POLLING mode and back (`storage::QspiFlash`), then invalidate the data cache over the changed bytes so the read-back sees flash. This relies on `BOOT_SRAM` execution: changing to execute-in-place QSPI firmware requires redesigning this operation. The foreground sets `switchingEffect_` around each write; the callback responds with passthrough on the main path, while amp cab processing continues. This is not a guarantee of inaudible flash writes or a synchronized audio suspension.

## Startup and migration

At startup each slot is read. A slot with a valid record whose contents do not decode, or with no valid copy, starts empty, and a warning is logged. If any slot has a valid copy (saved or deleted), the store is in use and nothing else happens; new factory presets are not merged into it.

If no slot has a valid copy, the store has never been set up. The firmware then reads the format 2 bank at `0x7FF000` if its magic (`PRST`) and version (2) match, and otherwise seeds the factory presets (Sandman in slot 0, taking its initialized defaults). It then writes all 16 slots, so the next start loads them. Presets saved by v0.1.0 (format 1) are not migrated.

The format 2 sector is left as it was, so firmware v0.3.0 or earlier flashed back sees its presets as they were before the migration, not later changes.

## Compatibility rules

- Saved effect identity is the type key. Registration order in `PopulateEffects()` can change freely; changing a key orphans its presets.
- Parameter identity is the ID given to `AddParameter()`. Order does not matter. A new parameter needs a new ID, and older presets give it its default. Reusing or renumbering an ID silently reinterprets values.
- Enum option ordering is persisted through the stored option index. Reordering options, or changing an existing parameter's meaning or range, needs a bump of that effect's schema version (`SetSchemaVersion()`), which invalidates its saved presets.
- A preset whose effect key or schema version does not match shows as invalid and mutes like an empty slot. It is kept, and a backup includes it.
- The record format has no version of its own. Changing it, or the slot header, needs a new slot format (`SlotStore::kFormat`) and a migration; the protocol version changes with the record.
- Global settings, current mode, expression volume state and current selection are not serialized.

## Limits

Presets saved from the app are checked against the effects (`CheckPreset()`): key, schema version, IDs and value ranges. Presets read from flash are checked only for a well-formed record, key and schema version; their values are applied as stored. A failed save from the pedal's own menu is logged but not shown on the display; the RAM copy keeps the new contents until restart.
