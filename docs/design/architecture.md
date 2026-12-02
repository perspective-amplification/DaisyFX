# Architecture and execution

## Scope and module boundaries

Perspective runs on Daisy Seed using libDaisy, DaisySP (including LGPL components), CMSIS headers and DaisySeedGFX2. It selects one top-level effect at a time; compound effects provide predefined multi-effect arrangements. There is no general user-editable routing graph in the current application.

| Module | Responsibility |
| --- | --- |
| `application.cpp` | Creates a stack-resident `Perspective`, then calls `Init()` and the non-returning `Exec()` |
| `Perspective : UI` | Owns hardware and preset bank; coordinates effect selection, audio routing, settings, mode transitions and flash persistence |
| `Hardware : DaisySeed` | Initializes board, ADC, GPIO and graphics; polls controls and jack sense; exposes display and relay operations |
| `UI` / `UIEventHandler` | Owns listeners and event queue; dispatches callbacks filtered by type, source and/or index |
| `Effect`, `TempoEffect`, `CompoundEffect` | DSP contracts, shared timing features and child effect composition |
| `EffectParameter` subclasses | Values, ranges, formatting, stepping and physical control bindings |
| `PresetBank` | Fixed-capacity in-memory preset data; no hardware access |

## Startup

`Perspective` construction creates global settings parameters and assigns the global callback bridge `g_perspective`. `Init()` initializes hardware, populates and initializes the factory effect vector, creates the separate tuner and optional amp cab simulator, installs effect display callbacks and selects effect zero. It then loads flash presets (or seeds defaults), registers UI listeners and starts audio.

`Hardware::Init()` initializes Daisy Seed with boost enabled, logging, graphics and controls, then waits one second. ADC starts during control initialization. The application does not explicitly set sample rate or block size: the vendored Daisy Seed configuration supplies 48 kHz and 48 samples per block (a nominal 1 ms audio callback interval).

## Execution contexts

| Context | Work |
| --- | --- |
| Foreground `Exec()` | Poll controls, drain events, service deferred preset saves, update expression volume |
| Tuner foreground branch | Raw switch-1 exit polling and display updates every 100 ms; ordinary controls/event dispatch are skipped |
| Audio callback | Route buffers, run selected DSP/tuner/cab processing, apply mono fold-down and expression gain, set LED brightness targets |

There is no RTOS task model in the application. `Hardware::ProcessControls()` is called directly from the foreground loop, rather than a configured 1 kHz timer. Dividers count loop iterations; display and other foreground work affect effective control polling frequency. Values passed to control initialization use the nominal `UPDATE_RATE` of 1000 Hz.

The event handler protects queue push/pop/size operations using `ScopedIrqBlocker`. Current control producers run in the foreground, though the API also supports interrupt callers. The queue is a dynamically allocated `std::queue`, without an explicit capacity or overflow policy; protection does not make allocation bounded or suitable for a hard real-time producer.

## Ownership and shared state

`Perspective` retains raw pointers to the startup-created effect collection, settings parameters, tuner and optional cab simulator. Its destructor is empty; these objects have firmware lifetime in the current non-returning program. This is not a general reusable ownership scheme for repeated startup/shutdown.

`Effect` owns and deletes parameter pointers added to its vector. `CompoundEffect` owns/deletes children and temporary buffers. Compound top-level parameters are separate objects whose values are copied into child parameters by `Update()`.

Foreground listeners write parameter values and call DSP `Update()` while the audio callback uses the same objects. Effect transitions set a plain `switchingEffect_` flag around lifecycle changes. This is a routing convention, not a formally synchronized handoff: it does not establish atomic multi-field updates or wait for an in-flight callback. Concurrency hardening is proposed in the roadmap.

## Change boundaries

Add physical hardware behaviour in `Hardware`/`ui`, parameter semantics in `parameters`, and signal processing in `effects`. Keep mode and top-level routing policy in `Perspective` unless deliberately extracting a tested subsystem. Update the design documents when changing these boundaries.
