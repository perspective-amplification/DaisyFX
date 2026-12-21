// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_UI_ROWVIEW_H
#define PERSPECTIVE_UI_ROWVIEW_H

// The display's view of an effect's parameter rows (protocol version 17): an
// effect's parameters may use rows below NUM_PARAMETER_ROWS, the display
// shows NUM_DISPLAY_ROWS of them from a first row, and encoder 1 moves
// through the parameters in row order, the view following it. The settings
// menu (ui/settingsmenu.h) uses the same, so the rows come from any type with
// an Effect's GetParameterCount() and GetParameter(). Pure, so the host tests
// cover it; Perspective draws.

#include "../controls.h"
#include "../effects/effect.h"
#include "../parameters/effectparameter.h"

namespace perspective {
namespace rowview {

// The row parameter i is on, or -1 if it is hidden
template <class Rows>
int RowOf(Rows* effect, size_t i) {
    const EffectParameter* p = effect ? effect->GetParameter(i) : nullptr;
    int row = p ? p->GetDisplayIndex() : -1;
    return row >= 0 && row < NUM_PARAMETER_ROWS ? row : -1;
}

// Row order, with parameters on one row in GetParameter() order
inline long OrderKey(int row, size_t i) {
    return static_cast<long>(row) * 4096 + static_cast<long>(i);
}

// The parameter that comes first in row order (the lowest row), or -1 if
// none is shown
template <class Rows>
int FirstInRowOrder(Rows* effect) {
    if (!effect) return -1;
    int best = -1;
    long bestKey = 0;
    for (size_t i = 0; i < effect->GetParameterCount(); i++) {
        int row = RowOf(effect, i);
        if (row < 0) continue;
        long key = OrderKey(row, i);
        if (best < 0 || key < bestKey) {
            best = static_cast<int>(i);
            bestKey = key;
        }
    }
    return best;
}

// The parameter after (direction > 0) or before (direction < 0) selected in
// row order, wrapping, skipping hidden ones; rows with none are passed over.
// With selected not shown: the first, or the last going back. -1 if none.
template <class Rows>
int AdjacentInRowOrder(Rows* effect, int selected, int direction) {
    if (!effect || direction == 0) return selected;
    const size_t count = effect->GetParameterCount();
    int selectedRow = selected >= 0 && static_cast<size_t>(selected) < count
        ? RowOf(effect, static_cast<size_t>(selected)) : -1;
    const bool from = selectedRow >= 0;
    const long here = from ? OrderKey(selectedRow, static_cast<size_t>(selected)) : 0;
    int next = -1, wrap = -1;
    long nextKey = 0, wrapKey = 0;
    for (size_t i = 0; i < count; i++) {
        int row = RowOf(effect, i);
        if (row < 0) continue;
        long key = direction > 0 ? OrderKey(row, i) : -OrderKey(row, i);
        long at = direction > 0 ? here : -here;
        // The nearest one past here, and the first overall to wrap to
        if (from && key > at && (next < 0 || key < nextKey)) {
            next = static_cast<int>(i);
            nextKey = key;
        }
        if (wrap < 0 || key < wrapKey) {
            wrap = static_cast<int>(i);
            wrapKey = key;
        }
    }
    return next >= 0 ? next : wrap;
}

// One past the highest row in use, 0 if none
template <class Rows>
int RowsUsed(Rows* effect) {
    int used = 0;
    for (size_t i = 0; effect && i < effect->GetParameterCount(); i++) {
        int row = RowOf(effect, i);
        if (row + 1 > used) used = row + 1;
    }
    return used;
}

// The first row after moving the view just far enough to show row: row at
// the top moving up, at the bottom moving down; unchanged if it shows
inline int FirstRowToShow(int first, int row, int visible) {
    if (row < 0) return first;
    if (row < first) return row;
    if (row >= first + visible) return row - visible + 1;
    return first;
}

// The scroll bar beside the parameter rows, in pixels down a track of
// trackHeight: shown only when the effect has rows past the view
struct ScrollBar {
    bool shown = false;
    int  top = 0;
    int  height = 0;
};

inline ScrollBar ScrollBarFor(int first, int visible, int rowsUsed, int trackHeight, int minHeight) {
    ScrollBar bar;
    if (visible <= 0 || rowsUsed <= visible || trackHeight <= 0) return bar;
    int total = rowsUsed;
    if (first + visible > total) total = first + visible;
    bar.shown = true;
    bar.height = trackHeight * visible / total;
    if (bar.height < minHeight) bar.height = minHeight;
    if (bar.height > trackHeight) bar.height = trackHeight;
    // The thumb's top travels the track as first goes from 0 to its last
    bar.top = (trackHeight - bar.height) * first / (total - visible);
    return bar;
}

} // namespace rowview
} // namespace perspective

#endif // PERSPECTIVE_UI_ROWVIEW_H
