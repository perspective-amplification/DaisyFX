# Chain and configuration JSON

Chains and configurations are written as JSON: the standard chains in the chain library [DaisyChains](https://github.com/perspective-amplification/DaisyChains), one chain to a file, the built-in configuration in `configs/default.json`, the examples in `configs/examples/`, and DaisyControl's files. `tools/chains/chainc.py` compiles them into the binary records the pedal reads: the [chain record](../protocol.md#chain-record) and the configuration record ([configurations](configurations.md#record)). This document is the reference for that compilation. Another tool, such as DaisyControl, that reads and writes this JSON must produce the same record bytes as `chainc.py` for the same file.

```sh
python tools/chains/chainc.py                                # writes effects/defaultconfiguration.h
python tools/chains/chainc.py --check                        # fails if that header is out of date
python tools/chains/chainc.py --chains ../DaisyChains/chains # the DaisyChains checkout to compare the standard chains with (this is the default)
python tools/chains/chainc.py --config my.json --out my.bin  # a configuration record, to upload
python tools/chains/chainc.py --chain a.json b.json         # checks chain files from anywhere, such as a library
```

## Conventions

- Every object may have a `"note"` field, free text for readers. It is ignored and never reaches the record.
- Any other field not listed here is an error. A chain may also have `format`, `author`, `licence` and `requires` ([Credits and versions](#credits-and-versions)), which never reach the record either.
- **Numbers** are JSON numbers. `true` and `false` are not accepted where a number is expected. Floats are written as IEEE 754 single precision (`struct.pack("<f")`), little-endian, so a value is rounded to the nearest `f32`. Some fields, marked *truncated*, are converted with Python's `int()`: a fractional value is cut toward zero without an error. The value must then fit its byte (0-255), or the script fails.
- **Type keys** use `a`-`z`, `0`-`9` and `_`, are 1-15 characters, and are written as a string.
- **Text** (names, option labels) is printable ASCII (`0x20`-`0x7E`). Names are 1-23 characters unless marked as allowed to be empty. Option display strings are 1-15 characters.
- **Strings in the record** are a length byte followed by the ASCII characters, with no terminator.
- Integers in the record are little-endian.

The pedal checks the record again when it decodes or builds it (`core/chain/chain.cpp`, `core/config/config.cpp`, `ChainEffect`). Whether a (node, parameter ID) exists on an effect, and whether a value is in that parameter's range, is checked only by the pedal and the host tests, which know the effects. `chainc.py` checks structure and references.

## A chain

One chain is a JSON object. In a chain library's `chains/` each file holds one chain and is named for its key (`sandman.json`). A configuration can also write a chain out inline (below).

| Field | Required | Type | Default | Record |
| --- | --- | --- | --- | --- |
| `key` | yes | type key | | key |
| `name` | yes | text, 1-23 | | name |
| `schema` | no | integer, 1-65535 | 1 | schema version (u16) |
| `envelope` | no | node name | none | envelope node (255 if absent) |
| `pulse` | no | node name | none | pulse node (255 if absent) |
| `tempo` | no | control ID | none | tempo control (255 if absent). Must be a control of kind `value` |
| `tree` | yes | node object | | the nodes |
| `fixed` | no | list | `[]` | fixed values, at most 128 |
| `start` | no | list | `[]` | starting values, at most 64 |
| `controls` | no | list | `[]` | control records, at most 32 |
| `format` | with a `split` | integer, 1 or 2 | 1 | none: the chain file format, for readers |
| `author` | no | text, 1-100, any characters | | none: who wrote the chain |
| `licence` | no | SPDX licence identifier | | none: the licence the chain is shared under |
| `requires` | no | version, `X.Y.Z` | | none: the oldest DaisyFX release with every effect and parameter the chain uses |

The record's `flags` byte is always 0.

### Credits and versions

`format`, `author`, `licence` and `requires` are for chains shared as files, such as those in [DaisyChains](https://github.com/perspective-amplification/DaisyChains) (from 2026-12-15). Like `note`, none of them reaches the record, so a chain read back from the pedal has none of them: they travel with the JSON, in chain files and in configuration files that write the chain out.

- `format` is the version of this chain file format; a file without it is format 1. Format 2 adds the `split` block and nothing else (protocol version 20). A chain with a split must say `"format": 2`, so that a reader that knows only format 1 says to update it rather than reporting an unknown field; a chain without one is written as format 1, though format 2 is accepted. A reader refuses a format newer than it knows, and says to update it. This number is not the record's own format byte ([record order](#record-order)), which a split does not change.
- `author` is text for people: 1-100 characters, any Unicode except control characters (unlike names, which go into the record and are ASCII).
- `licence` is one [SPDX licence identifier](https://spdx.org/licenses/), such as `CC-BY-4.0`: 1-64 characters of `A`-`Z`, `a`-`z`, `0`-`9`, `.`, `-` and `+`. Whether it is a listed identifier is not checked.
- `requires` is three whole numbers separated by dots, such as `1.1.0`, without a `v`. It is a hint, for showing a chain the pedal could not build and saying why: whether the chain fits a pedal is decided by the pedal's own effect list, which an app checks the chain against.

Readers older than these fields (`chainc.py` before 2026-12-15, DaisyControl up to v1.3.0) refuse a chain that has them, as an unknown field.

### Tree

`tree` is node 0, the root. Each node is an object with exactly one of these fields:

| Field | Value | Node kind |
| --- | --- | --- |
| `effect` | type key of a primitive effect | 0, effect |
| `series` | non-empty list of nodes | 1, series block |
| `parallel` | non-empty list of nodes | 2, parallel block |
| `split` | list of exactly two nodes: left, then right | 3, split block (format 2) |

- Node 0 must be a `series`, `parallel` or `split` block. It is always called `root`.
- A `split` runs its first node on the left channel and its second on the right, each in mono. Neither may contain another `split`, at any depth.
- A side of a `split` may be `{"series": []}`, which passes its channel through dry. That is the only place an empty list is allowed: such a block may have a name, but it has no settings to address.
- `as` gives any other node a name, which `envelope`, `pulse`, `fixed`, `start` and mappings use to refer to it. Names are unique within the chain, and `root` cannot be used.
- Nodes are numbered in pre-order: node 0 is the root, then each child followed by its own children, in list order. The node list in the record follows that order. Each entry is the kind (u8) and the parent's node number (u8, 255 for node 0), followed by the type key for an effect.
- At most 32 nodes, and at most 6 levels below the root.
- Whether an effect key names a primitive this firmware has is checked by the pedal (`ConfigurationFits()`). `chainc.py` checks only that the key is well formed.

### Fixed values

Each entry in `fixed` is `{"node": name, "id": n, "value": x}`:
- `node` is a node name (`root` for node 0, which addresses a block's own settings).
- `id` is a number, *truncated*, 0-255.
- `value` is a number, written as an `f32`.

The entries are written in order: node u8, id u8, value f32. A block's own settings use IDs from 128 ([protocol](../protocol.md#chain-record)): a parallel block's dry level, gains and wet only, and a split's mix to mono (129) and left and right levels (144 and 145).

### Starting values

Each entry in `start` has the same shape as a fixed value, with these rules:
- `node` must not be `root`.
- `id` is 0-255.
- A (node, id) may not be given twice, and may not also be fixed.

The entries are written in order. A chain with at least one starting value is written as record **format 2**, with the start count and entries at the end of the record. A chain without any is written as **format 1**, with no start count at all.

### Controls

Each control becomes one parameter of node 0, written as a control record in list order: a u16 length (the bytes after it), then the fields below.

| Field | Required | Type | Default | Record |
| --- | --- | --- | --- | --- |
| `id` | yes | integer, 0-127, unique in the chain | | id u8 |
| `name` | yes | text, 1-23 | | name |
| `kind` | no | `value`, `enum`, `time`, `integer` | `value` | kind u8: 0, 1, 2, 3 |
| `min`, `max` | yes, except for an enum | number | | min f32, max f32 |
| `default` | yes | number | | default f32 |
| `options` | enum only, 1-16 | list | | option count u8 and the options |
| `wrap` | no | boolean | `true` | flags bit 1, for an enum only |
| `knob` | no | `{"index": n, "curve": c}` | | binding 1, control index, knob curve |
| `step` | no | number | 0.01 | step f32: how far one click of E2 moves it when editing |
| `reversed` | no | boolean | `false` | flags bit 2: E2 edits it the other way |
| `macro` | no | `none`, `mix`, `depth`, `rate`, `feedback`, `subdivision` | `none` | macro role u8: 0-5 |
| `primary` | no | boolean | `true` | flags bit 0, only when `macro` is not `none` |
| `row` | no | integer 0-255, `"auto"` or `"hidden"` | `"auto"` | display row u8: the number, 254 for auto, 255 for hidden |
| `scale` | no | number | absent | display scale f32 and flags bit 3. Absent: scale 1.0, bit 3 clear |
| `tempoName` | no, time only | text, 0-23 | `""` | tempo-mode name |
| `modeToggle` | no, time only | control ID | 255 | mode toggle u8 |
| `tempoLink` | no, time only | control ID | 255 | tempo link u8 |
| `map` | no | list | `[]` | mappings |

Rules:

- **Range.**
  - For an enum, `min` and `max` are not read (they are ignored if given). The record has min 0 and max equal to the option count minus 1.
  - For other kinds, `min` <= `default` <= `max`.
  - For an enum or integer, min, max and default must be whole numbers.
- **Binding.** A control is on a knob (`knob`) or on none: the binding is 1, or 0 with control index 255 (protocol version 13; there is no encoder or button binding, as E1 selects and E2 edits any control on the display, and E2's push works a mode toggle).
  - `knob.index` is *truncated*, and counts from 0: 0 is the knob labelled K1. The pedal refuses an index at or above `INFO`'s knob count, which the script does not know, so it accepts 0-254.
  - `knob.curve` is one of `lin` (0, the default), `log` (1), `log_a` (2), `reverse_log` (3), `w_taper` (4), `squared` (5) and `cubed` (6). With no knob the curve byte is 0.
  - Two controls may be on the same knob; the pedal moves each.
- **Row.** A number is a display row from 0. The pedal refuses one at or above `INFO`'s row limit (32 from protocol version 17, of which the display shows 8 at a time and scrolls; before it the display rows, 8), which the script does not know, so it accepts 0-255 (254 and 255 are auto and hidden, as the strings are).
- **Flags** byte: bit 0 primary, bit 1 wrap, bit 2 reversed, bit 3 scaled.
- **Time-only fields.** `tempoName`, `modeToggle` and `tempoLink` are refused on a control that is not `time`. The record still always writes all three, as an empty string and two 255 bytes.
  - `modeToggle` must name an `enum` control with exactly two options. Option 1 selects tempo mode.
  - `tempoLink` must name a `value` control and needs a `modeToggle`.
- **Options.**
  - Only an enum may have `options`. For other kinds the record's option count is 0.
  - Each option is a string, or `{"display": s, "label": t}`. The display string (1-15 characters) is what the pedal shows and may use its font's glyphs. The label (0-23 characters, default empty) is the readable name, empty when it is the same as the display.
  - In the record each option is written as display, then label.

The control record field order is: id, kind, flags, binding, control index, knob curve, macro role, display row (u8 each); min, max, default, step, display scale (f32 each); name; tempo-mode name; mode toggle u8; tempo link u8; option count u8; then each option.

### Mappings

Each entry of a control's `map` sets one inner parameter from that control:

| Field | Required | Type | Default | Record |
| --- | --- | --- | --- | --- |
| `to` | yes | node name | | node u8 |
| `id` | yes | number, *truncated*, 0-255 | | parameter ID u8 |
| `kind` | no | `linear`, `reciprocal` | `linear` | kind u8: 0, 1 |
| `scale` | no | number | 1.0 | scale f32 |
| `offset` | no | number | 0.0 | offset f32 |
| `when` | no | `{"control": id, "option": n}`, both required | always | condition control u8 (255 for always), condition option u8 (0 for always) |

A `when` must name an `enum` control and one of its option indices.

All mappings are written after the controls, as one list: the first control's mappings in `map` order, then the next control's, and so on. Each is written as: control ID u8, node u8, parameter ID u8, kind u8, scale f32, offset f32, condition control u8, condition option u8. At most 64 in a chain. Mappings apply in this order, so a later one wins.

### Record order

The record is written in this order:
1. format u8 (2 with starting values, otherwise 1);
2. key, then name;
3. schema u16;
4. flags u8 (0), tempo control u8, envelope node u8, pulse node u8;
5. node count and nodes;
6. fixed count and fixed values;
7. control count and control records;
8. mapping count and mappings;
9. for format 2 only, start count and starting values.

## Example: a split

A drive into two paths: a delay on the left, and on the right a chorus into a reverb, with the right side a little quieter. This shows the tree and settings only.

```json
{
  "key": "two_amps",
  "name": "Two Amps",
  "format": 2,
  "tree": {
    "series": [
      { "effect": "drive" },
      {
        "as": "sides",
        "split": [
          { "effect": "delay" },
          { "series": [{ "effect": "chorus" }, { "effect": "reverb" }] }
        ]
      }
    ]
  },
  "fixed": [{ "node": "sides", "id": 145, "value": 0.8 }]
}
```

## A configuration

| Field | Required | Type | Default | Record |
| --- | --- | --- | --- | --- |
| `name` | yes | text, 1-23 | | name (the pedal also accepts an empty name) |
| `chains` | no | list, at most 48 | `[]` | chain count u8 and entries |
| `sounds` | no | list, at most 64 | `[]` | sound count u8 and sounds |
| `app` | no | object | | none: the app that wrote the file, for readers |

`app` has `name` and `version`, both strings, such as `{"name": "DaisyControl", "version": "v1.0.0"}` (DaisyControl from its v1.0.0). Like `note`, it is ignored and never reaches the record; a reader does not check it beyond its being an object.

The record starts with format u8 1, then name, chains and sounds. A configuration with no chains compiles, but the pedal refuses it.

### Chains

Each entry has exactly one of these fields:

| Entry | Record |
| --- | --- |
| `{"effect": key}` | kind u8 0, key. A single primitive effect, built without a chain around it |
| `{"chain": {...}}` | kind u8 1, the chain's key, u16 length, its chain record. The chain is written out as in [A chain](#a-chain) |

Keys are unique within a configuration. The order is the pedal's effect list order. Every chain is written out in full, so a configuration file stands alone: there are no chains the pedal or a tool knows by key. The standard chains in DaisyChains are files of [a chain](#a-chain), to be added to any configuration like a chain of the user's own; `configs/default.json` has each written out with its credits, and `chainc.py` checks they match DaisyChains' files (record, author and licence) when a DaisyChains checkout is at hand, and says so when it is not. (Until 2026-12-14 an entry could be `{"chain": key}`, naming a file in this repository's `chains/`, which moved to DaisyChains on 2026-12-15; `chainc.py` now refuses it and says to write the chain out. No DaisyControl file used it.)

### Sounds

| Field | Required | Type | Default | Record |
| --- | --- | --- | --- | --- |
| `chain` | yes | type key of an entry in `chains` | | chain key |
| `name` | no | text, 0-23 | `""` (the pedal shows the chain's name) | name |
| `useTempo` | no | boolean | false | flags u8: 1 if true, else 0 |
| `schema` | see below | integer, 1-65535 | the chain's `schema` | schema version u16 |
| `values` | no | list, at most 64 | `[]` | value count u8 and values |

Each value is `{"node": n, "id": n, "value": x}`:
- `node` is a node number, not a name, *truncated*, default 0.
- `id` is *truncated*.
- `value` is written as an `f32`.
- A (node, id) may appear only once.

Each is written as node u8, id u8, value f32.

The schema version written depends on the sound:
- **A sound with no values** is written with schema version **0**, whatever `schema` says. It fits any schema version.
- **A sound with values on a chain**: `schema` defaults to that chain's own schema version.
- **A sound with values on a single effect**: `schema` must be given, because the script does not know the effect's schema version (`EFFECT_LIST`, and `TYPE_DESCRIPTION` from protocol version 12, give it).

Neither `chainc.py` nor `PUT_CONFIGURATION` checks whether a value's parameter exists or is in range. Such a sound is still stored, and the pedal logs it at startup (`EffectBuilder::CheckSounds()`). An app should check values against the chain's description before uploading (`DESCRIBE_EFFECT`, or `DESCRIBE_TYPE` for a single effect).

## Where it is checked

| Check | `chainc.py` | Pedal |
| --- | --- | --- |
| JSON fields, names and references within the file, and a chain's credits and versions | yes | |
| Record structure, counts, strings, tree, control ranges and references | yes | `chain::Decode()`, `config::Decode()` |
| Effect keys exist; pool limits | | `ConfigurationFits()`, on upload and at startup |
| Fixed values, mappings and starting values name real parameters; starting values in range | host tests for the standard chains | `ChainEffect` when built: an invalid chain passes audio through and shows the fault |
| Heap and CPU | | at startup ([configurations](configurations.md#startup)) |
