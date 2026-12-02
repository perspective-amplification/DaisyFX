# Presets and QSPI storage

Sources: `preset.h/.cpp` and the preset/cache/flash methods in `perspective.cpp`.

## RAM model and interaction

The bank has 16 slots, each containing an occupied flag, effect vector index, 24-byte name (including terminator), parameter count and up to 16 bare float values. `PresetBank::Save()` clamps counts and terminates the copied name; out-of-range mutations are ignored. `Get()` falls back to slot zero for an invalid index.

Entering PRESET caches the current effect index and up to 16 parameter values, then loads the selected slot. Leaving restores that cache. An empty slot mutes the main audio path; the amp DI path continues. The preset edit menu supports SAVE, OVERWRITE, DELETE and CANCEL. Actions request deferred persistence with `pendingFlashSave_`, serviced by the foreground loop.

Preset values are restored by positional parameter index and followed by `Update()`. Hidden toggle parameters are included in the same parameter list and consume storage capacity. Parameters beyond the 16-value limit are not preserved by either presets or the temporary mode cache.

## Flash format

| Location | Contents |
| --- | --- |
| QSPI offset `0x7FF000` | 32-bit magic `0x50525354` (`PRST`) |
| `0x7FF004` | 32-bit format version, currently 1 |
| `0x7FF008` onward | Native binary image of `PresetData[16]` |

Storage uses the last 4 KiB sector of the 8 MiB QSPI device. Firmware is also stored in QSPI, so retain the sector reservation when changing image layout or deployment. The payload uses native struct layout, including `bool`, `size_t` and padding; it is not a portable interchange format. Check `sizeof` and sector fit before changing the structs, toolchain ABI or capacity.

At startup a magic/version mismatch clears the bank and seeds factory defaults. The current factory table creates Sandman in slot zero by looking up the effect name and capturing its initialized defaults. Seeding alone does not immediately write flash. Existing valid banks are loaded without merging new factory presets.

Saving creates a static sector payload buffer, switches QSPI from MEMORY_MAPPED to INDIRECT_POLLING, erases the sector, writes the payload, and restores MEMORY_MAPPED mode. This relies on `BOOT_SRAM` execution: changing to execute-in-place QSPI firmware requires redesigning this operation. The foreground sets `switchingEffect_` around saving; the callback responds with passthrough on the main path, while amp cab processing continues. This is not a guarantee of inaudible flash writes or a synchronized audio suspension.

## Compatibility rules

- Saved effect identity is the index in `PopulateEffects()`. Reordering/removing registrations can load the wrong effect. Factory presets being looked up by name does not make saved user presets name-based.
- Parameter identity is `AddParameter()` order. Reordering, inserting or removing parameters can silently reinterpret values. Appending requires explicit handling of older, shorter parameter sets and defaults.
- Enum option ordering is also persisted indirectly through its numeric value. Reordering labels can change the meaning of saved values.
- Version 1 guards only the overall blob, not individual effect schemas or platform identity. Bumping the version invalidates the entire bank and seeds defaults; there is no migration implementation.
- Global settings, current mode, expression volume state and current selection are not serialized by this bank.

## Current robustness limits

The reader checks magic/version, but there is no CRC, per-effect schema identifier, portable encoding or transaction record. Field validity is not comprehensively checked at the storage boundary. The writer does not check QSPI operation results or read back data. Erase-and-rewrite has no second bank, so interrupted saves can lose presets or leave a partially written payload with a valid-looking header. These are proposed improvements, not assurances provided by the current format.
