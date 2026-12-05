# Control protocol

The message protocol between a Daisy firmware and a control app (DaisyControl). This document is the reference for both sides: the firmware implementation is in `core/link/`, and the app must follow this document rather than the C++ source.

Protocol version: **1**.

The protocol is independent of the transport. Version 1 is used over USB CDC serial (Web Serial in the browser) on the Daisy Seed's built-in micro-USB socket. Baud rate and other line settings are ignored.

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

The maximum payload is 508 bytes (512-byte decoded frame). Later protocol versions will split larger data, such as effect descriptions, across several messages.

### Sequence numbers

The app chooses a sequence number for each request; using 1-255 and wrapping is recommended. Every reply (`ACK`, `INFO`, `PONG`, `ERROR`) carries the sequence number of the request it answers. Messages the pedal sends unprompted (`LOG`, and `ERROR` for a frame it could not read) use sequence number 0.

## Connection

The pedal sends nothing until it receives a valid frame. The app opens the port and sends `HELLO`; the pedal replies with `INFO`, then sends any log messages it buffered since startup, then live log messages.

The pedal treats the app as gone if the USB device is no longer configured, or if it cannot transmit for 250 ms (for example, because the port was closed and nothing is reading). It then discards anything queued and returns to buffering log messages until the next valid frame. The app should send `HELLO` each time it opens the port.

While not connected, the pedal keeps log messages in a fixed buffer. When the buffer is full, new messages are dropped and counted (see `LOG`).

## Messages

Types `0x01`-`0x7F` are sent by the app; types `0x80`-`0xFF` are sent by the pedal.

| Type | Name | Direction | Reply |
| --- | --- | --- | --- |
| `0x01` | `HELLO` | app → pedal | `INFO` |
| `0x02` | `PING` | app → pedal | `PONG` |
| `0x03` | `ENTER_BOOTLOADER` | app → pedal | `ACK`, then restart; or `ERROR` |
| `0x04` | `SET_LOG_LEVEL` | app → pedal | `ACK` or `ERROR` |
| `0x80` | `ACK` | pedal → app | |
| `0x81` | `INFO` | pedal → app | |
| `0x82` | `PONG` | pedal → app | |
| `0x83` | `LOG` | pedal → app | |
| `0xFF` | `ERROR` | pedal → app | |

### `HELLO` (0x01)

| Field | Type |
| --- | --- |
| app protocol version | u16 |

The pedal always replies with `INFO`, whatever version the app gives, so the app can identify the firmware and tell the user to update one side. The layouts of `HELLO` and `INFO` will not change in later versions, except that `INFO` may gain fields at the end.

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

The pedal sends log messages at this level and more severe ones. The default at startup is 2 (info). Replies `ACK`, or `ERROR` with `BAD_PAYLOAD` for an unknown level.

### `ACK` (0x80)

No payload. Confirms a request that has no other reply.

### `LOG` (0x83)

| Field | Type | Notes |
| --- | --- | --- |
| level | u8 | As for `SET_LOG_LEVEL` |
| time | u32 | Milliseconds since the pedal started |
| dropped | u16 | Messages lost immediately before this one because a buffer was full (saturates at 65535) |
| text | string | The rest of the payload |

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

Errors for frames the pedal could not read are sent only while connected, with sequence number 0.

## Compatibility

The protocol version increases when a change would break an existing app or firmware. Adding fields at the end of a pedal → app message does not change the version. Firmware and app should each say clearly when the other side's version is not one they support.
