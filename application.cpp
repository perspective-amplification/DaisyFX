// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "daisy_seed.h"
#include "hardware.h"
#include "perspective.h"

using namespace daisy;
using namespace perspective;

int main(void)
{
    perspective::Perspective ui;

    // Initialise the UI
    ui.Init();
    
    ui.Exec();
}
