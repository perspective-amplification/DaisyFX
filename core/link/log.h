// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_CORE_LINK_LOG_H
#define PERSPECTIVE_CORE_LINK_LOG_H

// Levelled, printf-style logging sent as LOG messages through the link.
// Messages are truncated to 160 characters. Foreground only: never log from
// the audio callback or an interrupt handler. Before SetLink() is called,
// messages are discarded.

#include <cstdarg>

#include "protocol.h"

#if defined(__GNUC__)
#define PERSPECTIVE_PRINTF_FORMAT(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define PERSPECTIVE_PRINTF_FORMAT(fmt, args)
#endif

namespace perspective {
namespace link {
class Link;
}

namespace logging {

void SetLink(link::Link* link);

void Write(link::LogLevel level, const char* format, va_list args);

void Error(const char* format, ...) PERSPECTIVE_PRINTF_FORMAT(1, 2);
void Warn(const char* format, ...) PERSPECTIVE_PRINTF_FORMAT(1, 2);
void Info(const char* format, ...) PERSPECTIVE_PRINTF_FORMAT(1, 2);
void Debug(const char* format, ...) PERSPECTIVE_PRINTF_FORMAT(1, 2);

} // namespace logging
} // namespace perspective

#endif // PERSPECTIVE_CORE_LINK_LOG_H
