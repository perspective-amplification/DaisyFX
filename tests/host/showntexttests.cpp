// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for what a display layer shows (ui/showntext.h): a row is drawn
// again only when its text or style changes. Build and run on a PC from the
// repository root, for example:
//   g++ -std=c++20 -I. tests/host/showntexttests.cpp -o showntexttests && ./showntexttests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. tests\host\showntexttests.cpp /Fe:showntexttests.exe && showntexttests.exe

#include <cstdio>
#include <string>

#include "ui/showntext.h"

using namespace perspective;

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

void TestChanges() {
    ShownText row;
    CHECK(row.Change(0, "", ""));  // Not known at first, even if empty
    CHECK(!row.Change(0, "", ""));
    CHECK(row.Change(0, "Drive", "50%"));
    CHECK(!row.Change(0, "Drive", "50%"));
    CHECK(row.Change(0, "Drive", "51%"));
    CHECK(row.Change(0, "Driver", "51%"));
    CHECK(row.Change(1, "Driver", "51%"));  // The style alone
    CHECK(!row.Change(1, "Driver", "51%"));
    CHECK(row.Change(0, "", ""));
}

void TestColumns() {
    // The same letters in other columns are another row
    ShownText row;
    CHECK(row.Change(0, "BP", "", ""));
    CHECK(row.Change(0, "", "BP", ""));
    CHECK(row.Change(0, "", "", "BP"));
    CHECK(!row.Change(0, "", "", "BP"));
    CHECK(row.Change(0, "AB", "C"));
    CHECK(row.Change(0, "A", "BC"));
}

void TestLongText() {
    // The longest that fits: 72 bytes with three terminators
    ShownText row;
    const std::string fits(69, 'x');
    CHECK(row.Change(0, fits.c_str()));
    CHECK(!row.Change(0, fits.c_str()));

    // Too long to remember: always drawn, and nothing is taken as known after
    const std::string tooLong(70, 'x');
    CHECK(row.Change(0, tooLong.c_str()));
    CHECK(row.Change(0, tooLong.c_str()));
    CHECK(row.Change(0, fits.c_str()));
    CHECK(!row.Change(0, fits.c_str()));
}

} // namespace

int main() {
    TestChanges();
    TestColumns();
    TestLongText();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
