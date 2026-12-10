# Controls, parameters and application modes

Sources: `hardware.*`, `hardware_pins.h`, `controls.h`, `ui/`, `parameters/` and `Perspective::RegisterEventListeners()`.

## Input pipeline

Hardware polls seven ADC controls (six knobs plus expression), four footswitches, two quadrature encoders, their push buttons and five jack insertion signals. Two LEDs and an active-low true-bypass output provide feedback/control. Display rendering uses DaisySeedGFX2 layers on a 240 x 320 surface, with an effect title, nine parameter layers and a tuner overlay. Actual display bus configuration also depends on the dependency's `UserConfig.h`; the display pin aliases in `hardware_pins.h` are descriptive rather than sufficient configuration.

`ProcessControls()` polls switches and encoders every call and knobs every sixteenth call. Knob events require a raw change greater than 48 counts. Event dispatch filters knobs before invoking listeners. Expression calibration maps the observed approximately 0.30..0.95 physical range into 0..1. This calibration is embedded in `Hardware::InitControls()` rather than stored per pedal.

Footswitch configuration uses inverted polarity with internal pull-ups by default. Encoder GPIO and its switch initializer use NOPULL. These settings must match the hardware revision; changing the footswitch pull macro does not configure every encoder input.

Footswitches and encoder buttons are debounced by time (`perspective::Switch`, `ui/switch.cpp`): a press or release is accepted once the input has read the same for 20 ms (`Switch::kDebounceMs`), so contact bounce raises no extra edges however fast the loop runs. Until December 2026 it needed seven equal readings in a row, which on a fast foreground loop spanned well under a millisecond. A hold is timed from when the press settled.

Hold detection uses 1000 ms. A recognized hold suppresses the subsequent ordinary release event. Paired holds mark both switches as handled. Although inputs use nominal 1 kHz configuration values, actual polling is foreground-loop driven; do not infer a measured control rate from those constants.

## Parameter model

| Concept | Meaning |
| --- | --- |
| `ParameterKind` | VALUE, ENUM, TIME or INTEGER: interpretation, formatting and edit semantics |
| `ControlBinding` | NONE, POTENTIOMETER, ENCODER or BUTTON: physical event source |
| `GetIndex()` | Physical index within the binding's control space |
| ID | Stable identifier given to `AddParameter(id, param)`, unique within the effect; used by presets and the control protocol |
| `displayIndex` | -2 auto-assigned by `AddParameter()`, -1 hidden, otherwise zero-based parameter row |
| `MacroRole` | MIX, DEPTH, RATE, FEEDBACK, SUBDIVISION or NONE; primary flag selects the macro-controlled instance |

Kind and binding are independent. Continuous values support ranges, curves and accelerated stepping; enums store option indices as floats, support wrap policy and include boolean toggles as two-option enums. Integers round to whole values. `TimeParameter` stores milliseconds, derives time/BPM display mode from a linked `EnumParameter` (index 1 means tempo), and supports BPM-aware stepping. An unlinked time parameter stays in time mode; link a toggle when tempo mode is intended. A time parameter can also be linked to a separate tempo parameter in BPM (`SetTempoParameter()`): in tempo mode its display row then shows and edits that parameter, so one row serves both while each is stored on its own.

Tempo effects (the delays) have Mode (the toggle), Note (the subdivision), Ratio, Time and Tempo parameters, the last two hidden. In tempo mode the delay is 60 / Tempo × note × ratio; in time mode it is Time alone. Tap tempo sets Tempo; a compound's tap tempo sets its own time parameters that are in tempo mode, and its `Update()` passes them on.

Use `ApplyPotCurve()` for supported tapers. Names, units, display order and physical binding are distinct from the parameter's ID; presets store only the ID and the raw value. Display names of knob-bound parameters carry a control label such as `K1 `; `GetPlainName()` strips it for the control app. Effect parameters bound to encoders carry no `E1 `/`E2 ` label, because while playing encoder 1 selects any parameter and encoder 2 edits it; the settings that encoders drive directly in settings mode keep theirs. Enum options that are display-font glyphs (the tempo subdivisions) also have plain-text labels (`SetOptionLabels()`). Parameter display callbacks update only visible rows, with `Perspective` adding one to reserve the title row.

Knobs 1..5 conventionally map to Mix, Depth, Rate, Feedback and Subdivision. The role-to-knob pairing is a convention in effect initialization, not a type-enforced lookup. Knob 6 and expression may have effect-specific roles.

Knobs 1-6 use pickup (`KnobPickup`, `ui/knobpickup.h`) for whichever parameter of the current effect they drive. After a sound change, all six re-arm; after the control app sets a knob's parameter, that knob re-arms. An armed knob is ignored until the value its position would set (`EffectParameter::ValueForKnob()`, so curves and enum steps are accounted for) reaches the stored value or passes through it between two readings. Within 0.5% of the range counts as reached; enum and integer values must match. The expression pedal always applies directly. Settings mode does not use pickup.

Every edit of a current-effect parameter, from a knob, encoder, button or the control app, goes through `Perspective::OnParameterEdited()`, which calls the effect's `Update()` through `UpdateCurrentEffect()`, then redraws the row in the style for the mode and selection. Rows an effect asks to redraw during `Update()` (`RequestParameterDisplayUpdate()`) are drawn after it returns, each once, so `Update()` does no display work.

## Controls and modes

The table describes registered handlers; hold suppression and mode guards determine which events actually execute.

PLAY steps through the [sounds](sounds.md); the sound menu is part of it. TUNER and SETTINGS are entered from PLAY with the menu closed.

| Control | PLAY | Sound menu open | Other behaviour |
| --- | --- | --- | --- |
| Switch 1 release | Next sound, wrapping | Nothing | Exit settings |
| Switch 1 hold | Open the sound menu | Leave it, changing nothing | |
| Switch 2 release | Previous sound, wrapping | Nothing | |
| Switch 2 hold | Enter TUNER | Nothing | |
| Switch 1 + 2 hold | Enter SETTINGS | Nothing | |
| Switch 3 release | Toggle bypass | The same | |
| Switch 3 hold | Toggle expression-volume mode if allowed | The same | |
| Switch 4 release | Tap tempo | The same | Taps must be under 2000 ms apart. Sets the effect's tempo, then updates it and redraws the display |
| Switch 4 hold | Toggle metronome | The same | |
| Knobs | Set their parameters, with pickup | Nothing | SETTINGS uses direct bindings |
| Encoder 1 rotation | Select visible parameter, unless editing | Nothing | SETTINGS uses direct bindings |
| Encoder 2 rotation | Edit selected parameter while edit mode is active | Turn through the items | SETTINGS uses direct bindings |
| Encoder 2 button release | Toggle parameter edit mode | Choose or confirm | |

With an invalid sound selected there is no current effect, so the knobs, encoders and buttons do nothing.

Time-mode toggle buttons are dispatched through parameter bindings. A linked time parameter must be selected for its toggle to act.

`controls.h` maps encoder-1 button to index 5 and encoder-2 button to index 4. `Hardware::InitControls()` appends encoder switches in array order (first at index 4, second at 5). This discrepancy may reflect physical labeling/wiring, but source review cannot establish that. The documented encoder roles follow handler constants; verify physical buttons before correcting the mapping. Some comments also reverse encoder selection/edit roles.

TUNER bypasses ordinary control dispatch, updates its display every 100 ms, and exits on a debounced press of switch 1 after observing a release. That press is consumed (`Hardware::ConsumeSwitchPress()`), so releasing it does not step to the next sound. Tuner analysis uses input 0 and mutes the main software path. Relay behaviour should be checked physically, particularly when entering tuner from true bypass, because entering tuner clears the bypass flag without explicitly updating the relay there.

SETTINGS applies tuning reference, metronome level/mode and bypass choice on exit. Amp adds cab rolloff, presence and level. Encoder 1's push toggles Start On (the first sound or the last one used) and encoder 2's push starts and ends an expression pedal sweep ([storage](presets-and-storage.md#expression-pedal-calibration)). The settings, the menu's controls and its display are `PedalSettings` (`pedal/pedalsettings.h/.cpp`); `Perspective::ApplySettings()` applies them to the rest of the pedal. Leaving SETTINGS also saves them to flash if any changed (`PedalSettings::SaveMenuChanges()`; audio passes dry for the moment the write takes), and startup applies the saved values (`Perspective::LoadSettings()`), or the defaults if none are saved ([presets and storage](presets-and-storage.md#global-settings)). Bypass, the metronome's on/off and the tempo are not saved: the pedal starts engaged, metronome off, on the first sound or, with Start On set to Last, the last one used. Expression-volume mode requires an inserted pedal and an effect that does not claim expression; selecting an expression-using effect exits volume mode.
