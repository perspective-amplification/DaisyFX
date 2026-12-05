// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_USBPORT_H
#define PERSPECTIVE_CORE_LINK_USBPORT_H

// Daisy Seed implementation of the link's transport and system services:
// USB CDC on the Seed's built-in micro-USB socket, the system clock and the
// Daisy bootloader.

#include "link.h"

namespace perspective {
namespace link {

class UsbPort : public Transport, public LinkSystem {
public:
    // Starts USB and routes received data to link. Only one UsbPort may be
    // initialised, because the USB receive callback is global.
    void Init(Link* link);

    bool     IsReady() const override;
    bool     Transmit(const uint8_t* data, size_t len) override;
    uint32_t NowMs() const override;
    void     EnterBootloader() override;

    static BootloaderVersion GetBootloaderVersion();
};

} // namespace link
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_USBPORT_H
