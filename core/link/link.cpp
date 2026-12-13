// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "link.h"

#include <cstdio>
#include <cstring>

#include "cobs.h"
#include "crc16.h"

namespace perspective {
namespace link {

namespace {

void PutU16(uint8_t* out, uint16_t value) {
    out[0] = static_cast<uint8_t>(value & 0xFF);
    out[1] = static_cast<uint8_t>(value >> 8);
}

void PutU32(uint8_t* out, uint32_t value) {
    for (int i = 0; i < 4; i++) {
        out[i] = static_cast<uint8_t>((value >> (8 * i)) & 0xFF);
    }
}

// Appends a length-prefixed string, truncated to 255 bytes and to the space
// left. Returns the new length.
size_t PutString(uint8_t* out, size_t pos, size_t capacity, const char* text) {
    if (pos >= capacity) {
        return pos;
    }
    size_t len       = text ? std::strlen(text) : 0;
    size_t available = capacity - pos - 1;
    if (len > 255) {
        len = 255;
    }
    if (len > available) {
        len = available;
    }
    out[pos++] = static_cast<uint8_t>(len);
    std::memcpy(out + pos, text, len);
    return pos + len;
}

} // namespace

void Link::Init(Transport* transport, LinkSystem* system, const DeviceInfo& info) {
    transport_ = transport;
    system_    = system;
    info_      = info;
}

void Link::SetBeforeBootloader(BeforeBootloaderCallback callback, void* context) {
    beforeBootloader_        = callback;
    beforeBootloaderContext_ = context;
}

void Link::Service() {
    if (!transport_ || !system_) {
        return;
    }
    uint32_t now = system_->NowMs();

    if (connected_ && !transport_->IsReady()) {
        Disconnect();
    }

    ProcessReceived(now);

    uint32_t rxDropped = rxRing_.Dropped();
    if (rxDropped != rxDroppedSeen_) {
        char text[64];
        int  n = std::snprintf(text, sizeof(text), "Link: receive buffer overflow, %lu bytes lost",
                               static_cast<unsigned long>(rxDropped - rxDroppedSeen_));
        rxDroppedSeen_ = rxDropped;
        Log(LogLevel::Warn, text, n > 0 ? static_cast<size_t>(n) : 0);
    }

    if (connected_) {
        PumpTransmit(now);
    }
    ServiceReset(now);
}

bool Link::EncodeFrame(MessageType type, uint8_t seq, const uint8_t* payload, size_t len,
                       size_t& encodedLen) {
    if (len > kMaxPayload) {
        return false;
    }
    frameScratch_[0] = static_cast<uint8_t>(type);
    frameScratch_[1] = seq;
    if (len > 0) {
        std::memcpy(frameScratch_ + 2, payload, len);
    }
    uint16_t crc = Crc16(frameScratch_, len + 2);
    PutU16(frameScratch_ + 2 + len, crc);

    encodedLen                  = CobsEncode(frameScratch_, len + kFrameOverhead, encodeScratch_);
    encodeScratch_[encodedLen++] = 0;
    return true;
}

bool Link::Send(MessageType type, uint8_t seq, const uint8_t* payload, size_t len) {
    size_t encodedLen = 0;
    if (!EncodeFrame(type, seq, payload, len, encodedLen)) {
        return false;
    }
    return txFifo_.Push(encodeScratch_, encodedLen);
}

bool Link::SendError(ErrorCode code, uint8_t requestType, uint8_t seq) {
    uint8_t payload[2] = {static_cast<uint8_t>(code), requestType};
    return Send(MessageType::Error, seq, payload, sizeof(payload));
}

void Link::Log(LogLevel level, const char* text, size_t len) {
    if (static_cast<uint8_t>(level) > static_cast<uint8_t>(logLevel_)) {
        return;
    }

    constexpr size_t kHeader = 7;
    uint8_t          payload[kMaxPayload];
    if (len > kMaxPayload - kHeader) {
        len = kMaxPayload - kHeader;
    }
    payload[0] = static_cast<uint8_t>(level);
    PutU32(payload + 1, system_ ? system_->NowMs() : 0);
    PutU16(payload + 5, droppedLogs_);
    if (len > 0) {
        std::memcpy(payload + kHeader, text, len);
    }

    size_t encodedLen = 0;
    bool   queued     = false;
    if (EncodeFrame(MessageType::Log, 0, payload, kHeader + len, encodedLen)) {
        if (connected_) {
            if (txFifo_.Free() >= encodedLen + kReplyReserve) {
                queued = txFifo_.Push(encodeScratch_, encodedLen);
            }
        } else {
            queued = holdFifo_.Push(encodeScratch_, encodedLen);
        }
    }

    if (queued) {
        droppedLogs_ = 0;
    } else if (droppedLogs_ < 0xFFFF) {
        droppedLogs_++;
    }
}

void Link::ProcessReceived(uint32_t now) {
    uint8_t byte;
    while (rxRing_.Read(byte)) {
        if (byte == 0) {
            if (!rxDiscarding_ && rxLen_ > 0) {
                HandleEncodedFrame(now);
            }
            rxLen_        = 0;
            rxDiscarding_ = false;
        } else if (rxDiscarding_) {
            // Skip the rest of an oversized frame.
        } else if (rxLen_ < sizeof(rxFrame_)) {
            rxFrame_[rxLen_++] = byte;
        } else {
            rxDiscarding_ = true;
            rxLen_        = 0;
            if (connected_) {
                SendError(ErrorCode::TooLong, 0, 0);
            }
        }
    }
}

void Link::HandleEncodedFrame(uint32_t now) {
    size_t len = CobsDecode(rxFrame_, rxLen_, decoded_, sizeof(decoded_));
    bool   valid = len != kCobsError && len >= kFrameOverhead;
    if (valid) {
        uint16_t received = static_cast<uint16_t>(decoded_[len - 2] | (decoded_[len - 1] << 8));
        valid             = received == Crc16(decoded_, len - 2);
    }
    if (!valid) {
        if (connected_) {
            SendError(ErrorCode::BadFrame, 0, 0);
        }
        return;
    }

    bool wasConnected = connected_;
    if (!wasConnected) {
        Connect(now);
    }

    Dispatch(now, static_cast<MessageType>(decoded_[0]), decoded_[1], decoded_ + 2,
             len - kFrameOverhead);

    // Logs held while disconnected follow the reply to the first message.
    if (!wasConnected) {
        uint8_t chunk[64];
        while (!holdFifo_.Empty()) {
            size_t n = holdFifo_.Pop(chunk, sizeof(chunk));
            if (!txFifo_.Push(chunk, n)) {
                // Cannot happen with the current sizes; drop the rest whole
                // rather than send a broken frame.
                holdFifo_.Clear();
            }
        }
    }
}

void Link::Dispatch(uint32_t now, MessageType type, uint8_t seq, const uint8_t* payload,
                    size_t len) {
    const uint8_t typeByte = static_cast<uint8_t>(type);

    switch (type) {
        case MessageType::Hello:
            if (len < 2) {
                SendError(ErrorCode::BadPayload, typeByte, seq);
            } else {
                SendInfo(seq);
            }
            return;

        case MessageType::Ping:
            Send(MessageType::Pong, seq, payload, len);
            return;

        case MessageType::EnterBootloader:
            if (len != 0) {
                SendError(ErrorCode::BadPayload, typeByte, seq);
            } else if (info_.bootloader == BootloaderVersion::None) {
                SendError(ErrorCode::NotSupported, typeByte, seq);
            } else if (!resetPending_) {
                Send(MessageType::Ack, seq, nullptr, 0);
                if (beforeBootloader_) {
                    beforeBootloader_(beforeBootloaderContext_);
                }
                resetPending_     = true;
                resetRequestedMs_ = now;
            }
            return;

        case MessageType::SetLogLevel:
            if (len != 1 || payload[0] >= kLogLevelCount) {
                SendError(ErrorCode::BadPayload, typeByte, seq);
            } else {
                logLevel_ = static_cast<LogLevel>(payload[0]);
                Send(MessageType::Ack, seq, nullptr, 0);
            }
            return;

        default:
            break;
    }

    if (handler_ && handler_->HandleMessage(*this, type, seq, payload, len)) {
        return;
    }
    SendError(ErrorCode::UnknownType, typeByte, seq);
}

void Link::SendInfo(uint8_t seq) {
    uint8_t payload[kMaxPayload];
    size_t  pos = 0;
    PutU16(payload + pos, kProtocolVersion);
    pos += 2;
    payload[pos++] = static_cast<uint8_t>(info_.platform);
    payload[pos++] = static_cast<uint8_t>(info_.bootloader);
    PutU16(payload + pos, static_cast<uint16_t>(kMaxPayload));
    pos += 2;
    // Kept free for the panel's counts, the role knobs, the row limit and the
    // oldest app version
    constexpr size_t kPanelBytes = 4 + 1 + DeviceInfo::kMaxRoles + 1 + 2;
    pos = PutString(payload, pos, sizeof(payload) - kPanelBytes, info_.name);
    pos = PutString(payload, pos, sizeof(payload) - kPanelBytes, info_.version);
    payload[pos++] = info_.knobs;
    payload[pos++] = info_.encoders;
    payload[pos++] = info_.footswitches;
    payload[pos++] = info_.displayRows;
    size_t roles = info_.roleCount < DeviceInfo::kMaxRoles ? info_.roleCount : DeviceInfo::kMaxRoles;
    payload[pos++] = static_cast<uint8_t>(roles);
    for (size_t i = 0; i < roles; i++) payload[pos++] = info_.roleKnobs[i];
    payload[pos++] = info_.rowLimit;  // Protocol version 17
    PutU16(payload + pos, kOldestAppVersion);  // DaisyFX v1.0.0
    pos += 2;
    Send(MessageType::Info, seq, payload, pos);
}

void Link::Connect(uint32_t now) {
    connected_      = true;
    pendingSinceMs_ = now;
}

void Link::Disconnect() {
    connected_    = false;
    logLevel_     = LogLevel::Info;  // The next app starts from the default
    pendingStage_ = -1;
    txFifo_.Clear();
    // inflightStage_ is kept: the transport may still be reading it.
}

void Link::PumpTransmit(uint32_t now) {
    for (;;) {
        if (pendingStage_ >= 0) {
            if (transport_->Transmit(stage_[pendingStage_], stageLen_[pendingStage_])) {
                inflightStage_ = pendingStage_;
                pendingStage_  = -1;
            } else {
                if (now - pendingSinceMs_ > kTxStallMs) {
                    Disconnect();
                }
                return;
            }
        }

        if (txFifo_.Empty()) {
            return;
        }

        // A successful Transmit() means the previous transfer had finished,
        // so only the stage most recently handed over can still be in use.
        int stage        = inflightStage_ == 0 ? 1 : 0;
        stageLen_[stage] = txFifo_.Pop(stage_[stage], kStageSize);
        pendingStage_    = stage;
        pendingSinceMs_  = now;
    }
}

void Link::ServiceReset(uint32_t now) {
    if (!resetPending_) {
        return;
    }
    uint32_t elapsed = now - resetRequestedMs_;
    bool     drained = txFifo_.Empty() && pendingStage_ < 0;
    if ((drained && elapsed >= kResetMinDelayMs) || elapsed >= kResetMaxDelayMs) {
        resetPending_ = false;
        system_->EnterBootloader();
    }
}

} // namespace link
} // namespace perspective
