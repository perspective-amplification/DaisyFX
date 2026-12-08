# Presets and QSPI storage

Sources: `preset.h/.cpp` and the preset/cache/flash methods in `perspective.cpp`.

## RAM model and interaction

The bank has 16 slots, each containing an occupied flag, the effect's type key (up to 15 characters), the effect's schema version, a 24-byte name (including terminator), a parameter count and up to 16 (parameter ID, float value) pairs. `PresetBank::Save()` clamps counts and terminates the copied name; out-of-range mutations are ignored. `Get()` falls back to slot zero for an invalid index.

Entering PRESET caches the current effect index and up to 16 parameter values, then loads the selected slot. Leaving restores that cache. An empty slot mutes the main audio path; the amp DI path continues. The preset edit menu supports SAVE, OVERWRITE, DELETE and CANCEL. Actions request deferred persistence with `pendingFlashSave_`, serviced by the foreground loop.

Loading looks the effect up by key. If no registered effect has that key, or its schema version differs from the preset's, the slot shows as invalid and mutes like an empty slot. Otherwise `ApplyPresetValues()` sets every parameter to its default, then applies the stored values by ID (IDs the effect does not have are ignored), followed by `Update()`. Hidden toggle parameters are stored like any other and consume storage capacity. Parameters beyond the 16-value limit are not preserved by either presets or the temporary mode cache. The mode cache itself holds values by position, which is safe because it lives only while the firmware runs.

## Flash format

| Location | Contents |
| --- | --- |
| QSPI offset `0x7FF000` | 32-bit magic `0x50525354` (`PRST`) |
| `0x7FF004` | 32-bit format version, currently 2 |
| `0x7FF008` onward | Native binary image of `PresetData[16]` |

Storage uses the last 4 KiB sector of the 8 MiB QSPI device. Firmware is also stored in QSPI, so retain the sector reservation when changing image layout or deployment. The payload uses native struct layout, including `bool` and padding; it is not a portable interchange format. A `static_assert` checks that the bank fits the sector (2,824 bytes of 4 KiB at present); check `sizeof` before changing the structs, toolchain ABI or capacity.

At startup a magic/version mismatch clears the bank and seeds factory defaults. The current factory table creates Sandman in slot zero by looking up the effect key and capturing its initialized defaults. Seeding alone does not immediately write flash. Existing valid banks are loaded without merging new factory presets.

Saving creates a static sector payload buffer, switches QSPI from MEMORY_MAPPED to INDIRECT_POLLING, erases the sector, writes the payload, and restores MEMORY_MAPPED mode. This relies on `BOOT_SRAM` execution: changing to execute-in-place QSPI firmware requires redesigning this operation. The foreground sets `switchingEffect_` around saving; the callback responds with passthrough on the main path, while amp cab processing continues. This is not a guarantee of inaudible flash writes or a synchronized audio suspension.

## Compatibility rules

- Saved effect identity is the type key. Registration order in `PopulateEffects()` can change freely; changing a key orphans its presets.
- Parameter identity is the ID given to `AddParameter()`. Order does not matter. A new parameter needs a new ID, and older presets give it its default. Reusing or renumbering an ID silently reinterprets values.
- Enum option ordering is persisted through the stored option index. Reordering options, or changing an existing parameter's meaning or range, needs a bump of that effect's schema version (`SetSchemaVersion()`), which invalidates its saved presets.
- The format version guards the overall layout, not platform identity. Bumping it invalidates the entire bank; there is no migration implementation. Firmware that finds another version seeds the factory presets in RAM only and does not write flash, so the old data stays until the first save replaces it (and reappears if the earlier firmware is flashed back before then). Version 2 introduced keys and IDs.
- Global settings, current mode, expression volume state and current selection are not serialized by this bank.

## Current robustness limits

The reader checks magic/version and each preset's effect key and schema version, but there is no CRC, portable encoding or transaction record. Field validity is not comprehensively checked at the storage boundary. The writer does not check QSPI operation results or read back data. Erase-and-rewrite has no second bank, so interrupted saves can lose presets or leave a partially written payload with a valid-looking header. These are proposed improvements, not assurances provided by the current format.
