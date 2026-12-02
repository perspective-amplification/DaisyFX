# Perspective roadmap

Placeholder for agreed development priorities. The items below are suggestions from the 9 November 2026 source review, not approved work or scheduled commitments. The current pedal is functional; preserve its sounds and controls while addressing specific needs.

## Suggested first priorities

- [ ] Establish a repeatable hardware smoke checklist for both platforms, including jack normalization, independent amp DI, preset restore and macro pickup.
- [ ] Verify physical encoder-button labels against `controls.h` and the switch array. Reconcile the index discrepancy and stale comments only after confirming wiring.
- [ ] Check tuner entry from true bypass on hardware, including relay state and expected mute behaviour.
- [ ] Harden preset reads/writes: validate counts, identifiers, finite/ranged values and strings; add sector-fit assertions, error reporting and readback/CRC checks.
- [ ] Define stable effect/parameter identifiers and per-effect schema versions before changing saved layouts. Decide whether existing presets need migration or deliberate reset.
- [ ] Add interruption-safe persistence (for example two reserved sectors with sequence numbers and commit validation), with a deliberate flash reservation and wear policy.

## Real-time and maintainability work

- [ ] Define a foreground-to-audio parameter/state handoff with bounded updates; measure and address concurrent coefficient/lifecycle changes.
- [ ] Measure worst-case callback time and memory use per effect/compound for both builds. Record headroom rather than assuming every registered chain is affordable.
- [ ] Preallocate compound buffers for an explicit maximum block size; define behaviour when that maximum is exceeded.
- [ ] Measure/control input polling cadence independently of display work. Consider a bounded event queue if interrupt producers or greater foreground latency are introduced.
- [ ] Document SDRAM pool capacity versus all startup instances, and make resource exhaustion visible.
- [ ] Introduce focused host tests for parameter curves/quantization, preset serialization and mode logic, plus dual-platform build automation.
- [ ] Check the README and VS Code dependency tasks with current implementation and deployment rules.
- [ ] Extract storage and control/mode coordination from `Perspective` incrementally if ongoing work makes the class difficult to change safely.

## Possible musical features

- [ ] Persist selected global settings separately from effect presets; decide desired startup behaviour and write frequency.
- [ ] Make expression calibration configurable for different pedals.
- [ ] Explore user-defined effect chains only after defining CPU/SDRAM budgets, stereo contracts and a versioned preset schema.
- [ ] Consider spillover/crossfades when switching effects, accounting for retained buffers, concurrent DSP cost and preset semantics.
- [ ] Consider MIDI tempo/program changes or external preset management if useful to the playing workflow; these are not current capabilities.

## Decisions to make with the owner

Which hardware/build variant is the main development target? How valuable is compatibility with existing saved presets? Which changes would improve actual playing most? What test hardware is available for repeatable audio and persistence checks?
