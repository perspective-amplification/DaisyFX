# Architecture and execution

## Scope and module boundaries

Perspective runs on Daisy Seed using libDaisy, DaisySP (including LGPL components), CMSIS headers and DaisySeedGFX2. It selects one top-level effect at a time; compound effects provide predefined multi-effect arrangements. There is no general user-editable routing graph in the current application.

| Module | Responsibility |
| --- | --- |
| `application.cpp` | Creates a stack-resident `Perspective`, then calls `Init()` and the non-returning `Exec()` |
| `Perspective : UI` | Owns hardware and the pieces below; coordinates sound selection, audio routing, settings, mode transitions and when to write to flash |
| `EffectBuilder` (`pedal/`) | Builds and owns the effects from the stored configuration, the one stored before or the built-in one; measures what they cost, leaves out a chain over the CPU limit and logs the costs |
| `SoundList` (`pedal/`) | The sound list, which sound plays and whether it was edited, storing the list, its version for paged reads, and the sound menu, which tells `Perspective` what to redraw or select |
| `PedalSettings` (`pedal/`) | The settings with their stable IDs, the settings menu's controls and display, expression pedal calibration, and writing settings at a quiet moment; `Perspective` applies them to the tuner, metronome, bypass relay and cab |
| `CabIrs` (`pedal/`) | The stored cab impulse responses: what each slot holds, storing and deleting them, and their samples ([storage](presets-and-storage.md#cab-impulse-responses)) |
| `AppLink` (`pedal/`) | The control app's messages and the notifications a subscribed app is sent ([protocol](../protocol.md)); the link's message handler. Selecting a sound, bypass, applying settings and an edit from the app go through `PedalControl`, a small interface `Perspective` implements, which also gives `STATE` the selected row, edit mode and the knobs waiting for pickup (`describe::WriteState()`) |
| `PedalStore` (`pedal/`) | Reads and writes the configuration, the sound list, the settings and the cab impulse responses at their fixed QSPI addresses, passing audio dry during a write when asked ([storage](presets-and-storage.md)) |
| `Hardware : DaisySeed` | Initializes board, ADC, GPIO and graphics; polls controls and jack sense; exposes display and relay operations |
| `UI` / `UIEventHandler` | Owns listeners and event queue; dispatches callbacks filtered by type, source and/or index |
| `Effect`, `TempoEffect`, `CompoundEffect` | DSP contracts, shared timing features and child effect composition |
| `EffectParameter` subclasses | Values, ranges, formatting, stepping and physical control bindings (a knob or none for an effect; encoders and their pushes for settings) |
| `core/link` | Control link on the built-in USB port: framing, core messages and levelled logging ([protocol](../protocol.md)). Independent of `Perspective`; intended to move to a shared Core library |

## Startup

`Perspective` construction creates the settings (its `PedalSettings` member) and assigns the global callback bridge `g_perspective`. `Init()` initializes hardware, has `EffectBuilder` build and initialize the effect vector from the stored configuration, falling back to the previous stored copy and then the built-in one ([configurations](configurations.md)), measures and checks each effect's cost, creates the separate tuner and optional amp cab simulator, and installs effect display callbacks. It then loads the sound list (`SoundList::Load()`), making it from the configuration's sounds if none is stored ([sounds](sounds.md)), selects sound 1, registers UI listeners and starts audio.

`Hardware::Init()` initializes Daisy Seed with boost enabled, the control link (USB serial and logging), graphics and controls, then waits one second. ADC starts during control initialization. The application does not explicitly set sample rate or block size: the vendored Daisy Seed configuration supplies 48 kHz and 48 samples per block (a nominal 1 ms audio callback interval).

## Execution contexts

| Context | Work |
| --- | --- |
| Foreground `Exec()` | Poll controls, drain events, write the sound list after a menu change, update expression volume, service the control link (in every mode, including the tuner) |
| USB interrupt | Copy received control-link bytes into a lock-free ring buffer; nothing else |
| Tuner foreground branch | Raw switch-1 exit polling and display updates every 100 ms; ordinary controls/event dispatch are skipped |
| Audio callback | Route buffers, run selected DSP/tuner/cab processing, apply mono fold-down and expression gain, set LED brightness targets |

There is no RTOS task model in the application. `Hardware::ProcessControls()` is called directly from the foreground loop, rather than a configured 1 kHz timer. Dividers count loop iterations; display and other foreground work affect effective control polling frequency. Values passed to control initialization use the nominal `UPDATE_RATE` of 1000 Hz.

Drawing holds up the foreground loop, not the audio: `cDisplay::flush()` returns only when nearly all it has to send has gone, a 24x32 block at a time. Drawing the whole screen twice at a sound change took about 814 ms (measured on the amp build, 2026-12-21), so about 4 ms a block. `Hardware` therefore sends as little as it can: the title, a row, the status line or the scroll bar that already shows what is asked for is not drawn again (`ShownText`, `ui/showntext.h`), and a `Hardware::DisplayHold` in scope collects several changes, such as a sound change, into one flush, so no part of the screen is sent twice. A sound change now takes 101 to 347 ms, about 40 ms for each row that differs (measured on the stereo build, 2026-12-21). Draw over what is there rather than clearing first. The tuner overlay is drawn whole as it opens; after that only the note, the part of the cents bar that moved (`tunermeter::Change()`, `ui/tunermeter.h`) and the reference line are drawn, each when it changes, because switch 1, which leaves the tuner, is read only between updates.

The event handler protects queue push/pop/size operations using `ScopedIrqBlocker`. Current control producers run in the foreground, though the API also supports interrupt callers. The queue is a dynamically allocated `std::queue`, without an explicit capacity or overflow policy; protection does not make allocation bounded or suitable for a hard real-time producer.

## Ownership and shared state

`Perspective` retains raw pointers to the startup-created effect collection, settings parameters, tuner and optional cab simulator. Its destructor is empty; these objects have firmware lifetime in the current non-returning program. This is not a general reusable ownership scheme for repeated startup/shutdown.

`Effect` owns and deletes parameter pointers added to its vector. `CompoundEffect` owns/deletes children and temporary buffers. Compound top-level parameters are separate objects whose values are copied into child parameters by `Update()`.

Foreground listeners, and control app messages handled from `ServiceLink()` (`AppLink`), write parameter values and call DSP `Update()` while the audio callback uses the same objects. Parameter edits go through `Perspective::UpdateCurrentEffect()`, which holds interrupts off (`ScopedIrqBlocker`) while the effect's `Update()` runs, so the audio callback never processes a half-updated effect; the amp cab sim's `Update()` is held the same way. A single parameter value is one aligned float, so effects that read parameter values in `Process()` see either the old or the new value. Tap tempo sets a parameter and then goes through `UpdateCurrentEffect()`. Other foreground changes are not held: metronome settings and effect transitions. Effect transitions set a plain `switchingEffect_` flag around lifecycle changes. This is a routing convention, not a formally synchronized handoff: it does not wait for an in-flight callback.

Holding interrupts is only safe because `Update()` is short. Measured on stereo hardware (December 2026), every effect's `Update()` takes 12 us or less, against a 1 ms block whose heaviest callback (Mysterious) takes about 650 us. Display redraws an effect requests during `Update()` are held back until it returns: a display write takes tens of milliseconds and would otherwise stop the audio. Keep `Update()` free of display, logging, allocation and blocking work. `UpdateCurrentEffect()` times each `Update()` and the audio callback records its longest run (two timer reads per block). Each new longest `Update()` for the current effect is logged at debug level as `Timing: <key> Update() <n> us; callback max <n> us; block <n> us`; both maxima reset when the effect changes. Each effect or preset switch is also logged, as `Timing: <effect|preset> switch to <key> <n> us dry; block <n> us`: the time `switchingEffect_` was set, during which the callback passes the input through dry. It includes deselecting the old effect, selecting the new one (the reverb claims and clears its buffer then), applying a preset's values and the first `Update()`; a switch shorter than a block may not be heard as dry at all. A block comes out dry only if it starts during the switch, so a switch of a few microseconds gives a dry block about once in a hundred switches, and one of 1.7 ms always gives one or two.

Measured on stereo hardware (December 2026), against 1 ms blocks:

| Switch to | Dry | Why |
| --- | --- | --- |
| Most single effects (delays, modulation, wahs, drive, compressor, gate, tone stack) | 0-6 us | Nothing large is set up |
| Sandman, Fly, Streets, Parallel Delay | 6-24 us | As for single effects |
| A preset (mod delay, Sandman) | 6-12 us | Applying its values costs little |
| Reverb | 435 us | Claims and clears its shared `ReverbSc` |
| 12-string | 1278 us | Resets its shared `PitchShifter` |
| Mysterious | 1732 us | Both of the above |

Only the effects that share one buffer and clear it on selection are slow; delays keep their own buffers from startup and are not cleared. Clearing a delay pair (about 1.5 MB) on selection would take several milliseconds, so buffers are not claimed on selection. Set the log level to debug on the test page to see them. Since then every reverb, 12-string, slapback and mod delay has its own buffer, claimed at startup like a delay's, so selecting them sets nothing up either. Measured again on stereo hardware (December 2026): reverb 1 us, 12-string 1 us, Mysterious 11 us, Streets 10 us, slapback 1 us.

## Change boundaries

Add physical hardware behaviour in `Hardware`/`ui`, parameter semantics in `parameters`, and signal processing in `effects`. Keep mode and top-level routing policy in `Perspective` unless deliberately extracting a tested subsystem. Storage, settings, building the configuration, the sound list and the control app's messages are already in `pedal/`: put a change to one of those there, and give a piece a reference to what it uses rather than reaching into `Perspective`. Update the design documents when changing these boundaries.

## Control link and logging

The control link (`core/link/`) is the only writer to the Seed's built-in USB port. Do not call libDaisy's `DaisySeed::Print`/`PrintLine`/`StartLog`: they write to the same port outside the link, and the libDaisy logger blocks once a host has read from it. Log with `perspective::logging::Error/Warn/Info/Debug` instead, from the foreground only.

The link never blocks. It sends nothing until the app sends a valid frame; until then, log messages wait in a 2 KB buffer and later ones are dropped and counted. Transmit data passes through a 4 KB queue and two 512-byte staging buffers, so a buffer is never changed while USB reads it. If a transfer cannot start for 250 ms, or USB is no longer configured, the link discards its queue and waits for the app again. The link's buffers (about 10 KB) are static, in DTCM, rather than in the stack-resident `Perspective`.

On `ENTER_BOOTLOADER` the link calls back into `Perspective`, which sets `switchingEffect_` (input passes through unprocessed), then restarts into the Daisy bootloader with `System::ResetToBootloader(DAISY_INFINITE_TIMEOUT)` once the reply has been sent (50-500 ms).
