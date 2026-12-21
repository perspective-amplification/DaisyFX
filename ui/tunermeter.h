// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_UI_TUNERMETER_H
#define PERSPECTIVE_UI_TUNERMETER_H

// The tuner's cents bar, redrawn only where it changes: sending the display
// is slow, and the foreground loop waits for it. Pure logic, so the host
// tests can run it (tests/host/tunermetertests.cpp).

namespace perspective {
namespace tunermeter {

struct Bar {
    int offset = 0;      // Pixels from the centre, negative to the left; 0 is no bar
    bool sharp = false;  // Its colour
};

enum class Paint { TRACK, CENTRE, BAR };

// Turns a drawn bar into another. fill(from, width, paint) is called for
// each piece in the order to draw it, from in pixels from the centre; a
// later piece covers an earlier one. The centre line is pixels -1 to 1, and
// the bar is drawn over it.
template <typename Fill>
void Change(const Bar& shown, const Bar& next, Fill fill) {
    auto lower = [](int a, int b) { return a < b ? a : b; };
    auto higher = [](int a, int b) { return a > b ? a : b; };

    int from = lower(shown.offset, next.offset);
    int to = higher(shown.offset, next.offset);  // Not included
    if (shown.sharp != next.sharp) {
        // Another colour: all of both bars
        from = lower(from, 0);
        to = higher(to, 0);
    }
    auto piece = [&](int first, int end, Paint paint) {
        first = higher(first, from);
        end = lower(end, to);
        if (end > first) fill(first, end - first, paint);
    };
    piece(from, to, Paint::TRACK);
    piece(-1, 2, Paint::CENTRE);
    piece(lower(next.offset, 0), higher(next.offset, 0), Paint::BAR);
}

} // namespace tunermeter
} // namespace perspective

#endif
