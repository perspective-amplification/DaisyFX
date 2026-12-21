// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#ifndef PERSPECTIVE_HARDWARE_H
#define PERSPECTIVE_HARDWARE_H

#include "daisy_seed.h"
#include <vector>

#include "controls.h"
#include "hardware_pins.h"
#include "ui/knob.h"
#include "ui/switch.h"
#include "ui/encoder.h"
#include "core/link/link.h"

using namespace daisy;

#define UPDATE_RATE 1000.0f // in Hz
#define ENCODER_DIVISOR 1 // Process encoder changes every control tick for best quadrature tracking
// 2 (half-step): the 3rd/4th quadrature edges of each detent are too brief to survive
// digital-only debounce at this poll rate and get lost to a resync, so only 2 of the
// 4 edges are ever reliably confirmed per physical detent.
#define ENCODER_STEPS_PER_DETENT 2
#define ENCODER_DIRECTION 1 // Set to 1 or -1 to match physical clockwise/counter-clockwise direction
#define SWITCH_DIVISOR 1 // Process switches every control tick for responsive edge detection
#define KNOB_DIVISOR 16 // Process knob changes every 16th call to control timer for better responsiveness
// Raw ADC values are scaled to a 16-bit range (0-65535); with no analog filtering, a
// stationary pot's raw reading still dithers by several counts between samples. This
// deadband must exceed that noise floor so a stationary wiper never fires a KNOB_CHANGED
// event and overrides an encoder-set macro value.
#define KNOB_CHANGE_THRESHOLD 48

// Set to GPIO::Pull::PULLUP to use the Daisy Seed's internal pull-ups on switches and digital inputs.
// Set to GPIO::Pull::NOPULL when using external pull-down resistors (hardware revision with discrete resistors).
#define SWITCH_INPUT_PULL GPIO::Pull::PULLUP

namespace DadGFX {
    class cLayer;
    class cFont;
}

namespace perspective {
    // Forward declaration
    class UIEventHandler;
    
    class Hardware : public DaisySeed
    {
    public:
        Hardware();
        ~Hardware();

        void Init(UIEventHandler* eventHandler = nullptr);
        void ProcessControls();
        void ForceKnobValueChangedEvents();
        inline void SetProcessing(bool processing) { this->processing = processing; }
        inline void SetLedBrightness(int index, float brightness) {
            if (index >= 0 && index < numLeds) {
                leds[index].Set(brightness);
            }
        }
        
        inline void SetTrueBypass(bool active) {
            // Active = true means activate true bypass (drive pin LOW)
            // Active = false means deactivate (drive pin HIGH)
            trueBypass.Write(!active);
        }

        inline Knob* GetKnob(int index) {
            if (index >= 0 && index < numKnobs) {
                return &knobs[index];
            }
            return nullptr;
        }

        // A switch down this long is held, not pressed
        static constexpr int BUTTON_HOLD_THRESHOLD_MS = 1000;

        // The press under way has been acted on elsewhere: its release and
        // hold raise no events
        inline void ConsumeSwitchPress(int index) {
            if (index >= 0 && index < static_cast<int>(sizeof(switchHoldFired_))) switchHoldFired_[index] = true;
        }
        inline perspective::Switch* GetSwitch(int index) {
            if (index >= 0 && index < numSwitches) {
                return &switches[index];
            }
            return nullptr;
        }

        inline bool IsSwitchPressed(int index) const {
            if (index < 0 || index >= numSwitches) return false;
            return switches[index].Pressed();
        }

        inline perspective::Encoder* GetEncoder(int index) {
            if (index >= 0 && index < numEncoders) {
                return &encoders[index];
            }
            return nullptr;
        }

        inline Led* GetLed(int index) {
            if (index >= 0 && index < numLeds) {
                return &leds[index];
            }
            return nullptr;
        }

        inline bool IsJackLeftInInserted()     const { return jackLeftIn_; }
        inline bool IsJackRightInInserted()    const { return jackRightIn_; }
        inline bool IsJackLeftOutInserted()    const { return jackLeftOut_; }
        inline bool IsJackRightOutInserted()   const { return jackRightOut_; }
        inline bool IsJackExpressionInserted() const { return jackExpression_; }

        // The display's layers, from InitGFX2Display(): 0 the title, 1-8
        // the parameter rows in view (the sound menu borrows the last while
        // open), 9 the status line, which is always shown. INFO reports
        // the parameter rows. Beside the rows, at the right edge, a scroll
        // bar layer (protocol version 17).
        static constexpr int kDisplayParameterRows = NUM_DISPLAY_ROWS;
        static constexpr int kStatusLayer = NUM_DISPLAY_ROWS + 1;
        // The scroll bar's track: the height of the parameter rows, 32
        // pixels each; the thumb is never shorter than kScrollThumbMin
        static constexpr int kScrollTrackHeight = NUM_DISPLAY_ROWS * 32;
        static constexpr int kScrollThumbMin = 8;

        // Each of these sends what it changed to the display and waits for
        // most of it to go: about 4 ms for each 24x32 block, 100 to the
        // screen. A row, the status line or the scroll bar that already
        // shows what is asked for is left alone (ui/showntext.h).
        void SetParameterDisplay(int layerIndex, const char* paramName, const char* valueText);
        void SetParameterDisplayHighlighted(int layerIndex, const char* paramName, const char* valueText);
        void SetParameterDisplayEditing(int layerIndex, const char* paramName, const char* valueText);
        void SetStatusDisplay(const char* left, const char* middle, const char* right);
        // Draws the scroll bar's thumb from top for height pixels down the
        // track, over a faint track; shown false erases it
        void SetScrollBar(bool shown, int top, int height);
        void ClearDisplay();
        void ShowTunerOverlay(const char* noteName, int octave, float centsOffset, float frequency, float referenceFrequency, bool signalDetected);
        void HideTunerOverlay();

        // While one is in scope the display is drawn but not sent; the last
        // to go sends it all, each part of the screen once. Foreground only.
        class DisplayHold {
        public:
            explicit DisplayHold(Hardware& hardware) : hardware_(hardware) { hardware_.displayHolds_++; }
            ~DisplayHold() {
                hardware_.displayHolds_--;
                hardware_.FlushDisplay();
            }
            DisplayHold(const DisplayHold&) = delete;
            DisplayHold& operator=(const DisplayHold&) = delete;
        private:
            Hardware& hardware_;
        };

        // Control link on the built-in USB port. Service it from the
        // foreground loop; it never blocks.
        link::Link& GetLink();
        void ServiceLink();

    protected:
        void InitControls();
        void InitGFX2Display();
        void InitLink();

        enum class RowStyle : uint8_t { NORMAL, HIGHLIGHTED, EDITING };
        void DrawParameterRow(int layerIndex, RowStyle style, const char* paramName, const char* valueText);
        // Sends what has been drawn, unless a DisplayHold is in scope
        void FlushDisplay();
        int displayHolds_ = 0;

        bool boost = true;
        bool processing = false;

        std::vector<Knob> knobs;
        std::vector<perspective::Switch> switches;
        std::vector<perspective::Encoder> encoders;
        std::vector<Led> leds;

        int numKnobs = 0;
        int numSwitches = 0;
        int numEncoders = 0;
        int numLeds = 0;

        int encoder_divider = 0;
        int switch_divider = 0;
        int knob_divider = 0;

        UIEventHandler* eventHandler_;

        std::vector<DadGFX::cLayer*> paramLayers;
        DadGFX::cLayer* tunerLayer_ = nullptr;
        DadGFX::cLayer* scrollLayer_ = nullptr;
        DadGFX::cFont* fontBody14;
        DadGFX::cFont* fontDisplay72 = nullptr;

        // Track if hold event has been fired for each switch
        bool switchHoldFired_[6] = {false, false, false, false, false, false};

        Pin knobPins[7] = {KNOB_1_PIN, KNOB_2_PIN, KNOB_3_PIN, KNOB_4_PIN, KNOB_5_PIN, KNOB_6_PIN, KNOB_EXP_PIN};
        Pin switchPins[4] = {SWITCH_1_PIN, SWITCH_2_PIN, SWITCH_3_PIN, SWITCH_4_PIN};
        Pin encoderPins[2][3] = {{ENCODER_1_A_PIN, ENCODER_1_B_PIN, ENCODER_1_BUTTON_PIN}, {ENCODER_2_A_PIN, ENCODER_2_B_PIN, ENCODER_2_BUTTON_PIN}};
        Pin ledPins[2] = {LED_1_PIN, LED_2_PIN};

        GPIO leftIn;
        GPIO rightIn;
        GPIO leftOut;
        GPIO rightOut;
        GPIO expression;
        GPIO trueBypass;

        bool jackLeftIn_     = false;
        bool jackRightIn_    = false;
        bool jackLeftOut_    = false;
        bool jackRightOut_   = false;
        bool jackExpression_ = false;

        int knobValues_[7] = {0};
    };
}

#endif // PERSPECTIVE_HARDWARE_H