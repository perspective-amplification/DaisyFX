// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_PROTOCOL_H
#define PERSPECTIVE_CORE_LINK_PROTOCOL_H

// Constants for the control protocol. docs/protocol.md is the reference;
// keep the two in step.

#include <cstddef>
#include <cstdint>

namespace perspective {
namespace link {

constexpr uint16_t kProtocolVersion = 23;

// The oldest app protocol version this firmware works with, sent at the end of
// INFO: this firmware's own version, as there is no backwards compatibility
// for now (docs/protocol.md, "Compatibility"). The pedal does not refuse an
// app for its version: the app decides from INFO.
constexpr uint16_t kOldestAppVersion = kProtocolVersion;

// Decoded frame: type, seq, payload, crc16.
constexpr size_t kFrameOverhead = 4;
constexpr size_t kMaxPayload    = 508;
constexpr size_t kMaxFrame      = kMaxPayload + kFrameOverhead;

// COBS adds one byte per started 254-byte block (at least one), plus the
// trailing 0x00 delimiter.
constexpr size_t CobsMaxEncodedSize(size_t decoded) {
    return decoded + decoded / 254 + 1;
}
constexpr size_t kMaxEncodedFrame = CobsMaxEncodedSize(kMaxFrame) + 1;

enum class MessageType : uint8_t {
    // App to pedal
    Hello           = 0x01,
    Ping            = 0x02,
    EnterBootloader = 0x03,
    SetLogLevel     = 0x04,
    GetState        = 0x10,
    ListEffects     = 0x11,
    DescribeEffect  = 0x12,
    GetValues       = 0x13,
    GetChain        = 0x14,
    GetSounds       = 0x15,
    GetConfiguration = 0x16,
    GetLimits       = 0x17,
    GetCosts        = 0x18,
    GetSettings     = 0x19,
    DescribeType    = 0x1A,
    GetCabIrs       = 0x1B,
    SetParameter    = 0x20,
    SelectEffect    = 0x21,
    SetBypass       = 0x22,
    Subscribe       = 0x24,
    SelectSound     = 0x25,
    SetSetting      = 0x26,
    SetFunction     = 0x27,
    PutSounds       = 0x33,
    SaveSound       = 0x34,
    PutConfiguration = 0x35,
    RestoreDefaults  = 0x36,
    PutCabIr         = 0x37,
    DeleteCabIr      = 0x38,

    // Pedal to app
    Ack               = 0x80,
    Info              = 0x81,
    Pong              = 0x82,
    Log               = 0x83,
    State             = 0x90,
    EffectList        = 0x91,
    EffectDescription = 0x92,
    Values            = 0x93,
    ValuesChanged     = 0x94,
    Chain             = 0x95,
    Sounds            = 0x96,
    Configuration     = 0x97,
    Limits            = 0x98,
    Costs             = 0x99,
    Settings          = 0x9A,
    TypeDescription   = 0x9B,
    Tuner             = 0x9C,
    CabIrs            = 0x9D,
    Error = 0xFF,
};

// Retired (protocol version 17): 0x23 LOAD_PRESET, 0x30-0x32 GET_PRESET,
// PUT_PRESET and DELETE_PRESET, and 0xA0 PRESET, the preset slots of
// firmware before sounds. The pedal answers them UNKNOWN_TYPE, as any type
// it does not handle; the numbers stay reserved and are never reused.

enum class ErrorCode : uint8_t {
    BadFrame     = 1,
    TooLong      = 2,
    UnknownType  = 3,
    BadPayload   = 4,
    NotSupported = 5,
    BadState     = 6,
    StorageFailed = 7,
    Changed      = 8,  // What the request replaces changed since it was read (PUT_SOUNDS version 15, PUT_CONFIGURATION 16)
};

enum class LogLevel : uint8_t {
    Error = 0,
    Warn  = 1,
    Info  = 2,
    Debug = 3,
};
constexpr uint8_t kLogLevelCount = 4;

enum class Platform : uint8_t {
    Unknown = 0,
    Stereo  = 1,
    Amp     = 2,
};

enum class BootloaderVersion : uint8_t {
    None   = 0,
    PreV6  = 1,
    V6_0   = 2,
    V6_1Up = 3,
};

} // namespace link
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_PROTOCOL_H
