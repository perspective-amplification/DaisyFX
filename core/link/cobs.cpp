// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "cobs.h"

namespace perspective {
namespace link {

size_t CobsEncode(const uint8_t* in, size_t len, uint8_t* out) {
    size_t  write     = 1;
    size_t  codeIndex = 0;
    uint8_t code      = 1;

    for (size_t read = 0; read < len; read++) {
        if (in[read] == 0) {
            out[codeIndex] = code;
            code           = 1;
            codeIndex      = write++;
        } else {
            out[write++] = in[read];
            code++;
            if (code == 0xFF) {
                out[codeIndex] = code;
                code           = 1;
                codeIndex      = write++;
            }
        }
    }
    out[codeIndex] = code;
    return write;
}

size_t CobsDecode(const uint8_t* in, size_t len, uint8_t* out, size_t outCapacity) {
    size_t read  = 0;
    size_t write = 0;

    while (read < len) {
        uint8_t code = in[read++];
        if (code == 0) {
            return kCobsError;
        }
        for (uint8_t i = 1; i < code; i++) {
            if (read >= len || write >= outCapacity) {
                return kCobsError;
            }
            uint8_t byte = in[read++];
            if (byte == 0) {
                return kCobsError;
            }
            out[write++] = byte;
        }
        // A block shorter than 254 data bytes stands for a zero, except at
        // the very end of the data.
        if (code != 0xFF && read < len) {
            if (write >= outCapacity) {
                return kCobsError;
            }
            out[write++] = 0;
        }
    }
    return write;
}

} // namespace link
} // namespace perspective
