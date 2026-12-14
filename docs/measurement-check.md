# Measurement check

Steps for the owner to measure what the firmware costs on a pedal, on both builds, so the capacity limits in [roadmap.md](../roadmap.md) ("Capacity limits") can be settled: the CPU each effect takes at its most demanding settings, the heap and external RAM it holds, the audio callback's longest run in play, and whether the 70% warning and 85% refusal thresholds (`configlimits.h`) are right. The figures go into [audio and effects](design/audio-and-effects.md), whose table so far is the stereo build's only.

The firmware already measures and logs all of this; nothing here needs a special build. Steps that change the pedal are marked **changes the pedal**.

## What the firmware reports

- **`Cost:` lines** (Debug). At start-up, before audio runs, each effect the configuration builds is timed on 16 blocks of silence, at its defaults and with every parameter at its maximum (an enum at its last option), and the heap and external RAM it claimed are recorded. Logs written before the app connects are lost, so these wait: each time the log level is set to Debug, the pedal logs a summary (`Cost: heap … KB in use, … KB free of 256 KB; effects … KB heap, … KB external RAM`) and one line per effect (`Cost: <type> heap … B, external … KB; … us (…%) at defaults, … us (…%) at maximum`). The percentages are of the 1 ms block.
- **Limits and costs** (DaisyControl's Configuration tab, from `GET_LIMITS` and `GET_COSTS`): the same costs for one instance of each effect type, measured before the configuration is built, and for the configuration's effects, with the heap free and the reserve.
- **`Chain <key>: takes N% of a block`** (warning, at 70% or more) and **`…, over 85%; left out`** (error): logged at start-up for each chain, from the higher of its two timings. They are lost unless the app is connected while the pedal starts (it reconnects by itself after an upload, but may miss the first lines).
- **`Timing:` lines** (Debug), in play: `Timing: <type> Update() … us; callback max … us; block … us` each time a parameter change makes the effect's `Update()` take longer than before (so only when a parameter changes), with the longest audio callback since the sound was selected (it starts again at each sound change); and `Timing: sound switch to <type> … us dry; block … us` for each switch, the time the input passes through dry. Silence can cost less than a real signal (an open gate does more work), so the callback maximum in play is the figure that matters.

## Before starting

- Use DaisyControl v1.1.0 or later (published, or served from its repository) in Chrome or Edge, and a pedal on DaisyFX v1.0.0 or later. Write down for each build: the date, the firmware version the app shows, and the configuration's name and source (built-in or stored).
- Back up the sounds and the configuration (Sounds tab, Back up to file; Configuration tab, Download to file): steps 3 and 4 replace the configuration.
- Have a guitar, or another steady signal, and the pedal's outputs going somewhere you can hear.
- The Log tab's lines can be selected and copied; copy them into a text file after each step rather than writing figures down.

## On each build (stereo first, then amp)

1. Connect, open the Log tab, and set Pedal log level to Debug. Look for: the `Cost:` summary and a line for each effect of the configuration. Copy them. Open the Configuration tab, Limits and costs, and copy the costs per effect type and the heap free figure.
2. Play each sound of the configuration for about ten seconds with the guitar, turning its knobs through their range, then turn one knob a little more before switching to the next. The `Timing: … Update()` line, which carries the callback maximum, is logged only when a parameter changes, and the maximum starts again at each switch: a sound played without turning a knob logs only its switch. Copy the `Timing:` lines. Look for: the largest callback maximum of each sound, against the block (1000 us); and the longest `sound switch … dry`.
3. Heavy chains (**changes the pedal**). On the Configuration tab, Upload from file [configs/examples/load-ladder.json](../configs/examples/load-ladder.json): four chains of primitive effects whose silent timings on the stereo build add up to about 55%, 66%, 73% and 77% of a block, with a sound each (the upload replaces the sounds too). Keep the Log tab open while the pedal restarts. Look for: `Chain load_73: takes N% of a block` and the same for `load_77` (warnings, at 70% or more), and `Building configuration Load ladder: 4 chains` with no error. A chain at 85% or more would be left out, and then the pedal does not use the configuration at all: it logs `… could be built; not used` and goes back to the one stored before, with the sounds invalid (on 2026-12-14 a fifth chain of 89% did this, and so did a top chain of 81% that measured 83% on one boot and 85% on a later one, so the top chain is now further from the limit). If that happens, upload the file again after checking it is this version. Set Debug again and copy the `Cost:` lines: the measured figure of each chain. Then play each sound for about ten seconds with the guitar, with K1 (the motor wah's mix) turned up and turned once more before moving on, and copy the `Timing:` lines: each chain's callback maximum in play. Listen for: clicks, dropouts or a stuck output on `load_77`, and write down any. (Or build a chain of your own in the chain editor: Edit running configuration, then a chain, adding effects until its checks say it may need about 70% of the processor; give it a sound, deleting one if the list is full, as step 5 restores them.)
4. The fullest configuration (**changes the pedal**). Upload one with as many effects as the pedal allows: at least the four reverbs, four 12-strings, four slapbacks and two mod delays the pools hold, and as many delays as fit up to 32. Look for: the upload going through or being refused before anything changes, as the editor's checks said; after the restart, set Debug and copy the `Cost:` summary. Look for: the heap free figure above 32 KB (the reserve below which no more effects are built), and no error that an effect could not claim its buffer.
5. Put the pedal back: Upload from file the configuration from Before starting, and Restore from file the sounds (**changes the pedal**).

## Report

For each build, the copied lines, and in short:

- each effect type's time at defaults and at maximum, heap and external RAM (from step 1), so the table in [audio and effects](design/audio-and-effects.md) can have an amp column;
- the heap in use and free with the built-in configuration (step 1) and the fullest one (step 4);
- each sound's largest callback maximum in play, and the longest dry switch (step 2);
- the heaviest chain: its measured percentage at start-up, its callback maximum in play, and whether it sounded clean (step 3).

What to do with them is decided afterwards: whether the 70% and 85% thresholds stand (a chain measured under 85% whose callback maximum in play nears the block would say they are too high), how large the pools should be, and whether the robustness items in the roadmap (the parameter handoff, buffers allocated in advance) need more headroom than the figures leave.
