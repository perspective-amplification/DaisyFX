# Controls, parameters and application modes

Sources: `hardware.*`, `hardware_pins.h`, `controls.h`, `ui/`, `parameters/` and `Perspective::RegisterEventListeners()`.

## Input pipeline

Hardware polls seven ADC controls (six knobs plus expression), four footswitches, two quadrature encoders, their push buttons and five jack insertion signals. Two LEDs and an active-low true-bypass output provide feedback/control. Display rendering uses DaisySeedGFX2 layers on a 240 x 320 surface, with an effect title, eight parameter rows, a status line and a tuner overlay. Layer 0 is the title, layers 1-8 show eight parameter rows (`NUM_DISPLAY_ROWS` in `controls.h`) from the view's first row (the sound menu borrows the last while it is open), and layer 9 (`Hardware::kStatusLayer`) is the status line (bypass, volume mode, metronome), which is always shown. A scroll bar layer, 3 pixels wide at x 234 (right of the rows, which end at x 230) and as tall as the eight rows, sits beside them ([scrolling](#scrolling-the-parameter-rows)). Actual display bus configuration also depends on the dependency's `UserConfig.h`; the display pin aliases in `hardware_pins.h` are descriptive rather than sufficient configuration.

`ProcessControls()` polls switches and encoders every call and knobs every sixteenth call. Knob events require a raw change greater than 48 counts. Event dispatch filters knobs before invoking listeners. Expression calibration maps the observed approximately 0.30..0.95 physical range into 0..1. This calibration is embedded in `Hardware::InitControls()` rather than stored per pedal.

Footswitch configuration uses inverted polarity with internal pull-ups by default. Encoder GPIO and its switch initializer use NOPULL. These settings must match the hardware revision; changing the footswitch pull macro does not configure every encoder input.

Footswitches and encoder buttons are debounced by time (`perspective::Switch`, `ui/switch.cpp`): a press or release is accepted once the input has read the same for 20 ms (`Switch::kDebounceMs`), so contact bounce raises no extra edges however fast the loop runs. Until December 2026 it needed seven equal readings in a row, which on a fast foreground loop spanned well under a millisecond. A hold is timed from when the press settled.

Hold detection uses 1000 ms. A recognized hold suppresses the subsequent ordinary release event. Paired holds mark both switches as handled. Although inputs use nominal 1 kHz configuration values, actual polling is foreground-loop driven; do not infer a measured control rate from those constants.

## Parameter model

| Concept | Meaning |
| --- | --- |
| `ParameterKind` | VALUE, ENUM, TIME or INTEGER: interpretation, formatting and edit semantics |
| `ControlBinding` | NONE or POTENTIOMETER (a knob) for an effect's parameters; ENCODER and BUTTON (an encoder's push) were for settings, and nothing uses them from protocol version 19 |
| `GetIndex()` | Physical index within the binding's control space (a button binding holds the button event index, such as `ENCODER_1_BUTTON_IDX`) |
| Step size, reversed | How far one click of encoder 2 moves the parameter when editing, and which way (`SetStepSize()`, `SetReversed()`); not a binding |
| ID | Stable identifier given to `AddParameter(id, param)`, unique within the effect; used by presets and the control protocol |
| `displayIndex` | -2 auto-assigned by `AddParameter()` (the row after the highest in use), -1 hidden, otherwise zero-based parameter row. From protocol version 17 rows 0-31 (`NUM_PARAMETER_ROWS`, `INFO`'s row limit) are used and the display scrolls through them: `AddParameter()` hides a parameter whose row would be 32 or more, and a chain refuses a control on an explicit row of 32 or more (before, the limit was 8, the rows shown at a time). No built-in effect or factory chain has more than eight shown parameters yet |
| `MacroRole` | MIX, DEPTH, RATE, FEEDBACK, SUBDIVISION or NONE; primary flag selects the macro-controlled instance |

Kind and binding are independent. Continuous values support ranges, curves and accelerated stepping; enums store option indices as floats, support wrap policy and include boolean toggles as two-option enums. Integers round to whole values. `TimeParameter` stores milliseconds, derives time/BPM display mode from a linked `EnumParameter` (index 1 means tempo), and supports BPM-aware stepping. An unlinked time parameter stays in time mode; link a toggle when tempo mode is intended. A time parameter can also be linked to a separate tempo parameter in BPM (`SetTempoParameter()`): in tempo mode its display row then shows and edits that parameter, so one row serves both while each is stored on its own.

Tempo effects (the delays) have Mode (the toggle), Note (the subdivision), Ratio, Time and Tempo parameters, the last two hidden. In tempo mode the delay is 60 / Tempo × note × ratio; in time mode it is Time alone. Tap tempo sets Tempo; a compound's tap tempo sets its own time parameters that are in tempo mode, and its `Update()` passes them on.

Use `ApplyPotCurve()` for supported tapers. Names, units, display order and physical binding are distinct from the parameter's ID; presets store only the ID and the raw value. Display names of knob-bound parameters carry a control label such as `K1 `; `GetPlainName()` strips it for the control app. An effect's parameters are on a knob or on none (protocol version 13): while playing encoder 1 selects any parameter and encoder 2 edits it, so no effect parameter is bound to an encoder or a button, and the footswitches keep their fixed jobs. The settings work the same way (protocol version 19). Enum options that are display-font glyphs (the tempo subdivisions) also have plain-text labels (`SetOptionLabels()`). Parameter display callbacks update only rows in the view, `Perspective::LayerForRow()` giving each its layer below the title row.

Knobs 1..5 conventionally map to Mix, Depth, Rate, Feedback and Subdivision. The role-to-knob pairing is a convention in effect initialization, not a type-enforced lookup. Knob 6 and expression may have effect-specific roles. From protocol version 14 `INFO` reports the pairing (`describe::RoleKnobs()`, from the `MACRO_KNOB_*_IDX` constants in `controls.h`, in the protocol's role order), so the control app takes it from the pedal rather than assuming it; the pedal itself does nothing else with it.

A knob drives every parameter of the current effect bound to it, so two (or more) parameters may share a knob. Knobs 1-6 use pickup (`KnobPickups`, `ui/knobpickup.h`) for each such parameter on its own: after a sound change every parameter's pickup re-arms; after the control app sets a knob's parameter, only that parameter's re-arms. While armed, a parameter ignores its knob until the value its position would set (`EffectParameter::ValueForKnob()`, so curves and enum steps are accounted for) reaches the stored value or passes through it between two readings. Within 0.5% of the range counts as reached; enum and integer values must match. The expression pedal always applies directly. Settings mode does not use pickup.

Every edit of a current-effect parameter, from a knob, encoder, button or the control app, goes through `Perspective::OnParameterEdited()`, which calls the effect's `Update()` through `UpdateCurrentEffect()`, then redraws the row in the style for the mode and selection. Rows an effect asks to redraw during `Update()` (`RequestParameterDisplayUpdate()`) are drawn after it returns, each once, so `Update()` does no display work.

## Controls and modes

The table describes registered handlers; hold suppression and mode guards determine which events actually execute.

PLAY steps through the [sounds](sounds.md); the sound menu is part of it. TUNER and SETTINGS are entered from PLAY with the menu closed.

| Control | PLAY | Sound menu open | Other behaviour |
| --- | --- | --- | --- |
| Switch 1 release | Next sound, wrapping | Nothing | |
| Switch 1 hold | Open the sound menu | Leave it, changing nothing | Leave TUNER; leave SETTINGS, keeping the changes |
| Switch 2 release | Previous sound, wrapping | Nothing | |
| Switch 2 hold | Enter TUNER | Nothing | |
| Switch 1 + 2 hold | Enter SETTINGS | Nothing | |
| Switch 3 release | Toggle bypass | The same | |
| Switch 3 hold | Toggle expression-volume mode if allowed | The same | |
| Switch 4 release | Tap tempo | The same | Taps must be under 2000 ms apart. Sets the effect's tempo, then updates it and redraws the display |
| Switch 4 hold | Toggle metronome | The same | |
| Knobs | Set their parameters, with pickup | Nothing | Settings: the same, for the settings on K1 to K5 |
| Encoder 1 rotation | Select the next or previous parameter in row order, wrapping, unless editing; the view scrolls to it | Nothing | Settings: the same, among the settings |
| Encoder 2 rotation | Edit selected parameter while edit mode is active | Turn through the items | Settings: the same |
| Encoder 1 button release | Toggle parameter edit mode | Choose or confirm | Settings: the same; on the Exp Pedal row, start or finish a sweep |
| Encoder 2 button release | Switch the selected time parameter between time and tempo mode (its mode toggle) | Nothing | Settings: nothing |

With an invalid sound selected there is no current effect, so the knobs, encoders and buttons do nothing.

Encoder 2's push works a time parameter's mode toggle (`Perspective::ToggleSelectedTimeMode()`) only while that time parameter is selected; with any other parameter selected it does nothing. No footswitch or encoder push acts on a parameter through a binding.

The control protocol numbers the panel from 0 (knob 0 is K1, encoder 0 is E1, footswitch 0 is B1) and `INFO` reports the counts: `NUM_PANEL_KNOBS` (6; the expression pedal is knob index 6 inside the firmware but not a panel knob), `NUM_ENCODERS`, `NUM_SWITCHES` and `Hardware::kDisplayParameterRows`, then (protocol version 14) the role count and the knob for each macro role, then (protocol version 17) the row limit, `NUM_PARAMETER_ROWS`. `STATE` (protocol version 13) also gives the display row encoder 1 has selected (255 with no current effect, in the tuner, or with the sound menu open; `Perspective::SelectedRow()`), whether encoder 2 is editing it (flag bit 5), whether the sound menu is open (flag bit 6, protocol version 15; the mode stays 0), the view's first row (protocol version 17; 0 with no current effect), and a bit for each knob waiting to be picked up: set if any parameter of the current effect on that knob is armed (`describe::KnobsWaiting()`). In settings the selected row, editing flag, first row and pickup bits are the settings menu's (protocol version 19). In the tuner the pickup bits stay the current effect's, since its pickups keep their state. A subscribed app is sent `STATE` whenever any of its bytes change, so selecting, editing and picking up a knob all notify it, at most every 33 ms. A push binding is reported as its encoder's index (`EncoderForButton()` in `controls.h`); no setting has had one since protocol version 19. A parameter on the expression pedal (`BindPotentiometer(KNOB_EXP_IDX)`, the wah's sweep) is reported as binding 4, control 0 (the EP jack), so knob indices in descriptions stay below the knob count; a chain control cannot be on it.

### Scrolling the parameter rows

A value has room for six characters on the display (`kMaxValueChars`). Numbers show two decimals, or none where those do not fit, from 1000 up. An option with a longer name gets a short one for the display and its full one as a label, which the control app shows (`EnumParameter::SetOptionLabels()`). `tests/host/configtests.cpp` checks every value of every effect type.

From protocol version 17 an effect's parameters may use rows 0-31 and the display shows eight of them at a time, from `Perspective::firstRow_` (`STATE`'s first row). The row logic is pure and host-tested (`ui/rowview.h`); `Perspective` draws.

- Encoder 1 moves through the parameters in row order (`rowview::AdjacentInRowOrder()`), not the order they were added, wrapping and passing over rows with no parameter; two parameters on one row go in the order they were added.
- When the selected row is outside the view, the view moves just far enough to show it (`rowview::FirstRowToShow()`): the row at the top when moving up, at the bottom when moving down. Wrapping from the last row to the first moves it back to the top.
- A new sound or effect (`ResetParameterSelection()`) puts the view at row 0 and selects the parameter on the lowest row, moving the view to show it if that row is past row 7.
- Rows in the view with no parameter are drawn empty. Rows outside it are not drawn; a change to one (a knob, the app) shows once it is scrolled to.
- The scroll bar is shown only when the effect has rows past the view (`rowview::ScrollBarFor()`): a darker track the height of the eight rows, with a white thumb whose height is the view's share of the rows used (at least 8 pixels) and whose position follows the first row. It is cleared with the display, so the tuner and an invalid sound have none. The settings menu draws its own the same way (nine rows on the amp build).
- The sound menu still borrows the last row's layer while open: `LayerForRow()` gives no row that layer then.

`Hardware::InitControls()` appends the encoder switches in array order, the first at button index 4 and the second at 5, and `controls.h` names them `ENCODER_1_BUTTON_IDX` (4) and `ENCODER_2_BUTTON_IDX` (5). The owner checked this on the pedal on 2026-12-11: button 4 is the push on the encoder labelled E1 and button 5 the push on E2. Before that the two names were the wrong way round; the handlers were already on the right buttons, and correcting the names changed no behaviour.

TUNER bypasses ordinary control dispatch, updates its display every 100 ms, and exits when switch 1 is held for a second (`BUTTON_HOLD_THRESHOLD_MS`), after observing it released; a short press does nothing. The hold is consumed (`Hardware::ConsumeSwitchPress()`), so it does not open the sound menu and releasing it does not step to the next sound. Holding switch 1 leaves every mode (the owner's decision, 2026-12-21; up to v1.2.0 a short press left the tuner and the settings). Tuner analysis uses input 0 and mutes the main software path. While the tuner is open the true bypass relay is released, so the tuner hears the guitar and can mute it; leaving returns to bypass if the pedal was bypassed (before protocol version 19 the relay stayed on, and bypass was cancelled). Checked on both builds (the owner, 2026-12-21, with v1.1.0-19-gde846bf). The control app can open and leave the tuner, and turn the metronome and expression volume on and off, under the same rules as the footswitch holds (`SET_FUNCTION`, protocol version 21), and while subscribed it is sent what the tuner reads (`TUNER`). Tried on both builds (the owner, 2026-12-22).

SETTINGS works as a sound's parameters do (protocol version 19): encoder 1 selects any setting, on a knob or not, encoder 1's push starts and ends editing it, encoder 2 changes it while editing, and the knobs set theirs with pickup. The rows are `K1 Met Vol`, `K2 Met Mode`, `Tuner Ref`, `Bypass Type`, on the amp build `K3 Cab Roll`, `K4 Cab Pres`, `K5 Cab Vol` and `Cab` (`Filter`, or `IR 1` to `IR 8`; an empty slot plays the filters), then `Start On` (the first sound or the last one used) and `Exp Pedal`, whose heel and toe share the row: there encoder 1's push starts and ends a sweep ([storage](presets-and-storage.md#expression-pedal-calibration)). A change applies at once and shows in the control app, which can change settings while the menu is open. Which setting is selected, edited or waiting for its knob is `SettingsMenu` (`ui/settingsmenu.h`), pure logic tested on the host; the settings and the menu's display are `PedalSettings` (`pedal/pedalsettings.h/.cpp`); `Perspective::ApplySettings()` applies them to the rest of the pedal. Leaving SETTINGS also saves them to flash if any changed (`PedalSettings::SaveMenuChanges()`; audio passes dry for the moment the write takes), and startup applies the saved values (`Perspective::LoadSettings()`), or the defaults if none are saved ([presets and storage](presets-and-storage.md#global-settings)). Bypass, the metronome's on/off and the tempo are not saved: the pedal starts engaged, metronome off, on the first sound or, with Start On set to Last, the last one used. Expression-volume mode requires an inserted pedal and an effect that does not claim expression; selecting an expression-using effect exits volume mode.
