# Control protocol

The message protocol between a Daisy firmware and a control app (DaisyControl). This document is the reference for both sides: the firmware implementation is in `core/link/`, and the app must follow this document rather than the C++ source.

Protocol version: **23**.

The protocol is independent of the transport. It is used over USB CDC serial on the Daisy Seed's built-in USB socket (micro-USB, or USB-C on the Daisy Seed 3). A browser reaches it with Web Serial, or with WebUSB where Web Serial offers no USB serial port (Chrome on Android, found 2026-12-19): the app claims the CDC data interface and uses its two bulk endpoints, as found in the device's descriptors. Baud rate and other line settings, and the control lines, are ignored, so an app need not set them.

## Framing

Each message is one frame:

| Field | Size | Notes |
| --- | --- | --- |
| type | 1 byte | Message type (below) |
| seq | 1 byte | Sequence number |
| payload | 0-508 bytes | Depends on type |
| crc | 2 bytes | CRC-16/CCITT-FALSE over type, seq and payload, little-endian |

The frame is encoded with [COBS](https://en.wikipedia.org/wiki/Consistent_Overhead_Byte_Stuffing) and followed by a single `0x00` delimiter. An encoded frame therefore never contains `0x00`, and a reader can always resynchronise at the next delimiter. Empty frames (two delimiters in a row) are ignored.

CRC-16/CCITT-FALSE: polynomial `0x1021`, initial value `0xFFFF`, no reflection, no final XOR. The check value for the ASCII string `123456789` is `0x29B1`.

All multi-byte integers are little-endian. Strings are UTF-8 without a terminator; where a length is needed it is given as a preceding byte.

The maximum payload is 508 bytes (512-byte decoded frame). Larger data, such as an effect description, is read in pages: each request gives a start index and each reply says how many items it holds and how many there are in total.

### Sequence numbers

The app chooses a sequence number for each request; using 1-255 and wrapping is recommended. Every reply (`ACK`, `INFO`, `PONG`, `STATE`, `EFFECT_LIST`, `EFFECT_DESCRIPTION`, `TYPE_DESCRIPTION`, `VALUES`, `VALUES_CHANGED`, `CHAIN`, `SOUNDS`, `CONFIGURATION`, `LIMITS`, `COSTS`, `SETTINGS`, `ERROR`) carries the sequence number of the request it answers. Messages the pedal sends unprompted (`LOG`, the `STATE`, `VALUES_CHANGED` and `SETTINGS` notifications, and `ERROR` for a frame it could not read) use sequence number 0.

## Connection

The pedal is a USB CDC serial device: vendor ID `0x0483`, product ID `0x5740` (in its firmware update mode it is instead `0483:df11`, see [firmware update](firmware-update.md)). These are STMicroelectronics' IDs, which other devices also use, so an app should confirm the device with `HELLO`.

The pedal sends nothing until it receives a valid frame. The app opens the port and sends `HELLO`; the pedal replies with `INFO`, then sends any log messages it buffered since startup, then live log messages.

The port appears early in the pedal's startup, before its effects and presets are loaded. Requests sent then are held (up to 1 KiB) and answered when startup finishes. Startup time has not been measured; an app should allow 2 seconds for the first `INFO`, sending `HELLO` again if none comes.

The pedal handles requests one at a time, in the order they arrive, replying to each before handling the next. An app should wait for each reply before sending the next request (notifications may arrive in between). Most replies come within a few milliseconds. `SAVE_SOUND`, `RESTORE_DEFAULTS`, `DELETE_CAB_IR` and the last page of `PUT_SOUNDS`, `PUT_CONFIGURATION` and `PUT_CAB_IR` write flash first: one sector took about 170 ms on stereo hardware, and a full list writes seven, which has not been measured, so allow 5 seconds for those. Otherwise a timeout of 1 second is suggested; on a timeout the app should send `HELLO` and start again.

The pedal treats the app as gone if the USB device is no longer configured, or if it cannot transmit for 250 ms (for example, because the port was closed and nothing is reading). It then discards anything queued, sets the log level back to 2 (info) and returns to buffering log messages until the next valid frame. The app should send `HELLO` each time it opens the port.

While not connected, the pedal keeps log messages in a fixed buffer. When the buffer is full, new messages are dropped and counted (see `LOG`).

## Messages

Types `0x01`-`0x7F` are sent by the app; types `0x80`-`0xFF` are sent by the pedal.

Types `0x23`, `0x30`-`0x32` and `0xA0` are reserved ([retired messages](#retired-messages)).

| Type | Name | Direction | Reply |
| --- | --- | --- | --- |
| `0x01` | `HELLO` | app → pedal | `INFO` |
| `0x02` | `PING` | app → pedal | `PONG` |
| `0x03` | `ENTER_BOOTLOADER` | app → pedal | `ACK`, then restart; or `ERROR` |
| `0x04` | `SET_LOG_LEVEL` | app → pedal | `ACK` or `ERROR` |
| `0x10` | `GET_STATE` | app → pedal | `STATE` |
| `0x11` | `LIST_EFFECTS` | app → pedal | `EFFECT_LIST` or `ERROR` |
| `0x12` | `DESCRIBE_EFFECT` | app → pedal | `EFFECT_DESCRIPTION` or `ERROR` |
| `0x13` | `GET_VALUES` | app → pedal | `VALUES` or `ERROR` |
| `0x14` | `GET_CHAIN` | app → pedal | `CHAIN` or `ERROR` |
| `0x15` | `GET_SOUNDS` | app → pedal | `SOUNDS` or `ERROR` |
| `0x16` | `GET_CONFIGURATION` | app → pedal | `CONFIGURATION` or `ERROR` |
| `0x17` | `GET_LIMITS` | app → pedal | `LIMITS` or `ERROR` |
| `0x18` | `GET_COSTS` | app → pedal | `COSTS` or `ERROR` |
| `0x19` | `GET_SETTINGS` | app → pedal | `SETTINGS` or `ERROR` |
| `0x1A` | `DESCRIBE_TYPE` | app → pedal | `TYPE_DESCRIPTION` or `ERROR` |
| `0x1B` | `GET_CAB_IRS` | app → pedal | `CAB_IRS` or `ERROR` |
| `0x20` | `SET_PARAMETER` | app → pedal | `VALUES_CHANGED` or `ERROR` |
| `0x21` | `SELECT_EFFECT` | app → pedal | `STATE` or `ERROR` |
| `0x22` | `SET_BYPASS` | app → pedal | `STATE` or `ERROR` |
| `0x24` | `SUBSCRIBE` | app → pedal | `STATE` or `ERROR` |
| `0x25` | `SELECT_SOUND` | app → pedal | `STATE` or `ERROR` |
| `0x26` | `SET_SETTING` | app → pedal | `SETTINGS` or `ERROR` |
| `0x27` | `SET_FUNCTION` | app → pedal | `STATE` or `ERROR` |
| `0x33` | `PUT_SOUNDS` | app → pedal | `ACK` or `ERROR` |
| `0x34` | `SAVE_SOUND` | app → pedal | `ACK` or `ERROR` |
| `0x35` | `PUT_CONFIGURATION` | app → pedal | `ACK`, then restart; or `ERROR` |
| `0x36` | `RESTORE_DEFAULTS` | app → pedal | `ACK`, then restart; or `ERROR` |
| `0x37` | `PUT_CAB_IR` | app → pedal | `ACK` or `ERROR` |
| `0x38` | `DELETE_CAB_IR` | app → pedal | `ACK` or `ERROR` |
| `0x80` | `ACK` | pedal → app | |
| `0x81` | `INFO` | pedal → app | |
| `0x82` | `PONG` | pedal → app | |
| `0x83` | `LOG` | pedal → app | |
| `0x90` | `STATE` | pedal → app | |
| `0x91` | `EFFECT_LIST` | pedal → app | |
| `0x92` | `EFFECT_DESCRIPTION` | pedal → app | |
| `0x93` | `VALUES` | pedal → app | |
| `0x94` | `VALUES_CHANGED` | pedal → app | |
| `0x95` | `CHAIN` | pedal → app | |
| `0x96` | `SOUNDS` | pedal → app | |
| `0x97` | `CONFIGURATION` | pedal → app | |
| `0x98` | `LIMITS` | pedal → app | |
| `0x99` | `COSTS` | pedal → app | |
| `0x9A` | `SETTINGS` | pedal → app | |
| `0x9B` | `TYPE_DESCRIPTION` | pedal → app | |
| `0x9C` | `TUNER` | pedal → app | |
| `0x9D` | `CAB_IRS` | pedal → app | |
| `0xFF` | `ERROR` | pedal → app | |

### `HELLO` (0x01)

| Field | Type |
| --- | --- |
| app protocol version | u16 |

The pedal always replies with `INFO`, whatever version the app gives, so the app can identify the firmware and tell the user to update one side. The layouts of `HELLO` and `INFO` will not change in later versions, except that `INFO` may gain fields at the end. The pedal does not refuse an app for its version: it answers its requests as any other's, and the app decides from `INFO`'s protocol version and oldest app version whether it can work with the pedal ([compatibility](#compatibility)).

### `INFO` (0x81)

| Field | Type | Notes |
| --- | --- | --- |
| protocol version | u16 | The pedal's protocol version |
| platform | u8 | 0 unknown, 1 stereo, 2 amp |
| bootloader | u8 | 0 none, 1 Daisy bootloader before v6, 2 v6.0, 3 v6.1 or later |
| max payload | u16 | Largest payload the pedal accepts (508) |
| firmware name length | u8 | |
| firmware name | string | Identifies the firmware project, for example `DaisyFX` |
| firmware version length | u8 | |
| firmware version | string | `v0.2.0` for a release; a development build adds the build, for example `v0.2.0-3-g1a2b3c4-dirty` ([versions](firmware-update.md#versions)) |
| knobs | u8 | Knobs on the pedal (6), from version 13 |
| encoders | u8 | Encoders, each with a push button (2) |
| footswitches | u8 | Footswitches (4) |
| display rows | u8 | Parameter rows the display shows at a time (8): below the title, above the status line, which is always shown |
| role count | u8 | Macro roles that follow (5), from version 14 |
| role knobs | u8 × role count | The knob for each macro role, from role 1 (mix) in order: mix, depth, rate, feedback, subdivision. 255 for a role with no knob |
| row limit | u8 | The most rows an effect's parameters may use (32), from version 17. Rows from display rows on are shown by scrolling ([display rows](#display-rows)) |
| oldest app version | u16 | The oldest app protocol version this firmware works with: 17 in versions 17 and 18, the firmware's own version from version 19 ([compatibility](#compatibility)). An app whose version is older must not use the pedal beyond what `HELLO`, `INFO` and `ENTER_BOOTLOADER` allow, and tells the user to update the app. Absent (DaisyFX v0.10.0): 17 |

A role's knob is where the pedal's own effects put the parameter with that [macro role](#describe_effect-0x12-and-effect_description-0x92), and where an app suggests putting a chain's control with it; the pedal does nothing else with it. DaisyFX gives mix K1, depth K2, rate K3, feedback K4 and subdivision K5. An app reads at most role count entries and ignores roles it does not know.

The pedal's controls are numbered from 0 in the protocol, and from 1 where people see them: knob 0 is the knob labelled K1, encoder 0 is E1 and footswitch 0 is B1. An app shows the labels, never the indices.

The footswitches have fixed jobs (stepping through sounds, bypass, tap tempo and their holds) and are never bound to a parameter. While playing, E1 selects a parameter on the display and E2 edits the selected one, so neither drives a parameter of its own (and the same in the [settings menu](#the-settings-menu), from version 19); E2's push switches the selected time parameter between time and tempo mode (its mode toggle), and E1's push starts and ends editing. Only the knobs, and the expression pedal for an effect that uses it, drive parameters directly.

What the fixed controls do while playing, for an app that shows them (from version 13; a firmware that changes them says so here). Footswitches act on release; a hold is a press of about a second.

| Control | Press | Hold | While the sound menu is open |
| --- | --- | --- | --- |
| B1 | Next sound, wrapping | Open the sound menu | Nothing; a hold leaves the menu |
| B2 | Previous sound, wrapping | The tuner | Nothing |
| B1 and B2 together | | Settings | Nothing |
| B3 | Bypass | Expression pedal controls volume, where allowed | The same |
| B4 | Tap tempo | Metronome | The same |
| E1 | Turn: select the next or previous parameter in row order, wrapping (not while editing); the display scrolls to show it. Push: start or end editing the selected row | | Push: choose |
| E2 | Turn: edit the selected row while editing. Push: the selected time parameter's mode toggle | | Turn: move through the items |

Holding B1 also leaves the tuner and the settings menu; a short press of it does nothing there (after firmware v1.2.0; up to it, a short press left them).


Apps must ignore any bytes after the fields they know.

### `PING` (0x02) and `PONG` (0x82)

`PING` may carry any payload up to the maximum. `PONG` returns the same payload.

### `ENTER_BOOTLOADER` (0x03)

No payload. If a Daisy bootloader is present, the pedal stops effect processing, replies `ACK`, and within about half a second restarts into the bootloader's update (DFU) mode. On bootloader v6 or later it stays in update mode until it is programmed or power-cycled (on a pedal powered by both USB and a supply, that means disconnecting both); earlier bootloaders keep only their usual short update window. The serial port disappears when the pedal restarts.

If there is no Daisy bootloader the pedal replies `ERROR` with `NOT_SUPPORTED`.

### `SET_LOG_LEVEL` (0x04)

| Field | Type |
| --- | --- |
| level | u8 (0 error, 1 warning, 2 info, 3 debug) |

The pedal sends log messages at this level and more severe ones. The default at startup is 2 (info), and the level returns to it when the pedal treats the app as gone. Replies `ACK`, or `ERROR` with `BAD_PAYLOAD` for an unknown level.

### `ACK` (0x80)

No payload. Confirms a request that has no other reply.

### `LOG` (0x83)

| Field | Type | Notes |
| --- | --- | --- |
| level | u8 | As for `SET_LOG_LEVEL` |
| time | u32 | Milliseconds since the pedal started |
| dropped | u16 | Messages lost immediately before this one because a buffer was full (saturates at 65535) |
| text | string | The rest of the payload |

## Effects

Messages `0x10`-`0x13` (protocol version 2) read the pedal's effects, read-only. A request whose payload has the wrong length, names an effect that does not exist, or starts past the end gets `ERROR` with `BAD_PAYLOAD`.

### Identifiers

- An **effect index** is a position in the pedal's list of selectable effects (`LIST_EFFECTS`), and the order the footswitches step through. It is fixed while the firmware runs but may differ between firmware versions.
- An effect **type key**, such as `delay` or `sandman`, identifies an effect type across firmware versions: lower case letters, digits and underscores, at most 15 characters. A key never changes meaning.
- A **schema version** (u16) belongs to an effect type. It increases when an existing parameter's meaning, range or enum options change.
- A **parameter ID** (u8) identifies a parameter within one effect type, across firmware versions. IDs are not reused. A compound effect and each of its children have separate ID spaces.
- A **node** is one effect instance in an effect's tree. Nodes are numbered in pre-order: node 0 is the effect itself, then each child followed by its own children. A parameter is addressed by (node, parameter ID).

### `GET_STATE` (0x10) and `STATE` (0x90)

`GET_STATE` has no payload.

| Field | Type | Notes |
| --- | --- | --- |
| mode | u8 | 0 playing sounds, 2 tuner, 3 settings |
| effect index | u8 | The current sound's chain, or 255 for none (an invalid sound) |
| sound index | u8 | The current sound's position in the list, from 0 |
| flags | u8 | Bit 0 bypassed, bit 1 the current sound is invalid, bit 2 metronome on, bit 3 expression pedal controls volume, bit 4 the values differ from the saved sound (the pedal's title shows `*`), bit 5 E2 is editing the selected row (from version 13), or in settings the expression pedal is being swept, bit 6 the sound menu is open (from version 15) |
| sound count | u8 | Sounds in the list (protocol version 6) |
| selected row | u8 | The display row E1 has selected, or 255 for none (no current effect, the tuner or the sound menu) (protocol version 13). From version 17 any row below `INFO`'s row limit. In settings (mode 3), the setting's row (version 19; [the settings menu](#the-settings-menu)) |
| pickup | u8 | Bit *k* set: knob *k* (K*k*+1) is waiting to be picked up, so turning it changes nothing until it reaches its parameter's value. Knobs re-arm when a sound is selected, and one re-arms when the app sets a parameter on it. 0 for knobs with no parameter. Given in every mode: the tuner keeps the current effect's pickup (version 13), and in settings it is the settings menu's (version 19) |
| first row | u8 | The display row shown at the top of the parameter rows, from 0 (version 17; [display rows](#display-rows)). 0 when there is no current effect. The tuner keeps the current effect's; in settings it is the settings menu's (version 19) |
| functions | u8 | What the pedal's functions can do now, for [`SET_FUNCTION`](#set_function-0x27) (version 21). Bit 0 the current sound makes the metronome's click, so the metronome can be heard: it has a Delay or Mod Delay, at any depth, whose time follows the tempo rather than being set in milliseconds, or it is a chain with a tempo control and neither of those effects; bit 1 something is plugged into the expression pedal socket; bit 2 the current sound uses the expression pedal itself. Bits 0 and 2 are 0 with no current effect |

While the sound menu is open (flag bit 6), the mode is 0 and the pedal refuses `SET_PARAMETER`, `SELECT_EFFECT`, `SELECT_SOUND`, `SAVE_SOUND`, `PUT_SOUNDS` and `PUT_CONFIGURATION` with `BAD_STATE`, as each message's section says. `STATE` is sent when the menu opens or closes, as for any change to its fields.

#### Display rows

From version 17 an effect's parameters may use rows below `INFO`'s row limit (32), more than the display shows at a time (`INFO`'s display rows, 8). The display shows display rows of them, from the first row in `STATE`, and scrolls to follow E1: when E1 selects a row outside the view, the view moves just far enough to show it, so the selected row is the top row when moving up and the bottom row when moving down. A new sound or effect starts with the view at row 0. A row no parameter is on is left empty and E1 skips it; parameters on the same row are visited in the order the effect defines them. Wrapping from the last row to the first brings the view back to the top. When the effect has rows past the view, the pedal shows a thin scroll bar at the right edge of the parameter rows. `STATE` is sent when the first row changes, as for any change to its fields. Before version 17 there was no scrolling: a parameter past row 7 was hidden.

The pedal steps through one list of [sounds](#sounds). Before version 6, mode 0 was effect mode, mode 1 preset mode, the third byte the selected preset slot and flag bit 1 an empty or invalid preset slot; the sound count was absent.

### `LIST_EFFECTS` (0x11) and `EFFECT_LIST` (0x91)

`LIST_EFFECTS`:

| Field | Type |
| --- | --- |
| start | u8 (effect index of the first entry wanted) |

`EFFECT_LIST`:

| Field | Type | Notes |
| --- | --- | --- |
| total | u8 | Number of selectable effects |
| start | u8 | As requested |
| count | u8 | Entries in this message |
| entries | | `count` times: key length u8, key, name length u8, name, flags u8 (bit 0 compound: it has children; bit 1 chain: `GET_CHAIN` reads its structure), schema version u16 |

Request again with `start + count` until `start + count` equals `total`. The tuner and the amp build's cab simulator are not selectable effects and are not listed.

### `DESCRIBE_EFFECT` (0x12) and `EFFECT_DESCRIPTION` (0x92)

`DESCRIBE_EFFECT`:

| Field | Type |
| --- | --- |
| effect index | u8 |
| start | u16 (first record wanted) |

`EFFECT_DESCRIPTION`:

| Field | Type | Notes |
| --- | --- | --- |
| effect index | u8 | As requested |
| total | u16 | Records in the whole description |
| start | u16 | As requested |
| count | u8 | Records in this message |
| records | | `count` records |

Records come in pre-order: each node record is followed by that node's parameter records, in the order the effect defines them (not display order; see display row). Each record starts with a tag byte and a length byte, the number of bytes in the record after the length. An app reads the fields it knows and skips to the end of the record, so later versions can add fields; it skips a record with a tag it does not know. (Protocol version 4 had no length byte.)

Node record (tag 1):

| Field | Type | Notes |
| --- | --- | --- |
| tag | u8 | 1 |
| length | u8 | Bytes after this field |
| node | u8 | |
| parent | u8 | Parent node, or 255 for node 0 |
| routing | u8 | 0 a primitive effect with no children, 1 series, 2 parallel, 3 split (protocol version 20). A block keeps its routing even with no children (a split's empty side) |
| schema version | u16 | |
| key | string with u8 length | |
| name | string with u8 length | Display name |

Parameter record (tag 2):

| Field | Type | Notes |
| --- | --- | --- |
| tag | u8 | 2 |
| length | u8 | Bytes after this field |
| node | u8 | |
| id | u8 | Parameter ID |
| kind | u8 | 0 value, 1 enum, 2 time (milliseconds), 3 integer |
| flags | u8 | Bit 0 derived, bit 1 primary for its macro role, bit 2 enum wraps, bit 3 reversed: E2 edits it the other way |
| display row | u8 | Row on the pedal's display, from 0 and below `INFO`'s row limit, or 255 if hidden. Rows from `INFO`'s display rows on are shown by scrolling (version 17; before it, below the display rows) |
| binding | u8 | 0 none, 1 knob, 4 the expression pedal. 2 an encoder and 3 an encoder's push: settings only, and unused from version 19 |
| control | u8 | Knob index (or, for a setting, encoder index), from 0, as in `INFO`; 0 for the expression pedal; 255 for none |
| macro role | u8 | 0 none, 1 mix, 2 depth, 3 rate, 4 feedback, 5 subdivision |
| min | f32 | |
| max | f32 | |
| default | f32 | |
| value | f32 | Current value |
| step | f32 | How far one click of E2 moves it when editing |
| name | string with u8 length | Plain name, without the pedal's control label |
| display name | string with u8 length | As shown on the pedal, for example `K1 Mix` |
| options | | Enum only: count u8, then each option label as a string with u8 length |
| mode toggle | u8 | Time only: ID of the enum parameter in the same node that selects tempo mode (option 1), or 255 |

Values are IEEE 754 single-precision floats, little-endian. Enum values are the option index (0 to count - 1); integer values are whole numbers.

From version 13 an effect's parameters are on a knob, on the expression pedal (binding 4, control 0: the pedal plugged into the EP jack, which the wah's sweep uses) or on none, and a chain's controls are on a knob or on none; encoder and push-button bindings were for the pedal's settings only (`SETTINGS`), and none uses them from version 19. Two parameters of the current effect may be on the same knob: turning it moves each, and each has its own pickup, so each takes over only once the knob reaches its value. A time parameter's mode toggle is worked by E2's push while the time parameter is selected.

A time parameter's value is always in milliseconds, whichever mode its mode toggle selects. While the toggle selects tempo mode (option 1):

- **With a separate tempo parameter**, the effect follows that tempo. The time value is kept but not used until time mode is selected again. This applies to:
  - the delay and mod delay effects, whose tempo is their hidden `Tempo BPM` parameter, which tap tempo sets;
  - a chain time control with a tempo link (`GET_CHAIN`), whose tempo is the linked control.
- **Otherwise**, the value is the length of a beat. The pedal shows it as 60000 / value BPM, and E2 steps it in BPM.

A derived parameter belongs to an effect inside a compound, and the compound sets it, so it is shown for information only. Inside a chain, from protocol version 9, only the parameters the chain sets are derived: targets of its fixed values and mappings (a conditional mapping included) and each tempo effect's tempo, which tap tempo sets. The chain's other inner parameters are not derived: the app can set them with `SET_PARAMETER` and sounds save them ([chain inner parameters](design/chains.md#inner-parameters)). Before version 9 every parameter of a node other than 0 was derived.

Request again with `start + count` until it equals `total`. A record never spans messages.

### `DESCRIBE_TYPE` (0x1A) and `TYPE_DESCRIPTION` (0x9B)

Describes an effect type by its type key (protocol version 12), whether or not the running configuration lists it as a single effect. A chain editor uses it to find the parameters that a chain's fixed values, starting values and mappings can target. Every key in `COSTS` table 0 can be described, whatever the configuration holds.

`DESCRIBE_TYPE`:

| Field | Type | Notes |
| --- | --- | --- |
| start | u16 | First record wanted |
| key | string with u8 length | 1-15 characters, as in `COSTS` table 0 |

`TYPE_DESCRIPTION`:

| Field | Type | Notes |
| --- | --- | --- |
| key | string with u8 length | As requested |
| total | u16 | Records in the whole description |
| start | u16 | As requested |
| count | u8 | Records in this message |
| records | | `count` records |

The records are those of `EFFECT_DESCRIPTION`, describing one instance of the type at its defaults:

- **Node record:** node 0, with parent 255, routing 0, the type's schema version, its key and its display name.
- **Parameter records:** the type's parameters, each with node 0, in the order the type defines them. Internal parameters are left out, as in `EFFECT_DESCRIPTION`.
- **Values:** each value is the parameter's default.
- **Flags:** no parameter is flagged derived.
- **Display row, binding, control, macro role and display name:** these are what the type has when the pedal plays it as a single effect. Inside a chain, the chain's controls take their place.

Read the pages as for `EFFECT_DESCRIPTION`: request again with `start + count` until it equals `total`. A description depends only on the firmware, so an app can keep it for as long as `INFO` reports the same firmware version.

The pedal captures every description at startup, when it builds one of each type to measure it for `COSTS`, before it builds the configuration. A request therefore builds nothing, claims no buffer and does not affect audio. It works even for a type whose buffer pool the configuration uses up.

Errors:
- A payload of the wrong length, a key that is not one of this firmware's effect types (a chain's key included), or a start past the end gets `BAD_PAYLOAD`.
- A type that could not be built at startup gets `NOT_SUPPORTED`. Such a type is also shown as unmeasured (65535) in `COSTS`.

### `GET_VALUES` (0x13) and `VALUES` (0x93)

`GET_VALUES`:

| Field | Type |
| --- | --- |
| effect index | u8 |
| start | u16 (first value wanted) |

`VALUES`:

| Field | Type | Notes |
| --- | --- | --- |
| effect index | u8 | As requested |
| total | u16 | Parameters in the whole effect, all nodes |
| start | u16 | As requested |
| count | u8 | Entries in this message |
| entries | | `count` times: node u8, parameter ID u8, value f32 |

Values come in the same order as the parameter records of `EFFECT_DESCRIPTION`.

### `GET_CHAIN` (0x14) and `CHAIN` (0x95)

An effect flagged as a chain in `EFFECT_LIST` is built from a chain record: its blocks, effects, fixed settings, controls and how each control sets the effects' parameters. `GET_CHAIN` reads that record, so the app can show how the chain is built. Its parameters are read and edited as for any effect, with `DESCRIBE_EFFECT`, `GET_VALUES` and `SET_PARAMETER`. (Protocol version 5.)

`GET_CHAIN`:

| Field | Type |
| --- | --- |
| effect index | u8 |
| start | u16 (byte offset in the record) |

`CHAIN`:

| Field | Type | Notes |
| --- | --- | --- |
| effect index | u8 | As requested |
| total | u16 | Bytes in the whole record |
| start | u16 | As requested |
| count | u16 | Bytes in this message |
| bytes | | `count` bytes of the record, from `start` |

Request again with `start + count` until it equals `total`. An effect that is not a chain gets `ERROR` with `NOT_SUPPORTED`; a start past the end gets `BAD_PAYLOAD`.

#### Chain record

Little-endian. Strings are a length u8 followed by the characters.

| Field | Type | Notes |
| --- | --- | --- |
| format | u8 | 1, or 2 for a chain with starting values (protocol version 10). Another value is a format this app does not know |
| key | string | The chain's type key, as in `EFFECT_LIST` |
| name | string | |
| schema version | u16 | As in `EFFECT_LIST` |
| flags | u8 | Reserved, 0 |
| tempo control | u8 | ID of the control holding the chain's tempo in BPM, or 255 |
| envelope node | u8 | Node whose envelope the pedal's LED shows, or 255 |
| pulse node | u8 | Node whose tempo pulse the LED shows, or 255 for the first tempo effect in tempo mode. A chain with a tempo control and no tempo effect (Delay or Mod Delay) shows its own |
| node count | u8 | Then each node, in pre-order: kind u8 (0 effect, 1 series block, 2 parallel block, 3 split block (protocol version 20)), parent u8 (255 for node 0), and for an effect its type key (string) |
| fixed count | u8 | Then each: node u8, parameter ID u8, value f32. Set once when the chain is built |
| control count | u8 | Then each control record (below) |
| mapping count | u8 | Then each mapping (below) |
| start count | u8 | Format 2 only. Then each: node u8 (1 or later), parameter ID u8, value f32 |

Nodes are numbered as in `EFFECT_DESCRIPTION`. Node 0 is the chain itself: a block whose parameters, after the block's own, are the controls. Effect type keys are those of the pedal's primitive effects; an app that does not know one can still show it by key.

A split block (protocol version 20) runs different effects on the left and right channels. It follows these rules, and the pedal refuses a record that breaks them:

- It has exactly two children: the first processes the left channel, the second the right. Either may be an effect or a block.
- No split may stand inside another split's children, at any depth: each side is already mono.
- A side may be a series block with no children, which passes its channel through unchanged (a dry side). Everywhere else a block has at least one child.

A split may be node 0 or stand anywhere else in the tree. Every node inside it runs in mono. Its input's left channel goes to the first side and its right channel to the second, and its output is stereo: blocks after it carry on in stereo. On the amp build, whose path is mono, the one input feeds both sides and the output is the average of the two, (left + right) / 2, after each side's level.

A block's settings are parameters of its node with IDs from 128, set by fixed values or mappings. They are not in `EFFECT_DESCRIPTION`, `VALUES` or `DESCRIBE_TYPE`, so they are given here. A series block has none. A parallel block has a dry level and, for each of its first 16 branches (from 0, in the order of its children), a gain and a wet only setting:

| ID | Setting | Range | Default |
| --- | --- | --- | --- |
| 128 | Dry level: how much of the block's input is added to the branches' outputs | 0 to 1 | 1 |
| 144 + branch | Branch gain: the branch's output is multiplied by it | 0 to 2 | 1 |
| 176 + branch | Wet only: 1 (on) for a branch whose effect gives only its processed signal, 0 (off) for its usual output | 0 or 1 | 0 |

A split block has (protocol version 20):

| ID | Setting | Range | Default |
| --- | --- | --- | --- |
| 129 | Mix to mono: 1 (on) puts the average of the two sides, (left + right) / 2, on both channels, so what follows gets the same signal on each; 0 (off) keeps them apart. No effect on the amp build, which always averages | 0 or 1 | 0 |
| 144 | Left level: the left side's output is multiplied by it, before any mix to mono | 0 to 2 | 1 |
| 145 | Right level: the same for the right side | 0 to 2 | 1 |

A setting with no fixed value or mapping keeps its default.

A starting value (format 2, protocol version 10) gives an inner parameter the chain leaves editable a default of the chain's own: the parameter starts there, `EFFECT_DESCRIPTION` reports it as the default, applying a sound resets the parameter to it, and a sound saved on the pedal holds the parameter only if it differs from it. Sounds and `SET_PARAMETER` change it as any editable inner parameter. A starting value may not target node 0, a parameter the chain sets (a fixed value, a mapping target or a tempo effect's tempo) or an internal one, and must be within the parameter's range and whole for an enum or integer; a chain that breaks this is built invalid. A chain with no starting values is written as format 1, so older firmware still reads it; firmware before version 10 refuses a configuration with a format 2 chain.

Each control record starts with its length (u16, the bytes after it). An app reads the fields it knows and skips to the end, so later versions can add fields. Every control has every field below, whatever its kind. The fields that apply to one kind only hold an empty string, 255 or a count of 0 for the other kinds, and the pedal refuses a record where they do not.

| Field | Type | Notes |
| --- | --- | --- |
| length | u16 | Bytes after this field |
| id | u8 | Parameter ID on node 0, 0-127 |
| kind | u8 | As in a parameter record |
| flags | u8 | Bit 0 primary for its macro role, bit 1 enum wraps, bit 2 reversed (E2 edits it the other way), bit 3 the display shows the value × display scale |
| binding | u8 | 0 none, 1 knob. The pedal refuses any other binding |
| control | u8 | Knob index, below `INFO`'s knob count, or 255 with binding 0 |
| knob curve | u8 | 0 linear, 1 log, 2 log A, 3 reverse log, 4 W, 5 squared, 6 cubed |
| macro role | u8 | As in a parameter record |
| display row | u8 | Below `INFO`'s row limit (version 17; before it, the display rows), 255 hidden, or 254 the row after the highest one in use so far, in record order (hidden if that reaches the limit, even with lower rows free). The pedal refuses another row |
| min, max, default, step, display scale | f32 each | Step as in a parameter record |
| name | string | As shown on the pedal |
| tempo-mode name | string | The name in tempo mode, or empty. Empty unless the kind is time |
| mode toggle | u8 | Control ID of the two-option enum control that selects tempo mode (option 1), or 255. 255 unless the kind is time. On the pedal, E2's push switches it while the time control is selected |
| tempo link | u8 | Control ID of the value control holding the tempo in BPM, or 255. 255 unless the kind is time; needs a mode toggle |
| option count | u8 | Then each option, as its display string and its label (empty if the same as the display string). The display string may use the pedal's font glyphs; show the label. 1-16 for an enum, 0 for other kinds |

A mapping sets a parameter of a node from a control whenever the effect updates:

| Field | Type | Notes |
| --- | --- | --- |
| control | u8 | Control ID |
| node, parameter ID | u8 each | The parameter set |
| kind | u8 | 0 linear: offset + scale × value. 1 reciprocal: offset + scale / value, skipped when the value is 0 |
| scale, offset | f32 each | |
| condition control | u8 | Enum control ID, or 255 for always |
| condition option | u8 | The mapping applies only while the condition control has this option |

Mappings apply in order, so a later one wins when two set the same parameter. The result is clamped to the parameter's range. These parameters are marked derived in `EFFECT_DESCRIPTION`.

## Editing and notifications

Messages `0x20`-`0x24` and `0x94` (protocol version 3) change the pedal and keep the app in step with it. A request with the wrong payload length or an out-of-range value gets `ERROR` with `BAD_PAYLOAD`; one the pedal cannot carry out in its current mode gets `ERROR` with `BAD_STATE`. Changes take effect exactly as if made with the pedal's own controls: the display follows, and a knob whose parameter the app changed takes over again only when turned to or through the new value (see [controls](design/controls-and-parameters.md)).

### `SUBSCRIBE` (0x24)

| Field | Type |
| --- | --- |
| notifications | u8 (1 on, 0 off) |

Replies `STATE`. While on, the pedal sends a `STATE` notification when any of its fields change (an edit that makes the values differ from the saved sound sets flag bit 4, and a change to the list's length changes the count), and `VALUES_CHANGED` notifications when parameter values of the current effect change, whatever changed them: a knob or encoder, selecting a sound, the app, or a compound setting its children. A change to the list that keeps its length (a sound moved or saved on the pedal) sends no notification; `GET_SOUNDS` shows it through the list version. It checks for changes about every 33 ms, so a fast knob turn arrives as a series of values rather than every step.

When the effect index in a `STATE` notification changes, the app should read the new effect's description and values; `VALUES_CHANGED` is not sent for the switch itself. Selecting another sound on the same chain sends `VALUES_CHANGED` for the values it sets. Notifications stop when the pedal treats the app as gone (see [Connection](#connection)); subscribe again after `HELLO`.

### `SET_PARAMETER` (0x20) and `VALUES_CHANGED` (0x94)

`SET_PARAMETER`:

| Field | Type | Notes |
| --- | --- | --- |
| effect index | u8 | Must be the current effect |
| node | u8 | 0, or an inner node whose parameter is not derived (protocol version 9) |
| parameter ID | u8 | |
| value | f32 | As in `VALUES`: an enum's option index, a time in milliseconds |

Allowed only while playing a valid sound with the sound menu closed (before sounds: in effect mode only); `BAD_STATE` otherwise, or if the effect is not the current one. The edit changes the current sound live, as a knob does; the pedal's title then shows `*`. An unknown node or ID, or a value that is not finite, gets `BAD_PAYLOAD`. A derived parameter gets `NOT_SUPPORTED`: its chain sets it and would overwrite the change. An inner parameter that is not derived (protocol version 9) is set live and marks the sound edited, but is not shown on the pedal's display and has no knob there.

The pedal clamps the value to the parameter's range and rounds enum and integer values, then replies `VALUES_CHANGED` with the value it applied. It does not send a notification for that parameter as well, but may send them for others the change affects, such as a compound's children.

`VALUES_CHANGED`:

| Field | Type | Notes |
| --- | --- | --- |
| effect index | u8 | |
| count | u8 | Entries in this message |
| entries | | `count` times: node u8, parameter ID u8, value f32 |

The reply to `SET_PARAMETER` holds exactly one entry, the value applied, and carries the request's sequence number. Every other `VALUES_CHANGED` is a notification: it is sent only while subscribed, and it has sequence number 0. If more values changed than fit in one notification, the rest follow in further notifications, at the next checks (about every 33 ms), also with sequence number 0.

### `SELECT_EFFECT` (0x21)

Kept from before sounds; `SELECT_SOUND` selects a sound directly.

| Field | Type |
| --- | --- |
| effect index | u8 |

Selects the first valid sound on that chain, unless the chain is already playing. Refused with `BAD_STATE` if no valid sound uses it, in the tuner, in settings and while the sound menu is open. Replies `STATE`. (Before sounds: selects the effect, leaving preset mode first.)

### `SET_BYPASS` (0x22)

| Field | Type |
| --- | --- |
| bypassed | u8 (1 bypass, 0 effect on) |

Allowed while playing, with or without the sound menu open. Uses the bypass type chosen in settings. Replies `STATE`.

### `SET_FUNCTION` (0x27)

Turns one of the pedal's functions on or off, as the footswitch holds do (protocol version 21).

| Field | Type | Notes |
| --- | --- | --- |
| function | u8 | 0 the tuner, 1 the metronome, 2 the expression pedal controls volume |
| on | u8 | 1 on, 0 off |

Replies `STATE`. Asking for what is already so changes nothing and is not an error. Otherwise `BAD_STATE` where the footswitch would do nothing:

| Function | On | Off |
| --- | --- | --- |
| Tuner | While playing (an invalid sound too) with the sound menu closed | In the tuner |
| Metronome | While playing a valid sound, with or without the sound menu open. It is accepted when the sound makes no click (`STATE`'s functions bit 0): it is then heard on the next sound that does | The same |
| Volume | While playing a valid sound that does not use the expression pedal, with one plugged in, with or without the sound menu open | While playing, with or without the sound menu open |

An unknown function or a value other than 0 or 1 gets `BAD_PAYLOAD`. The tuner mutes the pedal's output (on the amp build the loop's, not the right output's). Opening it can store a setting waiting to be written first, so allow 5 seconds for the reply.

### `TUNER` (0x9C)

What the tuner reads, sent only while subscribed and in the tuner (mode 2): once when it opens, after the `STATE` that says so, then when the reading changes, at most every 100 ms (protocol version 21). Always a notification, with sequence number 0. The app shows it only while `STATE` says the tuner is open.

| Field | Type | Notes |
| --- | --- | --- |
| note | u8 | 0 C, 1 C#, up to 11 B, or 255 for no note |
| octave | i8 | Octave 4 starts at middle C; 0 for no note |
| cents | f32 | How far from the note, negative for flat. Smoothed, so it can briefly pass 50 either way; 0 for no note |
| frequency | f32 | Hz; 0 for no note |
| reference | f32 | The A above middle C in Hz, from the tuner reference setting |

## Sounds

Messages `0x15`, `0x25`, `0x33`, `0x34` and `0x96` (protocol version 6) read and replace the pedal's list of sounds, select one and save one ([sounds](design/sounds.md)).

### Sound list record

Little-endian. Strings are a length u8 followed by the characters. The same record is stored in flash.

| Field | Type | Notes |
| --- | --- | --- |
| format | u8 | 1. Another value is a format this app does not know |
| count | u8 | Sounds, 1-64 |
| sounds | | Each as below |

Each sound:

| Field | Type | Notes |
| --- | --- | --- |
| chain | string | Type key of the chain it plays, as in `EFFECT_LIST`; up to 15 characters |
| name | string | Up to 23 characters; empty to show the chain's name |
| flags | u8 | Bit 0: apply its saved tempo when selected, rather than carrying the tempo over |
| schema version | u16 | The chain's schema version when its values were saved |
| value count | u8 | Up to 64; then each value: node u8, parameter ID u8, value f32 |

A parameter the sound does not mention takes its default. Node 0's parameters are the chain's own; from protocol version 9 a sound can also hold a chain's inner parameters that are not derived (nodes 1 and later), and a sound saved on the pedal holds those that differ from their defaults. Applying a sound sets each of them to its saved value or its default. A sound with no values plays the chain at its defaults and fits any schema version. The longest list is 27,394 bytes.

### `GET_SOUNDS` (0x15) and `SOUNDS` (0x96)

`GET_SOUNDS`:

| Field | Type |
| --- | --- |
| start | u16 (byte offset in the record) |

`SOUNDS`:

| Field | Type | Notes |
| --- | --- | --- |
| list version | u16 | Changes whenever the list changes. From version 16 it starts at an unpredictable value at each startup, so a list version read before the pedal restarted says nothing about the list after it; read it again after `HELLO` |
| total | u16 | Bytes in the whole record |
| start | u16 | As requested |
| count | u16 | Bytes in this message (up to 500) |
| bytes | | `count` bytes of the record, from `start` |

Request again with `start + count` until it equals `total`. If the list version differs between pages, the list changed while it was read (a save from the pedal's menu, say): start again from 0. A start past the end gets `BAD_PAYLOAD`.

A sound whose chain the pedal does not build, or whose values were saved with another schema version than the chain's (see `EFFECT_LIST`), is invalid: it is kept, shows `Invalid` on the pedal and passes audio through. From version 15 so, at startup, is a sound whose chain is built with the same schema version but whose values do not fit it (as `PUT_SOUNDS` checks below), which only `PUT_CONFIGURATION` can store; the pedal logs which sound and why. Before version 15 such a sound was played with whatever its values did.

### `PUT_SOUNDS` (0x33)

| Field | Type | Notes |
| --- | --- | --- |
| list version | u16 | The list version of the list this one replaces, as `SOUNDS` gave it; the same on every page (protocol version 15) |
| start | u16 | Byte offset of this page in the record |
| total | u16 | Bytes in the whole record |
| bytes | | At least 1, filling the rest of the payload |

Replaces the whole list. Send the record in pages, in order, from start 0; the pedal replies `ACK` to each. A page starting at 0 begins a new list and discards one in progress. A page that does not continue the list in progress, or would pass `total`, gets `BAD_PAYLOAD` and discards it.

Each page's list version is compared with the pedal's current one. If they differ, the list changed after the app read it (a save from the pedal's menu, say): the pedal replies `CHANGED`, discards the list in progress and writes nothing. The app should read the list again and ask the user before sending it, a restore from a backup included. There is no way to skip the check.

When the last page arrives, the pedal decodes and checks the list. It refuses, with `BAD_PAYLOAD`, a malformed record, an empty list, or a sound whose chain is built with the same schema version but whose values do not fit it (an unknown or repeated ID, an unknown node, a derived inner parameter, or a value that is not finite, outside the parameter's range, or not whole for an enum or integer). A sound on a chain the pedal does not build, or with another schema version, is accepted and kept as invalid, so a backup restores after a firmware update that changed one chain. It refuses with `BAD_STATE` in the tuner, in settings and while the sound menu is open.

Otherwise the pedal writes the list to flash, with audio passing through dry, and replies `ACK` once it is stored (allow 5 seconds; see [Connection](#connection)). If the write fails, it keeps the previous list and replies `STORAGE_FAILED`. It then selects the sound at the same position, or the last one if the list is shorter; edits to the current sound are dropped.

### `SELECT_SOUND` (0x25)

| Field | Type |
| --- | --- |
| sound index | u8 (from 0) |

Selects a sound, as the footswitches do: its chain if that differs, then its values, the tempo carrying over unless the sound uses its own. An index past the end gets `BAD_PAYLOAD`; the tuner, settings and an open sound menu get `BAD_STATE`. Replies `STATE`.

### `SAVE_SOUND` (0x34)

No payload. Stores the current values in the current sound, as the sound menu's Save does, and writes the list to flash before replying `ACK` (allow 5 seconds). Refused with `BAD_STATE` in the tuner, in settings, while the sound menu is open and on an invalid sound. If the write fails, the sound keeps its saved values and the pedal replies `STORAGE_FAILED`.

## Configuration

Messages `0x16`, `0x35` and `0x97` (protocol version 7) read the configuration the pedal is running and replace it ([configurations](design/configurations.md)). The record is the configuration record described there: its chains (single effects by type key, chains as [chain records](#chain-record)) and its sounds, each as in the [sound list record](#sound-list-record). `tools/chains/chainc.py --config` compiles one from JSON, written as [chain and configuration JSON](design/chain-json.md) specifies. An app that writes records from that JSON must give the same bytes.

### `GET_CONFIGURATION` (0x16) and `CONFIGURATION` (0x97)

`GET_CONFIGURATION`:

| Field | Type |
| --- | --- |
| start | u16 (byte offset in the record) |

`CONFIGURATION`:

| Field | Type | Notes |
| --- | --- | --- |
| source | u8 | 0 the built-in configuration, none being stored; 1 the stored one; 2 the built-in one, as no stored copy could be built; 3 the copy stored before the newest, as the newest could not be built |
| total | u16 | Bytes in the whole record |
| start | u16 | As requested |
| count | u16 | Bytes in this message (up to 501) |
| bytes | | `count` bytes of the record, from `start` |

Request again with `start + count` until it equals `total`. The record is the running configuration with the pedal's current sounds in place of its own, so changes made on the pedal are kept; a sound on a chain the configuration does not have is left out, with a warning in the log. A start past the end gets `BAD_PAYLOAD`. If the sound list changes between pages, the record does too: compare with `GET_SOUNDS`' list version, or read again.

When the source is 2 or 3, the log at startup says why the newest stored configuration was not used.

### `PUT_CONFIGURATION` (0x35)

| Field | Type | Notes |
| --- | --- | --- |
| list version | u16 | The version of the sound list this configuration's sounds replace, as `SOUNDS` gave it; the same on every page (protocol version 16) |
| start | u16 | Byte offset of this page in the record |
| total | u16 | Bytes in the whole record, up to 65535 |
| bytes | | At least 1, filling the rest of the payload |

Replaces the configuration. Pages go in order, as for `PUT_SOUNDS`; the pedal replies `ACK` to each, and a page that does not continue the record in progress gets `BAD_PAYLOAD` and discards it.

When the last page arrives, the pedal checks what it can without building the configuration, and refuses with `BAD_PAYLOAD`, logging why: a record that does not decode, no chains, an effect this firmware does not have (as a chain or inside one), a chain record that does not decode, or more uses of an effect than its buffer pool holds (32 delays, 8 mod delays, 16 reverbs, 8 slapbacks, 4 12-strings, 8 choruses, 8 flangers, 8 detunes, 8 harmonisers; `COSTS` gives the pedal's own). It refuses with `BAD_STATE` in the tuner, in settings, with the sound menu open, or while a restart is pending.

If the configuration has sounds, the last page's list version is then compared with the pedal's current one. If they differ, the list changed after the app read it (a save from the pedal's menu, say): the pedal replies `CHANGED`, discards the record and writes nothing, neither the configuration nor its sounds. A configuration without sounds leaves the list alone, so its list version is not compared, but it must still be sent. The app should read the list version just before asking the user to confirm the upload, and say if it has moved since the configuration's sounds were read; a configuration from a file included. There is no way to skip the check.

Otherwise it writes the record to flash, in the copy not in use, so the running configuration stays stored as the previous one. If the configuration has sounds, they replace the pedal's stored sound list; one without sounds leaves the list as it is (if none is stored, the pedal first stores the list it is using, so the restart does not lose it; protocol version 22). This upload is the only time a configuration's sounds replace a stored list. Their values are not checked against their chains, which are not built until the restart: a sound whose values do not fit its chain is kept and is invalid at startup (from version 15; see [`SOUNDS`](#get_sounds-0x15-and-sounds-0x96)). At startup a stored sound list is always used, and a configuration's sounds are the list only while none is stored or it cannot be read ([sounds](design/sounds.md#startup)). A failed write of the configuration gets `STORAGE_FAILED` and changes nothing; a failed write of its sounds is logged and the previous sounds stay. The pedal then replies `ACK` (allow 5 seconds), passes audio through dry, and about half a second later restarts to build it. The serial port disappears and comes back: send `HELLO` again.

Heap and CPU can only be measured by building. At startup, if the stored configuration cannot be built in full (a chain left out for heap or CPU), the pedal uses the copy stored before it, or else the built-in configuration, and reports it in `CONFIGURATION`'s source. For CPU, a chain is left out at `LIMITS`' refuse level on the first startup after the upload, the restart that follows it, and at its keep level on every later one (protocol version 18; [limits](#get_limits-0x17-and-limits-0x98)). The pedal tells the first from a marker it leaves before that restart, which survives a reset but not a power cycle: if the power is cut between storing and restarting, the first startup applies keep. Nothing stored is erased. A chain that is built but whose record cannot be set up (an unknown parameter, say) does not count: it is listed, passes audio through and shows the fault.

### `RESTORE_DEFAULTS` (0x36)

Payload: empty. Deletes the stored sound list and the stored configuration, so the pedal runs the configuration built into its firmware, with that configuration's sounds (protocol version 22). The settings are kept, a change waiting to be written included, and so are the [cab impulse responses](#cab-impulse-responses). An app asks the user to confirm first: everything saved in the pedal's sounds and chains goes, and the app can get it back only from a file.

Refused with `BAD_STATE` in the tuner, in settings, with the sound menu open, or while a restart is pending. A failed write gets `STORAGE_FAILED`: the pedal stays on its configuration and sounds, and does not restart. Otherwise the pedal replies `ACK` (allow 5 seconds), passes audio through dry, and about half a second later restarts, as after `PUT_CONFIGURATION`. `CONFIGURATION`'s source is then 0, built in, and there is no configuration stored before it to fall back to. With nothing stored it does the same.

Until a sound or a configuration is next stored, the pedal keeps no list of its own, so a firmware update brings its new chains and sounds with it. The sounds are deleted first: if the power is cut between the two, the pedal starts with the stored configuration and that configuration's sounds, and the app can ask again.

## Limits

Messages `0x17`, `0x18`, `0x98` and `0x99` (protocol version 8) say what a configuration can hold and what its parts cost, so the app can warn while one is edited. They are advice: `PUT_CONFIGURATION` and the pedal's startup still check for themselves ([configuration](#configuration)). CPU is given in per mille of an audio block; only the selected chain runs, so each chain is compared with a block on its own.

### `GET_LIMITS` (0x17) and `LIMITS` (0x98)

`GET_LIMITS` has no payload. `LIMITS`:

| Field | Type | Notes |
| --- | --- | --- |
| block | u16 | Microseconds in an audio block (48 samples; 1000 at 48 kHz) |
| warn | u16 | Per mille: a chain at or over this is logged as a warning at startup (700; 570 on the amp build, protocol version 23) |
| refuse | u16 | Per mille: a chain at or over this is left out at startup (850; 720 on the amp build) |
| heap free | u32 | Bytes of heap free now, with the configuration built |
| heap reserve | u32 | Bytes: no more effects are built once less than this is free (32768) |
| max chains | u8 | In a configuration (48) |
| max sounds | u8 | In a configuration or the sound list (64) |
| max values | u8 | In a sound (64) |
| max nodes | u8 | In a chain record (32) |
| max mappings | u8 | In a chain record (64) |
| max configuration bytes | u16 | The longest configuration record the pedal stores |
| keep | u16 | Per mille: on a startup other than the first after an upload, a chain at or over this is left out (920; 790 on the amp build; protocol version 18) |

The warn, refuse and keep levels apply to each built chain's own measurement at startup, as `COSTS` table 1 reports it, and take the larger of its two figures: a chain is warned of when `max(default, max)` is at or over warn. It is left out when that is at or over refuse on the first startup after `PUT_CONFIGURATION` stored the configuration, and when it is at or over keep on any other startup (protocol version 18; before, refuse applied at every startup). A chain's measurement varies by a point or two between startups, so a configuration once accepted is kept unless a chain has grown well past refuse; a chain between refuse and keep on a later startup is kept, with a warning in the log. The built-in configuration is never uploaded, so keep applies to it. In practice that is usually the cost at maximum. Adding up the figures of a chain's effect types (`COSTS` table 0) gives only the app's estimate. A single effect is measured in the same way as a chain.

### `GET_COSTS` (0x18) and `COSTS` (0x99)

`GET_COSTS`:

| Field | Type | Notes |
| --- | --- | --- |
| table | u8 | 0 effect types, 1 chains |
| start | u8 | Index of the first entry |

`COSTS`:

| Field | Type | Notes |
| --- | --- | --- |
| table | u8 | As requested |
| total | u8 | Entries in the table |
| start | u8 | As requested |
| count | u8 | Entries in this message |
| entries | | `count` entries, as below |

Request again from `start + count` until it reaches `total`. A start past `total` or a table other than 0 or 1 gets `BAD_PAYLOAD`.

An entry of table 0, one for each effect type the firmware has, in key order:

| Field | Type | Notes |
| --- | --- | --- |
| key | str | The type key, as in a configuration or chain record |
| limit | u8 | Instances its buffer pool holds; 255 for a type with no pool, limited only by the heap |
| used | u8 | Instances the running configuration has, as chains and inside them |
| heap | u32 | Bytes of heap one instance takes |
| external | u32 | Bytes of external RAM one instance claims from its pool |
| default | u16 | Per mille of a block at its defaults; 65535 if not measured |
| max | u16 | The same, with every parameter at its maximum |
| mono default | u16 | Per mille of a block at its defaults, processing one channel, as inside a split block; 65535 if not measured (protocol version 20). On the amp build, which is mono, the same as default |
| mono max | u16 | The same, with every parameter at its maximum |

The pedal measures one instance of each type at startup, before it builds the configuration, so every type has figures whatever the configuration holds. One left unmeasured (65535) means the heap was too low to build it.

An entry of table 1, one for each chain the pedal built, in effect index order (`LIST_EFFECTS`): heap u32, external u32, default u16 and max u16, as above, measured on the chain itself. It has no mono figures.

To estimate a chain being edited, the app can add up the entries of the effect types it uses, taking the mono figures for effects inside a split block (some effects cost nearly as much in mono as in stereo, such as the reverb, so half the stereo figure would be wrong): chains add little of their own, but the figure is an estimate, and the pedal measures the chain when it builds it. Heap and external RAM are needed for every chain at once, as all are built at startup; CPU only for each chain alone.

## Cab impulse responses

The amp build's cab simulator, on the right output, plays through its filters or through a recorded cabinet impulse response (IR). The pedal keeps up to 8 IRs, in numbered slots, and the Cab setting (ID 11, [settings](#get_settings-0x19-and-settings-0x9a)) chooses one for the whole pedal, whatever sound is playing (protocol version 23). With an IR, Cab level still applies; Cab rolloff and Cab presence are the filters' and do nothing. While the chosen slot is empty the filters play, and the setting stays as it is.

The stereo build has no cab simulator and no Cab setting, but keeps IRs and answers these messages, so switching builds loses none. An IR is stored on the pedal and cannot be read back.

### `GET_CAB_IRS` (0x1B) and `CAB_IRS` (0x9D)

`GET_CAB_IRS`: empty. `CAB_IRS`:

| Field | Type | Notes |
| --- | --- | --- |
| slots | u8 | 8 |
| max samples | u16 | The longest IR a slot holds (2048) |
| playing | u8 | What the cab plays now: 0 the filters, else the slot, from 1. 0 on the stereo build |
| records | | One for each slot, in order: samples u16 (0 for an empty slot), then name, string with u8 length |

It always fits one message. The slots change only by the messages below, and what is playing also with the Cab setting.

### `PUT_CAB_IR` (0x37)

| Field | Type | Notes |
| --- | --- | --- |
| slot | u8 | From 0; the same on every page |
| start | u16 | Byte offset of this page in the record |
| total | u16 | Bytes in the whole record |
| bytes | | At least 1, filling the rest of the payload |

Stores an IR in a slot, replacing what is there. Pages go in order, as for `PUT_SOUNDS`: the pedal replies `ACK` to each, and a page that does not continue the record in progress, for its slot, gets `BAD_PAYLOAD` and discards it. The record:

| Field | Type | Notes |
| --- | --- | --- |
| format | u8 | 1 |
| name | string with u8 length | Up to 23 bytes, no control characters |
| gain | f32 | Multiplies the samples: above 0, up to 16 |
| sample count | u16 | 1 to max samples |
| samples | i24 × count | Signed, little-endian, one channel at 48 kHz: the value divided by 2^23 |

The pedal does nothing to the samples but apply the gain: converting the sample rate, trimming the silence before the sound, fading the end and evening out the level are the app's. It adds no delay of its own.

When the last page arrives the pedal checks the record and refuses one that is not as above, or whose samples are all 0, with `BAD_PAYLOAD`. It refuses with `BAD_STATE` in the tuner, in settings, with the sound menu open, or while a restart is pending. Otherwise it writes the slot to flash, with the effects passing audio through dry, and replies `ACK` once it is stored (allow 5 seconds). A failed write gets `STORAGE_FAILED` and the slot keeps what it had, as it does if the power is cut. If the slot is the one playing, the cab changes to the new IR.

### `DELETE_CAB_IR` (0x38)

| Field | Type | Notes |
| --- | --- | --- |
| slot | u8 | From 0 |

Empties a slot. An empty one is not an error. The refusals are `PUT_CAB_IR`'s. If the slot was playing, the cab goes to the filters.

## Retired messages

Types `0x23` (`LOAD_PRESET`), `0x30`-`0x32` (`GET_PRESET`, `PUT_PRESET`, `DELETE_PRESET`) and `0xA0` (`PRESET`) read and wrote the 16 preset slots of firmware before sounds (protocol version 4). From version 6 the pedal replied `NOT_SUPPORTED` to them; from version 17 they are retired, the pedal answers them with `UNKNOWN_TYPE` as any type it does not handle, and the numbers stay reserved: no later version reuses them.

## Settings

Messages `0x19`, `0x26` and `0x9A` (protocol version 11) read and set the pedal's settings: what its settings menu holds, and the expression pedal's calibration ([storage](design/presets-and-storage.md#global-settings)). Settings belong to the pedal, not to a configuration.

### `GET_SETTINGS` (0x19) and `SETTINGS` (0x9A)

`GET_SETTINGS` carries the first setting wanted (u8). `SETTINGS`:

| Field | Type | Notes |
| --- | --- | --- |
| total | u8 | Settings in all |
| start | u8 | As requested |
| count | u8 | Settings in this message |
| records | | `count` parameter records, as in [`EFFECT_DESCRIPTION`](#describe_effect-0x12-and-effect_description-0x92), with node 0 |

Read on from `start + count` until `total`. A `start` past the end gets `BAD_PAYLOAD`. A setting's ID is stable and is what `SET_SETTING` names; the display row is where the settings menu shows it, and the binding is the knob it is on, if any (from version 19 no setting is on an encoder or a push; heel and toe share one row). The step is what one click of E2 changes a value by. The settings are:

| ID | Setting | Range |
| --- | --- | --- |
| 0 | Tuner reference | 420-460 Hz |
| 1 | Metronome level | 0-1 |
| 2 | Metronome sound | Bass, Snare, High, Click |
| 3 | Bypass type | Pass, True |
| 4 | Cab rolloff (amp only) | 2500-7000 Hz |
| 5 | Cab presence (amp only) | -6 to 9 dB |
| 6 | Cab level (amp only) | -12 to 12 dB |
| 7 | Start On | First, Last: the sound the pedal starts on |
| 9 | Expression pedal heel | 0-1, the fraction of the input's range read at the heel |
| 10 | Expression pedal toe | 0-1, read at the toe |
| 11 | Cab (amp only) | Filter, IR 1 to IR 8: what the cab simulator plays through (protocol version 23; [cab impulse responses](#cab-impulse-responses)) |

ID 8, the sound to start on, is internal and not listed. A later version may add settings; an app shows what the records describe.

While subscribed (`SUBSCRIBE`), the app is sent `SETTINGS` from start 0, with sequence number 0, when the settings change on the pedal: as they are changed in its settings menu, and at the end of a sweep of the expression pedal, at most every 33 ms (version 19; before, only on leaving the menu). Read the rest of the pages if `count` is less than `total`.

#### The settings menu

From version 19 the menu works as a sound's parameters do. E1 selects a setting in row order, wrapping, and the display scrolls to show it; E1's push starts or ends editing it; E2 changes it while editing. The knobs set the settings on them, with pickup: every knob waits when the menu opens, and one waits again after the app or E2 changes its setting. For the expression pedal's row, E1's push starts a sweep and the next push ends it, setting heel and toe. A press of footswitch B1 leaves. A change applies at once, from the pedal or the app, and is stored on leaving.

While the menu is open (`STATE` mode 3), `STATE`'s selected row, first row, pickup bits and flag bit 5 describe the menu: a setting is matched to the selected row by the display row in its record.

### `SET_SETTING` (0x26)

| Field | Type |
| --- | --- |
| id | u8 |
| value | f32 |

Sets a setting and applies it at once; replies `SETTINGS` from start 0. The value is clamped to the range, and rounded for an enum. The pedal stores it two seconds after the last `SET_SETTING`, once the pedal has been quiet for a second, so a write passing audio dry is not heard; leaving the settings menu or entering the tuner stores it sooner. An unknown or internal ID, a value that is not finite, or a heel and toe less than 0.2 apart get `BAD_PAYLOAD`. In the settings menu the pedal shows the change and stores it on leaving (version 19; before, it refused). `BAD_STATE` in the tuner, while a restart is pending, and for heel or toe while the expression pedal is being swept.

## Errors

### `ERROR` (0xFF)

| Field | Type | Notes |
| --- | --- | --- |
| code | u8 | See below |
| request type | u8 | Type of the failed request, or 0 if it could not be read |

| Code | Name | Meaning |
| --- | --- | --- |
| 1 | `BAD_FRAME` | COBS decoding or CRC failed, or the frame was shorter than 4 bytes |
| 2 | `TOO_LONG` | The frame exceeded the maximum size and was discarded |
| 3 | `UNKNOWN_TYPE` | The pedal does not handle this message type |
| 4 | `BAD_PAYLOAD` | The payload length or a value is invalid for this type |
| 5 | `NOT_SUPPORTED` | Valid request that this pedal cannot carry out |
| 6 | `BAD_STATE` | Valid request that the pedal cannot carry out in its current mode (protocol version 3) |
| 7 | `STORAGE_FAILED` | Writing to flash failed; nothing was changed (protocol version 4) |
| 8 | `CHANGED` | What the request replaces has changed since the app read it; nothing was changed. Sent for `PUT_SOUNDS` (protocol version 15) and `PUT_CONFIGURATION` (protocol version 16) |

Errors for frames the pedal could not read are sent only while connected, with sequence number 0. An app treats a code it does not know as a failure of the request, as for any other code.

## Compatibility

The protocol version increases when a change would break an existing app or firmware, or when it adds messages an app needs to know about. Adding fields at the end of a pedal → app message does not change the version. Before DaisyFX v1.0.0 a version could change any message; from v1.0.0 the rules below apply.

| Version | Changes |
| --- | --- |
| 1 | Connection, logging, bootloader entry |
| 2 | Effect messages `0x10`-`0x13` |
| 3 | Editing and notifications `0x20`-`0x24`, `VALUES_CHANGED`, error `BAD_STATE` |
| 4 | Presets `0x30`-`0x32`, `PRESET`, error `STORAGE_FAILED` |
| 5 | `GET_CHAIN` and `CHAIN`; `EFFECT_LIST` chain flag; a length byte in each `EFFECT_DESCRIPTION` record; the log level returns to info when the app is gone. Clarified: connection timing, one request at a time, USB IDs, control indices |
| 6 | Sounds replace effect and preset modes: `GET_SOUNDS`, `SOUNDS`, `PUT_SOUNDS`, `SELECT_SOUND`, `SAVE_SOUND`; `STATE` reports the sound index, the edited flag and the sound count; `LOAD_PRESET` and the preset messages `0x30`-`0x32` reply `NOT_SUPPORTED` |
| 7 | `GET_CONFIGURATION`, `CONFIGURATION` and `PUT_CONFIGURATION`: the configuration is read and replaced, and the pedal restarts to build it |
| 8 | `GET_LIMITS`, `LIMITS`, `GET_COSTS` and `COSTS`: what a configuration can hold and what each effect type and chain costs |
| 9 | A chain's inner parameters that it does not set are editable: not flagged derived, set by `SET_PARAMETER`, saved in sounds and accepted by `PUT_SOUNDS` |
| 10 | Chain record format 2: starting values for inner parameters, in `GET_CHAIN`, `CONFIGURATION` and `PUT_CONFIGURATION` |
| 11 | Settings: `GET_SETTINGS`, `SET_SETTING`, `SETTINGS` and its notification |
| 12 | `DESCRIBE_TYPE` and `TYPE_DESCRIPTION`: an effect type's description by type key, whatever the configuration holds. Clarified: the JSON form of chains and configurations ([chain and configuration JSON](design/chain-json.md)); which replies carry the request's sequence number; that every chain control record has every field; what a time value means in tempo mode; the sequence number of further `VALUES_CHANGED`; that the CPU limits compare a chain's larger figure; when a configuration's sounds replace the sound list |
| 13 | `INFO` gives the number of knobs, encoders, footswitches and display rows. Bindings: an effect's parameters are on a knob, the expression pedal (binding 4) or none, and a chain's controls on a knob or none; encoder and push-button bindings are for settings only, a push binding's control is its encoder's index, and the pedal refuses a chain control on an encoder, a button or a knob it does not have. A time parameter's mode toggle is on E2's push while it is selected. Two parameters may share a knob, each with its own pickup. `STATE` gives the display row E1 has selected, whether E2 is editing it (flag bit 5) and which knobs wait to be picked up. `INFO`'s display rows are those for parameters, above the always-shown status line (8); a chain control on another row is refused |
| 14 | `INFO` ends with the knob for each macro role, so an app takes the pairing from the pedal rather than from the firmware's conventions |
| 15 | `PUT_SOUNDS` starts each page with the list version it replaces, and a list that has changed since gets the new error `CHANGED`. `PUT_SOUNDS` gets `CHANGED` or `BAD_PAYLOAD` and nothing is written. `STATE` flag bit 6: the sound menu is open. A sound whose values do not fit its chain at the same schema version, as a configuration can store, is invalid at startup. Clarified: a parallel block's settings' ranges and defaults |
| 16 | `PUT_CONFIGURATION` starts each page with the sound list version its sounds replace, and a configuration with sounds gets `CHANGED` if the list has changed since; nothing is written. The list version starts at an unpredictable value at each startup |
| 17 | Display rows scroll: `INFO` ends with the row limit (32), an effect's parameters and a chain's controls may use rows below it, `STATE` ends with the first row shown, and E1 moves in row order. The preset messages `0x23`, `0x30`-`0x32` and `0xA0` are retired: `UNKNOWN_TYPE`, numbers reserved |
| 18 | A configuration the pedal has accepted is kept: the refuse level applies only to the first build after `PUT_CONFIGURATION`, and every other startup leaves out a chain only at the new keep level, which `LIMITS` ends with (920). Before, a chain whose measurement varied between startups could make a stored configuration unusable on a later one |
| 19 | The settings menu is open to the app: `SET_SETTING` works while it is open, `SETTINGS` is sent as settings change in it, and `STATE`'s selected row, first row, pickup bits and flag bit 5 describe it. It is worked as a sound's parameters are, with E1 selecting and E2 editing, so no setting is on an encoder or a push; the expression pedal's heel and toe have a display row. `INFO`'s oldest app version is the firmware's own from here on |
| 20 | Split blocks: chain node kind 3 and routing 3, which run different effects on the left and right channels in mono, with their settings (mix to mono, a level for each side) and an empty series block as a dry side. `COSTS` table 0 entries end with the mono figures |
| 21 | `SET_FUNCTION`: the app turns the tuner, the metronome and expression pedal volume on and off. `TUNER`: what the tuner reads. `STATE` ends with what those functions can do now |
| 22 | `RESTORE_DEFAULTS`: back to the configuration built into the firmware, and its sounds. The pedal stores a sound list only once a sound is saved or the list changed, not at its first startup, so until then the built-in sounds follow the firmware |
| 23 | Cab impulse responses: `GET_CAB_IRS`, `CAB_IRS`, `PUT_CAB_IR` and `DELETE_CAB_IR`, and the Cab setting (ID 11) on the amp build, whose `LIMITS` levels come down to leave room for one |

Firmware and app should each say clearly when the other side's version is not one they support.

### Compatibility

Decided by the owner 2026-12-15: while the only pedals are the owner's own (two, December 2026), there is no backwards compatibility. Firmware and app move together, and each says clearly when the other's version is not the one it works with.

- A change may alter or remove any message, field or value. It takes the next protocol version and is listed in the table above. Type numbers retired so far (`0x23`, `0x30`-`0x32`, `0xA0`) are still not reused, so a mismatched app or firmware cannot misread them.
- `HELLO`, `INFO` (up to and including its oldest app version) and `ENTER_BOOTLOADER` keep their layout, so an app at any version can always say what is wrong and update the firmware.
- From protocol version 19, `INFO`'s oldest app version is the firmware's own protocol version, and an app supports exactly its own protocol version, with no features turned on by version. With any other version the app tells the user which side to update and offers only what needs `HELLO`, `INFO` and `ENTER_BOOTLOADER` (the firmware update).
- An app still ignores bytes after the fields it knows and values it does not know, as it would any untrusted input, rather than failing on them.
- A firmware update need not keep the stored sounds, configuration and settings: a stored format may change with a deliberate reset instead of a migration ([storage compatibility rules](design/presets-and-storage.md#compatibility-rules)). Back them up in DaisyControl before updating, and restore them after.
- Files (chain files, configuration files, sound backups, chain library indexes) keep their format numbers, so a reader refuses a newer format with a message saying what to update. A reader need read only the current format of each: a format change rewrites DaisyChains' chains and the readers' test files.

Versions 17 and 18 (DaisyFX v1.0.0 to v1.1.0) followed one-way compatibility: every message of version 17 kept its layout, later versions only added, and an app worked with every firmware from v1.0.0 on. Those rules ended with this decision. Compatibility comes back, by the owner's decision, before a pedal goes to anyone else.

