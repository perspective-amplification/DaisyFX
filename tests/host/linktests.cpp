// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the control link (core/link). Build and run on a PC, for example:
//   g++ -std=c++20 -I. tests/host/linktests.cpp core/link/cobs.cpp core/link/crc16.cpp core/link/link.cpp core/link/log.cpp -o linktests && ./linktests
//   cl /std:c++20 /EHsc /I. tests\host\linktests.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:linktests.exe && linktests.exe

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/link/cobs.h"
#include "core/link/crc16.h"
#include "core/link/link.h"
#include "core/link/log.h"

using namespace perspective;
using namespace perspective::link;

namespace {

int g_failures = 0;
int g_checks   = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(cond)) {                                                       \
            g_failures++;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

using Bytes = std::vector<uint8_t>;

struct Frame {
    uint8_t type = 0;
    uint8_t seq  = 0;
    Bytes   payload;
};

Bytes Encode(uint8_t type, uint8_t seq, const Bytes& payload) {
    Bytes frame = {type, seq};
    frame.insert(frame.end(), payload.begin(), payload.end());
    uint16_t crc = Crc16(frame.data(), frame.size());
    frame.push_back(static_cast<uint8_t>(crc & 0xFF));
    frame.push_back(static_cast<uint8_t>(crc >> 8));
    Bytes out(CobsMaxEncodedSize(frame.size()));
    out.resize(CobsEncode(frame.data(), frame.size(), out.data()));
    out.push_back(0);
    return out;
}

// Fake transport: a transfer stays in flight until the "host" reads it.
class FakePort : public Transport, public LinkSystem {
public:
    bool     ready       = true;
    bool     busy        = false;
    bool     autoRead    = true;
    bool     hostReading = true;
    uint32_t now         = 0;
    int      bootloaderCalls = 0;
    Bytes    received;   // bytes the host has read

    // Like USB, the transfer reads the caller's buffer when it completes, so
    // a buffer reused too early shows up as corrupt frames.
    const uint8_t* inflight    = nullptr;
    size_t         inflightLen = 0;

    bool IsReady() const override { return ready; }
    bool Transmit(const uint8_t* data, size_t len) override {
        if (busy) {
            if (!hostReading) {
                return false;
            }
            Complete();
        }
        inflight    = data;
        inflightLen = len;
        busy        = true;
        if (autoRead && hostReading) {
            Complete();
        }
        return true;
    }
    void Complete() {
        if (inflight) {
            received.insert(received.end(), inflight, inflight + inflightLen);
        }
        inflight    = nullptr;
        inflightLen = 0;
        busy        = false;
    }
    uint32_t NowMs() const override { return now; }
    void     EnterBootloader() override { bootloaderCalls++; }

    // Decodes and removes everything the host has read.
    std::vector<Frame> TakeFrames() {
        std::vector<Frame> frames;
        Bytes              chunk;
        for (uint8_t b : received) {
            if (b != 0) {
                chunk.push_back(b);
                continue;
            }
            Bytes  decoded(kMaxFrame);
            size_t n = CobsDecode(chunk.data(), chunk.size(), decoded.data(), decoded.size());
            chunk.clear();
            if (n == kCobsError || n < 4) {
                frames.push_back(Frame{0xEE, 0xEE, {}});
                continue;
            }
            uint16_t crc = static_cast<uint16_t>(decoded[n - 2] | (decoded[n - 1] << 8));
            if (crc != Crc16(decoded.data(), n - 2)) {
                frames.push_back(Frame{0xEE, 0xEE, {}});
                continue;
            }
            frames.push_back(Frame{decoded[0], decoded[1], Bytes(decoded.begin() + 2, decoded.begin() + (n - 2))});
        }
        received = chunk;
        return frames;
    }
};

struct Fixture {
    FakePort port;
    Link     link;
    int      beforeCalls = 0;

    explicit Fixture(BootloaderVersion bootloader = BootloaderVersion::V6_1Up) {
        DeviceInfo info;
        info.platform   = Platform::Amp;
        info.bootloader = bootloader;
        info.name       = "DaisyFX";
        info.version    = "0.1.0+test";
        info.knobs        = 6;
        info.encoders     = 2;
        info.footswitches = 4;
        info.displayRows  = 8;
        info.roleCount    = 5;
        for (uint8_t i = 0; i < 5; i++) info.roleKnobs[i] = i;
        info.rowLimit     = 32;
        link.Init(&port, &port, info);
        link.SetBeforeBootloader([](void* ctx) { (*static_cast<int*>(ctx))++; }, &beforeCalls);
    }

    void Receive(const Bytes& bytes) { link.OnReceive(bytes.data(), bytes.size()); }
    void Request(MessageType type, uint8_t seq, const Bytes& payload = {}) {
        Receive(Encode(static_cast<uint8_t>(type), seq, payload));
    }
    void Pump(int times = 4) {
        for (int i = 0; i < times; i++) {
            link.Service();
        }
    }
    void Hello(uint8_t seq = 1) {
        Request(MessageType::Hello, seq, {kProtocolVersion & 0xFF, kProtocolVersion >> 8});
    }
};

std::string Text(const Bytes& b, size_t from) {
    return std::string(b.begin() + static_cast<long>(from), b.end());
}

void TestCrc() {
    const char* check = "123456789";
    CHECK(Crc16(reinterpret_cast<const uint8_t*>(check), 9) == 0x29B1);
}

void TestCobsVectors() {
    struct Vector {
        Bytes in;
        Bytes out;
    };
    std::vector<Vector> vectors = {
        {{}, {0x01}},
        {{0x00}, {0x01, 0x01}},
        {{0x00, 0x00}, {0x01, 0x01, 0x01}},
        {{0x11, 0x22, 0x00, 0x33}, {0x03, 0x11, 0x22, 0x02, 0x33}},
        {{0x11, 0x22, 0x33, 0x44}, {0x05, 0x11, 0x22, 0x33, 0x44}},
        {{0x11, 0x00, 0x00, 0x00}, {0x02, 0x11, 0x01, 0x01, 0x01}},
    };
    for (const auto& v : vectors) {
        Bytes out(CobsMaxEncodedSize(v.in.size()));
        out.resize(CobsEncode(v.in.data(), v.in.size(), out.data()));
        CHECK(out == v.out);
        Bytes back(v.in.size() + 1);
        size_t n = CobsDecode(out.data(), out.size(), back.data(), back.size());
        CHECK(n == v.in.size());
        back.resize(n == kCobsError ? 0 : n);
        CHECK(back == v.in);
    }
}

void TestCobsRoundTrip() {
    uint32_t seed = 12345;
    for (size_t len : {1u, 2u, 253u, 254u, 255u, 256u, 508u, 512u, 1000u}) {
        for (int pattern = 0; pattern < 3; pattern++) {
            Bytes in(len);
            for (auto& b : in) {
                seed = seed * 1103515245u + 12345u;
                b    = pattern == 0 ? 0 : pattern == 1 ? static_cast<uint8_t>(1 + (seed >> 16) % 255)
                                                       : static_cast<uint8_t>(seed >> 16);
            }
            Bytes enc(CobsMaxEncodedSize(len));
            size_t encLen = CobsEncode(in.data(), len, enc.data());
            CHECK(encLen <= enc.size());
            enc.resize(encLen);
            CHECK(std::find(enc.begin(), enc.end(), 0) == enc.end());
            Bytes  dec(len);
            size_t n = CobsDecode(enc.data(), enc.size(), dec.data(), dec.size());
            CHECK(n == len);
            CHECK(dec == in);
            // Too little room is an error, not an overrun.
            if (len > 0) {
                CHECK(CobsDecode(enc.data(), enc.size(), dec.data(), len - 1) == kCobsError);
            }
        }
    }
}

void TestCobsMalformed() {
    uint8_t out[16];
    Bytes   zero  = {0x02, 0x00};
    Bytes   trunc = {0x05, 0x11, 0x22};
    Bytes   code0 = {0x00};
    CHECK(CobsDecode(zero.data(), zero.size(), out, sizeof(out)) == kCobsError);
    CHECK(CobsDecode(trunc.data(), trunc.size(), out, sizeof(out)) == kCobsError);
    CHECK(CobsDecode(code0.data(), code0.size(), out, sizeof(out)) == kCobsError);
}

void TestSilentUntilConnected() {
    Fixture f;
    f.link.Log(LogLevel::Info, "boot", 4);
    f.Pump();
    CHECK(f.port.received.empty());
    CHECK(!f.link.IsConnected());
}

void TestHelloInfoThenHeldLogs() {
    Fixture f;
    f.link.Log(LogLevel::Info, "first", 5);
    f.port.now = 7;
    f.link.Log(LogLevel::Warn, "second", 6);
    f.link.Log(LogLevel::Debug, "filtered", 8);
    f.Hello(9);
    f.Pump();
    CHECK(f.link.IsConnected());
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 3);
    if (frames.size() != 3) {
        return;
    }
    const Frame& info = frames[0];
    CHECK(info.type == static_cast<uint8_t>(MessageType::Info));
    CHECK(info.seq == 9);
    const Bytes& p = info.payload;
    CHECK(p.size() >= 6);
    CHECK((p[0] | (p[1] << 8)) == kProtocolVersion);
    CHECK(p[2] == static_cast<uint8_t>(Platform::Amp));
    CHECK(p[3] == static_cast<uint8_t>(BootloaderVersion::V6_1Up));
    CHECK((p[4] | (p[5] << 8)) == static_cast<int>(kMaxPayload));
    CHECK(p[6] == 7);
    CHECK(std::string(p.begin() + 7, p.begin() + 14) == "DaisyFX");
    CHECK(p[14] == 10);
    CHECK(p.size() == 38);
    CHECK(std::string(p.begin() + 15, p.begin() + 25) == "0.1.0+test");
    // The panel, from protocol version 13: knobs, encoders, footswitches,
    // display rows
    CHECK(p[25] == 6 && p[26] == 2 && p[27] == 4 && p[28] == 8);
    // Version 14: the role count, then the knob for each macro role
    CHECK(p.size() >= 35 && p[29] == 5);
    if (p.size() >= 35) CHECK(p[30] == 0 && p[31] == 1 && p[32] == 2 && p[33] == 3 && p[34] == 4);
    // Version 17: the row limit
    CHECK(p.size() >= 36 && p[35] == 32);
    // DaisyFX v1.0.0: the oldest app version, last; from version 19 the
    // firmware's own (no backwards compatibility)
    CHECK(kProtocolVersion == 23 && kOldestAppVersion == 23);
    CHECK(p.size() == 38 && (p[36] | (p[37] << 8)) == kOldestAppVersion);
    // Decoded by length, as an app before the field reads it: each field is
    // found from the strings and the role count, and every earlier field is
    // where it was, whatever follows
    if (p.size() == 38) {
        size_t after = 7 + p[6];
        after += 1 + p[after];
        CHECK(after == 25);
        size_t count = p[after + 4];
        CHECK(after + 5 + count == 35 && p[after + 5 + count] == 32);
        Bytes v17(p.begin(), p.begin() + 36);  // INFO as DaisyFX v0.10.0 sent it
        // The field is read only when present: absent means 17
        size_t at        = after + 6 + count;
        uint16_t oldest17 = at + 2 <= v17.size() ? (v17[at] | (v17[at + 1] << 8)) : 17;
        uint16_t oldest   = at + 2 <= p.size() ? (p[at] | (p[at + 1] << 8)) : 17;
        CHECK(oldest17 == 17 && oldest == kOldestAppVersion);
    }

    CHECK(frames[1].type == static_cast<uint8_t>(MessageType::Log));
    CHECK(frames[1].seq == 0);
    CHECK(frames[1].payload[0] == static_cast<uint8_t>(LogLevel::Info));
    CHECK(Text(frames[1].payload, 7) == "first");
    CHECK(frames[2].payload[0] == static_cast<uint8_t>(LogLevel::Warn));
    CHECK(frames[2].payload[1] == 7);
    CHECK(Text(frames[2].payload, 7) == "second");
}

void TestPing() {
    Fixture f;
    f.Hello();
    f.Pump();
    f.port.TakeFrames();
    Bytes payload = {0, 1, 2, 0, 0, 255};
    f.Request(MessageType::Ping, 42, payload);
    f.Pump();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 1);
    if (!frames.empty()) {
        CHECK(frames[0].type == static_cast<uint8_t>(MessageType::Pong));
        CHECK(frames[0].seq == 42);
        CHECK(frames[0].payload == payload);
    }
}

void TestErrors() {
    Fixture f;
    // A corrupt frame before connecting is ignored silently.
    Bytes bad = Encode(static_cast<uint8_t>(MessageType::Ping), 1, {1, 2, 3});
    bad[2] ^= 0x40;
    f.Receive(bad);
    f.Pump();
    CHECK(!f.link.IsConnected());
    CHECK(f.port.received.empty());

    f.Hello();
    f.Pump();
    f.port.TakeFrames();

    f.Receive(bad);
    f.Request(static_cast<MessageType>(0x50), 3);
    f.Request(MessageType::Hello, 4);                 // too short
    f.Request(MessageType::SetLogLevel, 5, {9});      // bad level
    f.Request(MessageType::EnterBootloader, 6, {1});  // unexpected payload
    f.Request(MessageType::Info, 7);                  // pedal-to-app type
    f.Pump();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 6);
    if (frames.size() != 6) {
        return;
    }
    struct Expect {
        uint8_t   seq;
        ErrorCode code;
        uint8_t   type;
    };
    Expect expected[] = {
        {0, ErrorCode::BadFrame, 0},
        {3, ErrorCode::UnknownType, 0x50},
        {4, ErrorCode::BadPayload, 0x01},
        {5, ErrorCode::BadPayload, 0x04},
        {6, ErrorCode::BadPayload, 0x03},
        {7, ErrorCode::UnknownType, 0x81},
    };
    for (int i = 0; i < 6; i++) {
        CHECK(frames[i].type == static_cast<uint8_t>(MessageType::Error));
        CHECK(frames[i].seq == expected[i].seq);
        CHECK(frames[i].payload.size() == 2);
        CHECK(frames[i].payload[0] == static_cast<uint8_t>(expected[i].code));
        CHECK(frames[i].payload[1] == expected[i].type);
    }
}

// Protocol version 17: the preset messages are retired. AppLink no longer
// handles them, so they reach the link's default, UNKNOWN_TYPE, as a type
// nothing handles does here
void TestRetiredTypes() {
    Fixture f;
    f.Hello();
    f.Pump();
    f.port.TakeFrames();
    const uint8_t retired[] = {0x23, 0x30, 0x31, 0x32, 0xA0};
    uint8_t seq = 10;
    for (uint8_t type : retired) f.Request(static_cast<MessageType>(type), seq++, {0});
    f.Pump();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 5);
    for (size_t i = 0; i < frames.size() && i < 5; i++) {
        CHECK(frames[i].type == static_cast<uint8_t>(MessageType::Error));
        CHECK(frames[i].payload.size() == 2 && frames[i].payload[0] == static_cast<uint8_t>(ErrorCode::UnknownType));
        CHECK(frames[i].payload[1] == retired[i]);
    }
}

void TestTooLong() {
    Fixture f;
    f.Hello();
    f.Pump();
    f.port.TakeFrames();
    Bytes huge(kMaxEncodedFrame + 10, 0x01);
    huge.push_back(0);
    f.Receive(huge);
    f.Request(MessageType::Ping, 8, {5});
    f.Pump();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 2);
    if (frames.size() == 2) {
        CHECK(frames[0].type == static_cast<uint8_t>(MessageType::Error));
        CHECK(frames[0].payload[0] == static_cast<uint8_t>(ErrorCode::TooLong));
        CHECK(frames[1].type == static_cast<uint8_t>(MessageType::Pong));
    }
}

void TestLogLevel() {
    Fixture f;
    f.Hello();
    f.Pump();
    f.port.TakeFrames();
    f.Request(MessageType::SetLogLevel, 2, {static_cast<uint8_t>(LogLevel::Debug)});
    f.Pump();
    f.link.Log(LogLevel::Debug, "dbg", 3);
    f.Pump();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 2);
    if (frames.size() == 2) {
        CHECK(frames[0].type == static_cast<uint8_t>(MessageType::Ack));
        CHECK(frames[0].seq == 2);
        CHECK(Text(frames[1].payload, 7) == "dbg");
    }
    CHECK(f.link.GetLogLevel() == LogLevel::Debug);
}

void TestLogFormatting() {
    Fixture f;
    logging::SetLink(&f.link);
    logging::Info("value %d of %s", 3, "four");
    logging::Debug("hidden");
    std::string longText(300, 'x');
    logging::Warn("%s", longText.c_str());
    logging::SetLink(nullptr);
    logging::Error("discarded");
    f.Hello();
    f.Pump();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 3);
    if (frames.size() == 3) {
        CHECK(Text(frames[1].payload, 7) == "value 3 of four");
        CHECK(frames[2].payload.size() == 7 + 160);
    }
}

void TestBootloader() {
    {
        Fixture f(BootloaderVersion::None);
        f.Hello();
        f.Request(MessageType::EnterBootloader, 5);
        f.Pump();
        auto frames = f.port.TakeFrames();
        CHECK(frames.size() == 2);
        if (frames.size() == 2) {
            CHECK(frames[1].type == static_cast<uint8_t>(MessageType::Error));
            CHECK(frames[1].payload[0] == static_cast<uint8_t>(ErrorCode::NotSupported));
        }
        f.port.now = 1000;
        f.Pump();
        CHECK(f.port.bootloaderCalls == 0);
        CHECK(f.beforeCalls == 0);
    }
    {
        Fixture f;
        f.Hello();
        f.Pump();
        f.port.TakeFrames();
        f.port.now = 100;
        f.Request(MessageType::EnterBootloader, 6);
        f.Pump();
        auto frames = f.port.TakeFrames();
        CHECK(frames.size() == 1);
        if (!frames.empty()) {
            CHECK(frames[0].type == static_cast<uint8_t>(MessageType::Ack));
            CHECK(frames[0].seq == 6);
        }
        CHECK(f.beforeCalls == 1);
        CHECK(f.port.bootloaderCalls == 0);
        f.port.now = 149;
        f.Pump();
        CHECK(f.port.bootloaderCalls == 0);
        f.port.now = 150;
        f.Pump(1);
        CHECK(f.port.bootloaderCalls == 1);
    }
    {
        // A port that stops reading still restarts, after the maximum delay.
        Fixture f;
        f.Hello();
        f.Pump();
        f.port.hostReading = false;
        f.port.busy        = true;
        f.Request(MessageType::EnterBootloader, 6);
        f.Pump();
        f.port.now = 40;
        f.Pump();
        CHECK(f.port.bootloaderCalls == 0);
        f.port.now = 500;
        f.Pump(1);
        CHECK(f.port.bootloaderCalls == 1);
    }
}

void TestStallAndReconnect() {
    Fixture f;
    f.Hello();
    f.Pump();
    f.port.TakeFrames();

    // The host stops reading: the transfer in flight never completes.
    f.port.hostReading = false;
    f.port.autoRead    = false;
    f.link.Log(LogLevel::Info, "a", 1);
    f.Pump();
    f.link.Log(LogLevel::Info, "b", 1);
    f.Pump();
    CHECK(f.link.IsConnected());
    f.port.now = 251;
    f.Pump();
    CHECK(!f.link.IsConnected());

    // Logs are held again while disconnected.
    f.link.Log(LogLevel::Info, "held", 4);
    f.Pump();

    // The host reopens the port: the stale transfer completes, then HELLO.
    f.port.hostReading = true;
    f.port.autoRead    = true;
    f.port.Complete();
    f.port.TakeFrames();
    f.port.now = 300;
    f.Hello(11);
    f.Pump();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 2);
    if (frames.size() == 2) {
        CHECK(frames[0].type == static_cast<uint8_t>(MessageType::Info));
        CHECK(Text(frames[1].payload, 7) == "held");
    }
}

void TestUnplug() {
    Fixture f;
    f.Hello();
    f.Pump();
    f.Request(MessageType::SetLogLevel, 2, {static_cast<uint8_t>(LogLevel::Debug)});
    f.Pump();
    CHECK(f.link.GetLogLevel() == LogLevel::Debug);
    f.port.ready = false;
    f.Pump();
    CHECK(!f.link.IsConnected());
    // The next app starts from the default level
    CHECK(f.link.GetLogLevel() == LogLevel::Info);
}

void TestBackPressureSplitsAcrossStages() {
    Fixture f;
    f.Hello();
    f.Pump();
    f.port.TakeFrames();
    f.port.autoRead = false;   // transfers complete only when the next starts
    for (int i = 0; i < 20; i++) {
        char text[32];
        int  n = std::snprintf(text, sizeof(text), "message %d", i);
        f.link.Log(LogLevel::Info, text, static_cast<size_t>(n));
    }
    for (int i = 0; i < 20; i++) {
        f.Pump(1);
    }
    f.port.Complete();
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() == 20);
    for (size_t i = 0; i < frames.size(); i++) {
        char text[32];
        std::snprintf(text, sizeof(text), "message %d", static_cast<int>(i));
        CHECK(Text(frames[i].payload, 7) == text);
    }
}

// Error codes are the protocol's numbers (docs/protocol.md)
void TestErrorCodes() {
    CHECK(static_cast<uint8_t>(ErrorCode::StorageFailed) == 7);
    CHECK(static_cast<uint8_t>(ErrorCode::Changed) == 8);  // Protocol version 15, PUT_CONFIGURATION from 16
    CHECK(kProtocolVersion == 23);  // Protocol version 23: the cab impulse responses
    CHECK(static_cast<uint8_t>(MessageType::GetCabIrs) == 0x1B);
    CHECK(static_cast<uint8_t>(MessageType::PutCabIr) == 0x37);
    CHECK(static_cast<uint8_t>(MessageType::DeleteCabIr) == 0x38);
    CHECK(static_cast<uint8_t>(MessageType::CabIrs) == 0x9D);
    CHECK(static_cast<uint8_t>(MessageType::RestoreDefaults) == 0x36);
}

void TestDroppedCount() {
    Fixture f;
    std::string text(150, 'y');
    int         queued = 0;
    for (int i = 0; i < 40; i++) {
        f.link.Log(LogLevel::Info, text.data(), text.size());
        queued++;
    }
    f.Hello();
    f.Pump();
    f.link.Log(LogLevel::Info, "after", 5);
    f.Pump(8);
    auto frames = f.port.TakeFrames();
    CHECK(frames.size() > 2);
    CHECK(frames.size() < static_cast<size_t>(queued) + 1);
    if (frames.size() > 2) {
        const Frame& last = frames.back();
        CHECK(Text(last.payload, 7) == "after");
        int dropped = last.payload[5] | (last.payload[6] << 8);
        CHECK(dropped == queued - static_cast<int>(frames.size() - 2));
    }
}

void PrintVectors() {
    // Reference frames for checking other implementations (the test page).
    std::printf("Reference frames:\n");
    auto show = [](const char* name, const Bytes& b) {
        std::printf("  %-28s", name);
        for (uint8_t x : b) {
            std::printf(" %02x", x);
        }
        std::printf("\n");
    };
    show("HELLO seq 1 v1", Encode(0x01, 1, {0x01, 0x00}));
    show("PING seq 2 [00 01 00]", Encode(0x02, 2, {0x00, 0x01, 0x00}));
    show("ENTER_BOOTLOADER seq 3", Encode(0x03, 3, {}));
}

} // namespace

int main() {
    TestErrorCodes();
    TestCrc();
    TestCobsVectors();
    TestCobsRoundTrip();
    TestCobsMalformed();
    TestSilentUntilConnected();
    TestHelloInfoThenHeldLogs();
    TestPing();
    TestErrors();
    TestRetiredTypes();
    TestTooLong();
    TestLogLevel();
    TestLogFormatting();
    TestBootloader();
    TestStallAndReconnect();
    TestUnplug();
    TestBackPressureSplitsAcrossStages();
    TestDroppedCount();
    PrintVectors();

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
