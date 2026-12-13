// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_LINK_H
#define PERSPECTIVE_CORE_LINK_LINK_H

// The link layer: the only code that writes to the control port. It frames
// and unframes messages (docs/protocol.md), handles the core messages, and
// queues log output.
//
// Threading: OnReceive() may be called from an interrupt handler. Everything
// else is foreground only. Never call Send() or Log() from the audio callback.
// Nothing here blocks: when the port is busy, data waits in fixed buffers and
// is dropped (and counted, for logs) when they are full.

#include <cstddef>
#include <cstdint>

#include "bytefifo.h"
#include "protocol.h"

namespace perspective {
namespace link {

// Byte transport, such as USB CDC.
class Transport {
public:
    virtual ~Transport() = default;

    // True when the transport can carry data (for USB, the device is configured).
    virtual bool IsReady() const = 0;

    // Starts sending len bytes. Returns false if the previous transfer has not
    // finished. The data must stay unchanged until a later call returns true.
    virtual bool Transmit(const uint8_t* data, size_t len) = 0;
};

// Platform services the link needs.
class LinkSystem {
public:
    virtual ~LinkSystem() = default;

    virtual uint32_t NowMs() const = 0;

    // Restarts into the bootloader's update mode. Does not return on hardware.
    virtual void EnterBootloader() = 0;
};

struct DeviceInfo {
    Platform          platform   = Platform::Unknown;
    BootloaderVersion bootloader = BootloaderVersion::None;
    const char*       name       = "";
    const char*       version    = "";
    // The panel, numbered from 0 in the protocol (protocol version 13)
    uint8_t           knobs        = 0;
    uint8_t           encoders     = 0;
    uint8_t           footswitches = 0;
    uint8_t           displayRows  = 0;  // Parameter rows below the title
    // The knob for each macro role, from role 1 (protocol version 14);
    // 255 for a role with no knob. INFO sends at most kMaxRoles.
    static constexpr size_t kMaxRoles = 8;
    uint8_t           roleCount    = 0;
    uint8_t           roleKnobs[kMaxRoles] = {};
    // The most rows an effect's parameters may use; rows from displayRows
    // on are shown by scrolling (protocol version 17)
    uint8_t           rowLimit     = 0;
};

class Link;

// Receives messages the link does not handle itself. Later phases add the
// application's messages here.
class MessageHandler {
public:
    virtual ~MessageHandler() = default;

    // Returns false if the type is not handled; the link then replies
    // UNKNOWN_TYPE.
    virtual bool HandleMessage(Link& link, MessageType type, uint8_t seq,
                               const uint8_t* payload, size_t len) = 0;
};

class Link {
public:
    // Disconnected if a transmit cannot start for this long.
    static constexpr uint32_t kTxStallMs = 250;
    // Time allowed for the ACK to leave before restarting into the bootloader.
    static constexpr uint32_t kResetMinDelayMs = 50;
    static constexpr uint32_t kResetMaxDelayMs = 500;

    static constexpr size_t kRxRingSize   = 1024;
    static constexpr size_t kTxFifoSize   = 4096;
    static constexpr size_t kHoldFifoSize = 2048;
    static constexpr size_t kStageSize    = 512;
    // Space in the transmit queue that log messages may not use, so replies fit.
    static constexpr size_t kReplyReserve = 2 * kMaxEncodedFrame;

    using BeforeBootloaderCallback = void (*)(void* context);

    void Init(Transport* transport, LinkSystem* system, const DeviceInfo& info);

    // Called just before the link restarts into the bootloader, after the
    // ACK has been queued. Use it to mute audio.
    void SetBeforeBootloader(BeforeBootloaderCallback callback, void* context);
    void SetMessageHandler(MessageHandler* handler) { handler_ = handler; }

    // Interrupt-safe: stores received bytes for Service().
    void OnReceive(const uint8_t* data, size_t len) { rxRing_.Write(data, len); }

    // Foreground: decodes received frames, handles messages, sends queued data.
    void Service();

    // Queues a message. Returns false if it does not fit.
    bool Send(MessageType type, uint8_t seq, const uint8_t* payload, size_t len);
    bool SendError(ErrorCode code, uint8_t requestType, uint8_t seq);

    // Queues a log message if level is enabled. Text is truncated to fit.
    void Log(LogLevel level, const char* text, size_t len);

    bool     IsConnected() const { return connected_; }
    LogLevel GetLogLevel() const { return logLevel_; }
    uint32_t RxBytesDropped() const { return rxRing_.Dropped(); }

private:
    bool EncodeFrame(MessageType type, uint8_t seq, const uint8_t* payload, size_t len,
                     size_t& encodedLen);
    void ProcessReceived(uint32_t now);
    void HandleEncodedFrame(uint32_t now);
    void Dispatch(uint32_t now, MessageType type, uint8_t seq, const uint8_t* payload,
                  size_t len);
    void SendInfo(uint8_t seq);
    void Connect(uint32_t now);
    void Disconnect();
    void PumpTransmit(uint32_t now);
    void ServiceReset(uint32_t now);

    Transport*      transport_ = nullptr;
    LinkSystem*     system_    = nullptr;
    DeviceInfo      info_;
    MessageHandler* handler_   = nullptr;

    BeforeBootloaderCallback beforeBootloader_        = nullptr;
    void*                    beforeBootloaderContext_ = nullptr;

    // Receive
    SpscByteRing<kRxRingSize> rxRing_;
    uint8_t                   rxFrame_[kMaxEncodedFrame] = {};
    size_t                    rxLen_                     = 0;
    bool                      rxDiscarding_              = false;
    uint32_t                  rxDroppedSeen_             = 0;
    uint8_t                   decoded_[kMaxFrame]        = {};

    // Transmit. Encoded frames queue in txFifo_ while connected and logs wait
    // in holdFifo_ while not. Two staging buffers let one be filled while
    // the other is still being sent.
    uint8_t                 frameScratch_[kMaxFrame]          = {};
    uint8_t                 encodeScratch_[kMaxEncodedFrame]  = {};
    ByteFifo<kTxFifoSize>   txFifo_;
    ByteFifo<kHoldFifoSize> holdFifo_;
    uint8_t                 stage_[2][kStageSize] = {};
    size_t                  stageLen_[2]          = {};
    int                     pendingStage_         = -1;
    int                     inflightStage_        = -1;
    uint32_t                pendingSinceMs_       = 0;

    bool     connected_   = false;
    LogLevel logLevel_    = LogLevel::Info;
    uint16_t droppedLogs_ = 0;

    bool     resetPending_     = false;
    uint32_t resetRequestedMs_ = 0;
};

} // namespace link
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_LINK_H
