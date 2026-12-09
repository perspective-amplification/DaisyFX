// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Firmware update over WebUSB DFU for DaisyFX (docs/firmware-update.md).
// Uses the vendored webdfu (vendor/webdfu), which must be loaded first.
//
// Safety rules, enforced here rather than left to the caller:
// - Only ever write the application region in external QSPI flash, starting
//   at APP_ADDRESS. Never internal flash, where the Daisy bootloader lives:
//   the pedal has no accessible BOOT button to recover a broken bootloader.
// - Never erase the storage area holding presets and settings: the last
//   sector erased must end at or before STORAGE_BASE.
// - Only flash files carrying a DaisyFX identity record for the expected
//   platform.

"use strict";

const daisyUpdate = (() => {
  const APP_ADDRESS = 0x90040000;
  const STORAGE_BASE = 0x90780000;          // Top 512 KB of QSPI: presets and settings
  const MAX_APP_SIZE = 480 * 1024;          // BOOT_SRAM programs run from 480 KB of SRAM
  const USB_FILTER = { vendorId: 0x0483, productId: 0xdf11 };
  const IDENTITY_MAGIC = "PAFWID01";
  const IDENTITY_SIZE = 96;
  const PLATFORM_NAMES = { 1: "stereo", 2: "amp" };

  // ---- Identity record -------------------------------------------------

  function findAll(bytes, pattern) {
    const hits = [];
    outer: for (let i = 0; i + pattern.length <= bytes.length; i++) {
      for (let j = 0; j < pattern.length; j++) {
        if (bytes[i + j] !== pattern[j]) continue outer;
      }
      hits.push(i);
    }
    return hits;
  }

  function cString(bytes) {
    const end = bytes.indexOf(0);
    return new TextDecoder().decode(end < 0 ? bytes : bytes.subarray(0, end));
  }

  // Returns {platform, platformName, name, version, offset}. Throws if the
  // file has no identity record, or more than one.
  function parseIdentity(bytes) {
    const magic = new TextEncoder().encode(IDENTITY_MAGIC);
    const hits = findAll(bytes, magic);
    if (hits.length === 0) throw new Error("Not a DaisyFX firmware file (no identity record).");
    if (hits.length > 1) throw new Error("File has more than one identity record.");
    const at = hits[0];
    if (at + IDENTITY_SIZE > bytes.length) throw new Error("Identity record is truncated.");
    const rec = bytes.subarray(at, at + IDENTITY_SIZE);
    return {
      platform: rec[8],
      platformName: PLATFORM_NAMES[rec[8]] ?? `unknown (${rec[8]})`,
      name: cString(rec.subarray(12, 32)),
      version: cString(rec.subarray(32, 96)),
      offset: at,
    };
  }

  // Checks a file against the connected pedal's INFO (or null when not
  // connected). Returns {errors: [], warnings: []}; flash only without errors.
  function checkFile(bytes, identity, info) {
    const errors = [], warnings = [];
    if (bytes.length === 0) errors.push("The file is empty.");
    if (bytes.length > MAX_APP_SIZE) {
      errors.push(`The file is ${bytes.length} bytes; the limit is ${MAX_APP_SIZE}.`);
    }
    if (!PLATFORM_NAMES[identity.platform]) errors.push("The file is for an unknown platform.");
    if (info) {
      if (identity.name !== info.name) {
        errors.push(`The file is ${identity.name} firmware; the pedal runs ${info.name}.`);
      }
      if (identity.platform !== info.platform) {
        errors.push(`The file is for the ${identity.platformName} platform; the pedal is ${PLATFORM_NAMES[info.platform] ?? "unknown"}.`);
      }
      if (identity.version === info.version) {
        warnings.push("The pedal already runs this version.");
      }
      if (info.bootloader === 0) errors.push("The pedal reports no Daisy bootloader.");
    } else {
      warnings.push("The pedal is not connected, so its platform cannot be checked. Make sure the file matches the pedal.");
    }
    return { errors, warnings };
  }

  async function sha256Hex(bytes) {
    const digest = await crypto.subtle.digest("SHA-256", bytes);
    return Array.from(new Uint8Array(digest), b => b.toString(16).padStart(2, "0")).join("");
  }

  // ---- Release index ------------------------------------------------------

  // Fetches the newest release for a platform from a release index
  // (index.json, written by tools/release/make_release.py) and checks its
  // size and hash. Returns {bytes, release, file}.
  async function fetchLatest(indexUrl, platformName) {
    const response = await fetch(indexUrl, { cache: "no-cache" });
    if (!response.ok) throw new Error(`Release index: HTTP ${response.status}`);
    const index = await response.json();
    if (index.schema !== 1) throw new Error(`Release index schema ${index.schema} is not supported.`);
    const release = index.releases?.[0];
    if (!release) throw new Error("No releases published yet.");
    const file = release.files.find(f => f.platform === platformName);
    if (!file) throw new Error(`Release ${release.version} has no ${platformName} file.`);
    const fileUrl = new URL(file.url, new URL(indexUrl, location.href));
    const bin = await fetch(fileUrl, { cache: "no-cache" });
    if (!bin.ok) throw new Error(`Firmware download: HTTP ${bin.status}`);
    const bytes = new Uint8Array(await bin.arrayBuffer());
    if (bytes.length !== file.size) throw new Error("Downloaded file has the wrong size.");
    if ((await sha256Hex(bytes)) !== file.sha256) throw new Error("Downloaded file failed its SHA-256 check.");
    return { bytes, release, file };
  }

  // ---- DFU device ---------------------------------------------------------

  function isDfuDevice(device) {
    return device.vendorId === USB_FILTER.vendorId && device.productId === USB_FILTER.productId;
  }

  // A previously allowed device that is present now, or null.
  async function findAllowedDevice() {
    if (!("usb" in navigator)) return null;
    const devices = await navigator.usb.getDevices();
    return devices.find(isDfuDevice) ?? null;
  }

  // Asks the user to choose the device (needs a user gesture).
  function requestDevice() {
    return navigator.usb.requestDevice({ filters: [USB_FILTER] });
  }

  // Resolves with an allowed device as soon as one appears. Polls as well as
  // listening for "connect", so it also catches a device already present.
  function waitForAllowedDevice(signal) {
    return new Promise((resolve, reject) => {
      let timer = null;
      const finish = (device, error) => {
        clearInterval(timer);
        navigator.usb.removeEventListener("connect", onConnect);
        signal?.removeEventListener("abort", onAbort);
        error ? reject(error) : resolve(device);
      };
      const onConnect = e => { if (isDfuDevice(e.device)) finish(e.device); };
      const onAbort = () => finish(null, new Error("Cancelled."));
      navigator.usb.addEventListener("connect", onConnect);
      signal?.addEventListener("abort", onAbort);
      timer = setInterval(async () => {
        const d = await findAllowedDevice();
        if (d) finish(d);
      }, 100);
    });
  }

  // Finds the DfuSe interface whose memory map covers the application region.
  async function selectInterface(usbDevice) {
    let interfaces = dfu.findDeviceDfuInterfaces(usbDevice);
    if (interfaces.length === 0) throw new Error("The device has no DFU interface.");

    // Some platforms do not report interface names; read them directly.
    if (interfaces.some(i => i.name === null)) {
      const probe = new dfu.Device(usbDevice, interfaces[0]);
      await probe.device_.open();
      const names = await probe.readInterfaceNames();
      for (const intf of interfaces) {
        const conf = intf.configuration.configurationValue;
        intf.name = names[conf]?.[intf.interface.interfaceNumber]?.[intf.alternate.alternateSetting] ?? null;
      }
    }

    for (const intf of interfaces) {
      if (!intf.name) continue;
      let map;
      try { map = dfuse.parseMemoryDescriptor(intf.name); } catch { continue; }
      if (map.segments.some(s => s.start <= APP_ADDRESS && APP_ADDRESS < s.end)) {
        return { settings: intf, map };
      }
    }
    const names = interfaces.map(i => i.name ?? "(unnamed)").join("; ");
    throw new Error(`No DFU interface covers 0x${APP_ADDRESS.toString(16)}. Interfaces: ${names}`);
  }

  async function readTransferSize(device, settings) {
    try {
      const raw = await device.readConfigurationDescriptor(0);
      const config = dfu.parseConfigurationDescriptor(raw);
      for (const desc of config.descriptors) {
        if (desc.bDescriptorType === 0x21 && desc.wTransferSize) return desc.wTransferSize;
      }
    } catch { /* fall through to default */ }
    return 1024;
  }

  // Checks that writing len bytes at APP_ADDRESS stays inside writable,
  // erasable segments and leaves the storage area alone.
  function checkRange(device, len) {
    let addr = APP_ADDRESS;
    const end = APP_ADDRESS + len;
    while (addr < end) {
      const seg = device.getSegment(addr);
      if (!seg) throw new Error(`0x${addr.toString(16)} is outside the device memory map.`);
      if (!seg.writable || !seg.erasable) throw new Error(`0x${addr.toString(16)} is not writable.`);
      addr = seg.end;
    }
    const lastSectorEnd = device.getSectorEnd(end - 1);
    if (lastSectorEnd > STORAGE_BASE) {
      throw new Error("The update would erase the preset storage; refusing.");
    }
  }

  // Writes bytes to the application region and restarts the pedal.
  // log(level, text) and progress(done, total) report what happens.
  async function flash(usbDevice, bytes, log, progress) {
    const { settings, map } = await selectInterface(usbDevice);
    log("info", `DFU interface: ${map.name}`);

    const device = new dfuse.Device(usbDevice, settings);
    device.startAddress = APP_ADDRESS;
    device.logDebug = () => {};
    device.logInfo = text => log("info", text);
    device.logWarning = text => log("warn", text);
    device.logError = text => log("error", text);
    device.logProgress = (done, total) => progress(done, total);

    if (bytes.length === 0 || bytes.length > MAX_APP_SIZE) throw new Error("Bad firmware size.");
    checkRange(device, bytes.length);

    await device.open();
    try {
      const transferSize = await readTransferSize(device, settings);
      let status = await device.getStatus();
      if (status.state === dfu.dfuERROR) {
        await device.clearStatus();
        status = await device.getStatus();
      }
      if (status.state !== dfu.dfuIDLE) await device.abortToIdle();

      // Copy so the caller's buffer is not affected by slicing.
      const data = bytes.slice().buffer;
      await device.do_download(transferSize, data, true);
      log("info", "Update written. The pedal restarts with the new firmware.");
    } catch (error) {
      throw error instanceof Error ? error : new Error(String(error));
    } finally {
      await device.close();
    }
  }

  return {
    APP_ADDRESS, STORAGE_BASE, MAX_APP_SIZE, PLATFORM_NAMES,
    parseIdentity, checkFile, sha256Hex, fetchLatest,
    findAllowedDevice, requestDevice, waitForAllowedDevice, flash,
  };
})();
