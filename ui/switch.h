// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef SWITCH_H
#define SWITCH_H

#include "daisy_core.h"
#include "per/gpio.h"
#include "sys/system.h"

using namespace daisy;

namespace perspective {

/**
 * @brief Hardware Interface for momentary/latching switches
 * Similar to daisy::Switch but with debouncing logic separated for event handling
 * @author Generated for Perspective
 * @date January 2026
 */
class Switch
{
  public:
    /** Specifies the expected behavior of the switch */
    enum Type
    {
        TYPE_TOGGLE,    /**< Toggle switch */
        TYPE_MOMENTARY, /**< Momentary switch */
    };

    /** Specifies whether the pressed state is HIGH or LOW */
    enum Polarity
    {
        POLARITY_NORMAL,   /**< Pressed = HIGH */
        POLARITY_INVERTED, /**< Pressed = LOW */
    };

    Switch() {}
    ~Switch() {}

    /**
     * Initializes the switch object with a given port/pin combo
     * @param pin Port/pin object to tell the switch which hardware pin to use
     * @param update_rate Update rate in Hz (for time calculations)
     * @param t Switch type -- Default: TYPE_MOMENTARY
     * @param pol Switch polarity -- Default: POLARITY_INVERTED
     * @param pu Switch pull up/down -- Default: NOPULL
     */
    void Init(Pin        pin,
              float      update_rate,
              Type       t,
              Polarity   pol,
              GPIO::Pull pu = GPIO::Pull::NOPULL);

    /**
     * Simplified Init
     * @param pin Port/pin object to tell the switch which hardware pin to use
     * @param update_rate Update rate in Hz (for time calculations)
     */
    void Init(Pin pin, float update_rate = 1000.f);

    /**
     * Reads and debounces the current hardware state
     * Returns true if state changed
     */
    void Process();

    // The input must read the same for this long before a press or release
    // is accepted. Process() runs on every pass of the foreground loop, not
    // at a fixed rate, so the debounce is timed rather than counted.
    static constexpr uint32_t kDebounceMs = 20;

    /** @return true if the button was pressed at the last Process() */
    inline bool RisingEdge() const { return rising_; }

    /** @return true if the button was released at the last Process() */
    inline bool FallingEdge() const { return falling_; }

    /** @return true if the button is held down, after the Process() that pressed it */
    inline bool Pressed() const { return down_ && !rising_; }

    /** @return the debounced state, including the Process() that pressed it */
    inline bool IsDown() const { return down_; }

    /** @return true if the button is held down, without debouncing */
    inline bool RawState()
    {
        const bool raw = hw_gpio_.Read();
        return flip_ ? !raw : raw;
    }

    /** @return the time in milliseconds the button has been held, from when its input settled pressed */
    inline int TimeHeld() const
    {
        return Pressed() ? System::GetNow() - rising_edge_time_ : 0;
    }

    /**
     * Set update rate for time calculations
     * @param update_rate Update rate in Hz
     */
    inline void SetUpdateRate(float update_rate) { update_rate_ = update_rate; }

  protected:
    float    update_rate_;
    Type     t_;
    GPIO     hw_gpio_;
    bool     flip_;
    bool     down_;        // Debounced state
    bool     rising_;      // Edges found by the last Process()
    bool     falling_;
    bool     candidate_;   // Last raw reading, and since when it has read so
    uint32_t candidate_since_;
    uint32_t rising_edge_time_;
};

} // namespace perspective

#endif // SWITCH_H
