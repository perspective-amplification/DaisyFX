// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "log.h"

#include <cstdio>

#include "link.h"

namespace perspective {
namespace logging {

namespace {
link::Link* g_link = nullptr;
constexpr size_t kMaxText = 160;
} // namespace

void SetLink(link::Link* link) {
    g_link = link;
}

void Write(link::LogLevel level, const char* format, va_list args) {
    if (!g_link || static_cast<uint8_t>(level) > static_cast<uint8_t>(g_link->GetLogLevel())) {
        return;
    }
    char text[kMaxText + 1];
    int  n = std::vsnprintf(text, sizeof(text), format, args);
    if (n < 0) {
        return;
    }
    size_t len = static_cast<size_t>(n) < kMaxText ? static_cast<size_t>(n) : kMaxText;
    g_link->Log(level, text, len);
}

#define PERSPECTIVE_LOG_FUNCTION(name, level)  \
    void name(const char* format, ...) {       \
        va_list args;                          \
        va_start(args, format);                \
        Write(level, format, args);            \
        va_end(args);                          \
    }

PERSPECTIVE_LOG_FUNCTION(Error, link::LogLevel::Error)
PERSPECTIVE_LOG_FUNCTION(Warn, link::LogLevel::Warn)
PERSPECTIVE_LOG_FUNCTION(Info, link::LogLevel::Info)
PERSPECTIVE_LOG_FUNCTION(Debug, link::LogLevel::Debug)

#undef PERSPECTIVE_LOG_FUNCTION

} // namespace logging
} // namespace perspective
