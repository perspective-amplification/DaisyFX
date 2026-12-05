// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "usbport.h"

#include "daisy_seed.h"
#include "hid/usb.h"
#include "usbd_def.h"

// Device handle for the built-in USB port, defined in libDaisy's usb.cpp.
extern "C" USBD_HandleTypeDef hUsbDeviceFS;

namespace perspective {
namespace link {

namespace {
daisy::UsbHandle g_usb;
Link*            g_link = nullptr;

// Called from the USB interrupt.
void OnUsbReceive(uint8_t* data, uint32_t* len) {
    if (g_link && data && len) {
        g_link->OnReceive(data, *len);
    }
}
} // namespace

void UsbPort::Init(Link* link) {
    g_link = link;
    g_usb.Init(daisy::UsbHandle::FS_INTERNAL);
    g_usb.SetReceiveCallback(OnUsbReceive, daisy::UsbHandle::FS_INTERNAL);
}

bool UsbPort::IsReady() const {
    // CDC_Transmit_FS dereferences the class data, which exists only once the
    // host has configured the device.
    return hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED && hUsbDeviceFS.pClassData != nullptr;
}

bool UsbPort::Transmit(const uint8_t* data, size_t len) {
    if (!IsReady()) {
        return false;
    }
    return g_usb.TransmitInternal(const_cast<uint8_t*>(data), len) == daisy::UsbHandle::Result::OK;
}

uint32_t UsbPort::NowMs() const {
    return daisy::System::GetNow();
}

void UsbPort::EnterBootloader() {
    daisy::System::ResetToBootloader(daisy::System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
}

BootloaderVersion UsbPort::GetBootloaderVersion() {
    using Version = daisy::System::BootInfo::Version;
    switch (daisy::System::GetBootloaderVersion()) {
        case Version::LT_v6_0: return BootloaderVersion::PreV6;
        case Version::v6_0:    return BootloaderVersion::V6_0;
        case Version::v6_1:    return BootloaderVersion::V6_1Up;
        case Version::NONE:
        default:               return BootloaderVersion::None;
    }
}

} // namespace link
} // namespace perspective
