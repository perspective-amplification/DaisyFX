// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for the tuner's cents bar (ui/tunermeter.h): changing one bar
// into another leaves the same picture as drawing it from nothing, and
// touches no more than it needs. Build and run on a PC from the repository
// root, for example:
//   g++ -std=c++20 -I. tests/host/tunermetertests.cpp -o tunermetertests && ./tunermetertests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. tests\host\tunermetertests.cpp /Fe:tunermetertests.exe && tunermetertests.exe

#include <array>
#include <cstdio>

#include "ui/tunermeter.h"

using namespace perspective::tunermeter;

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

constexpr int kHalf = 96;    // Half the track
constexpr int kFurthest = 90;
using Picture = std::array<char, 2 * kHalf>;

// The whole bar drawn from nothing: the track, the centre line, the bar
Picture Whole(const Bar& bar) {
    Picture picture;
    picture.fill('.');
    for (int x = -1; x <= 1; x++) picture[kHalf + x] = '|';
    for (int x = bar.offset; x < 0; x++) picture[kHalf + x] = bar.sharp ? 'S' : 'b';
    for (int x = 0; x < bar.offset; x++) picture[kHalf + x] = bar.sharp ? 'S' : 'b';
    return picture;
}

struct Drawn {
    int first = kHalf;
    int end = -kHalf;
    bool inside = true;
};

Drawn Apply(Picture& picture, const Bar& shown, const Bar& next) {
    Drawn drawn;
    Change(shown, next, [&](int from, int width, Paint paint) {
        if (width <= 0 || from < -kHalf || from + width > kHalf) {
            drawn.inside = false;
            return;
        }
        if (from < drawn.first) drawn.first = from;
        if (from + width > drawn.end) drawn.end = from + width;
        const char c = paint == Paint::TRACK ? '.' : paint == Paint::CENTRE ? '|' : next.sharp ? 'S' : 'b';
        for (int x = from; x < from + width; x++) picture[kHalf + x] = c;
    });
    return drawn;
}

// Every bar into every other, in both colours
void TestEveryChange() {
    int wrong = 0;
    int outside = 0;
    for (int a = -kFurthest; a <= kFurthest; a++) {
        for (int b = -kFurthest; b <= kFurthest; b++) {
            for (int colours = 0; colours < 4; colours++) {
                const Bar shown{a, (colours & 1) != 0};
                const Bar next{b, (colours & 2) != 0};
                Picture picture = Whole(shown);
                if (!Apply(picture, shown, next).inside) outside++;
                if (picture != Whole(next)) wrong++;
            }
        }
    }
    CHECK(wrong == 0);
    CHECK(outside == 0);
}

void TestOnlyWhatChanges() {
    Picture picture = Whole({40, false});
    Drawn same = Apply(picture, {40, false}, {40, false});
    CHECK(same.end < same.first);  // Nothing drawn

    Drawn longer = Apply(picture, {40, false}, {43, false});
    CHECK(longer.first == 40 && longer.end == 43);

    Drawn shorter = Apply(picture, {43, false}, {-5, false});
    CHECK(shorter.first == -5 && shorter.end == 43);

    // Another colour: the whole bar
    picture = Whole({9, false});
    Drawn recoloured = Apply(picture, {9, false}, {11, true});
    CHECK(recoloured.first == 0 && recoloured.end == 11);
}

} // namespace

int main() {
    TestEveryChange();
    TestOnlyWhatChanges();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
