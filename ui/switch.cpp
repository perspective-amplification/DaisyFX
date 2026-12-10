// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "switch.h"

using namespace daisy;
using namespace perspective;

void Switch::Init(Pin        pin,
                  float      update_rate,
                  Type       t,
                  Polarity   pol,
                  GPIO::Pull pu)
{
    update_rate_  = update_rate;
    t_            = t;
    down_         = false;
    rising_       = false;
    falling_      = false;
    candidate_    = false;
    candidate_since_  = System::GetNow();
    rising_edge_time_ = candidate_since_;
    // Flip may seem opposite to logical direction,
    // but here 1 is pressed, 0 is not.
    flip_ = pol == POLARITY_INVERTED ? true : false;
    hw_gpio_.Init(pin, GPIO::Mode::INPUT, pu);
}

void Switch::Init(Pin pin, float update_rate)
{
    Init(pin,
         update_rate,
         TYPE_MOMENTARY,
         POLARITY_INVERTED,
         GPIO::Pull::NOPULL);
}

void Switch::Process()
{
    const uint32_t now = System::GetNow();
    const bool     raw = RawState();
    rising_  = false;
    falling_ = false;

    // A change restarts the wait; bounces keep restarting it until the
    // contacts settle
    if(raw != candidate_)
    {
        candidate_       = raw;
        candidate_since_ = now;
        return;
    }
    // Tick differences survive the counter wrapping
    if(raw != down_ && now - candidate_since_ >= kDebounceMs)
    {
        down_ = raw;
        if(down_)
        {
            rising_           = true;
            rising_edge_time_ = candidate_since_;  // Held from when it settled
        }
        else
        {
            falling_ = true;
        }
    }
}
