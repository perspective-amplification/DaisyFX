// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_UI_SHOWNTEXT_H
#define PERSPECTIVE_UI_SHOWNTEXT_H

// What a display layer shows now, so a row is drawn and sent again only when
// its text or style changes: sending the whole screen takes some hundreds of
// milliseconds, which the foreground loop waits for. Pure logic, so the host
// tests can run it (tests/host/showntexttests.cpp).

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace perspective {

class ShownText {
public:
    // Notes that the layer is about to show these texts, in this style.
    // True if it must be drawn: it shows something else, what it shows is
    // not known, or the texts are too long to remember.
    bool Change(uint8_t style, const char* a, const char* b = "", const char* c = "") {
        char next[kSize];
        size_t used = 0;
        if (!Append(next, used, a) || !Append(next, used, b) || !Append(next, used, c)) {
            known_ = false;
            return true;
        }
        if (known_ && style == style_ && used == used_ && std::memcmp(next, text_, used) == 0) return false;
        std::memcpy(text_, next, used);
        used_ = used;
        style_ = style;
        known_ = true;
        return true;
    }

private:
    // The three texts, each with its terminator
    static constexpr size_t kSize = 72;

    static bool Append(char* to, size_t& used, const char* text) {
        const size_t length = std::strlen(text) + 1;
        if (length > kSize - used) return false;
        std::memcpy(to + used, text, length);
        used += length;
        return true;
    }

    char text_[kSize] = {};
    size_t used_ = 0;
    uint8_t style_ = 0;
    bool known_ = false;
};

} // namespace perspective

#endif
