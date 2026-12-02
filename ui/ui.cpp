// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "ui.h"

using namespace perspective;

UI::UI() {

}

UI::~UI() {
    
}

void UI::Exec() {
    while(true) {
        eventHandler_.ProcessEvents();
    }
}

UIEventHandler* UI::GetEventHandler() {
    return &eventHandler_;
}
