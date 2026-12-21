# Hardware smoke checklist

A short, repeatable check by the owner that a pedal's basic functions work: the jacks, bypass, the tuner, knob pickup and what the pedal remembers. Run it on each build after a change to routing, controls or storage, before a release, and on a newly built pedal. It does not measure anything (see the [measurement check](measurement-check.md)) or judge the sound of an effect; the [table of useful checks](design/build-and-validation.md#validation-strategy) lists what else to try after a change in a particular area.

The steps come from the design documents and the code. Steps that store something on the pedal are marked **changes the pedal**.

## Before starting

- A guitar, an amplifier or headphones that can listen to either output, and two spare leads. Keep the volume low.
- Connect [DaisyControl](https://perspective-amplification.github.io/DaisyControl/). Write down the date, the pedal (original, or Daisy Seed 3), the build and the firmware version.
- Back up the sounds (Sounds tab, Back up to file) and note the settings.
- To open the pedal's settings, hold footswitches 1 and 2 together; footswitch 1 leaves and saves them. `E2 Bypass` is Pass (the firmware passes the input through) or True (the relay does).

"Bypass" below is a short press of footswitch 3. The tuner is a hold of footswitch 2, and a press of footswitch 1 leaves it.

## Both builds

On the amp build, listen to the left output with nothing patched, except where a step says otherwise.

| # | Do | Look for |
| --- | --- | --- |
| 1 | Turn the pedal on, with the guitar in the left input | It starts on a sound, and the guitar is heard through its effect |
| 2 | Press footswitch 1 several times, then footswitch 2 | One sound forward or back for each press, wrapping at the ends; no loud click or stuck output |
| 3 | Knob pickup: choose a sound and note a value set by a knob. Turn that knob from well away from the value, slowly, through it. Go to another sound and back, and turn it from the other side, quickly | The value does not move until the knob reaches it, then follows the knob, both ways. DaisyControl's Effect section shows the same |
| 4 | Set `E2 Bypass` to Pass (**changes the pedal**). Bypass, then engage again | The dry guitar, then the effect again |
| 5 | Set `E2 Bypass` to True (**changes the pedal**). Bypass, then engage again | The same, with the relay switching |
| 6 | With the effect engaged, open the tuner, play a string, then leave | The left output is silent and the note shows; leaving returns to the same sound, not the next one |
| 7 | With `E2 Bypass` at Pass, bypass, open the tuner, play, then leave | As step 6; the effect is engaged after leaving |
| 8 | With `E2 Bypass` at True, bypass, open the tuner, play, then leave | As step 7. See the note below |
| 9 | Change a value of a sound and save it, from the sound menu (hold footswitch 1) or DaisyControl's Save current sound (**changes the pedal**). Turn the pedal off (USB and supply), wait ten seconds, and turn it on | The sound list is in the same order, and the sound has the saved value |
| 10 | Set `E2 Btn Start` to Last (**changes the pedal**). Choose a sound other than the first, play for at least five seconds, then stay silent for a few seconds. Turn off and on as in step 9 | It starts on that sound. With `E2 Btn Start` at First, it starts on the first |

**Step 8** may fail in firmware up to this document's date (2026-12-21): from reading the code, entering the tuner ends bypass without releasing the relay (`Perspective::EnterTunerMode()`), so the guitar may still be heard while tuning, and the pedal may stay on the relay after leaving although it shows as engaged. If so, a press of footswitch 3 twice puts it right. Write down which happens.

## Stereo build

| # | Do | Look for |
| --- | --- | --- |
| S1 | Guitar in the left input, nothing in the right. Leads in both outputs; listen to each | Sound from both: the left input stands in for the right |
| S2 | `E2 Bypass` at Pass, and bypassed. Guitar in the right input only, leads in both outputs | Sound from the right output only |
| S3 | As S2, then pull the lead out of the right output and listen to the left | The guitar now comes from the left output, at about half the level: the two sides are averaged when the right output is empty |
| S4 | Open the tuner with leads in both outputs and the guitar in the left input | Both outputs silent |

## Amp build

The right side is a separate path: the right input goes through the cab simulator to the right output, for a DI feed, whatever the left side is doing.

| # | Do | Look for |
| --- | --- | --- |
| A1 | Guitar in the left input only; listen to the right output | Nothing: the left input does not stand in for the right |
| A2 | Guitar in the right input only; listen to the right output, then the left | The guitar on the right, duller for the cab simulator; nothing on the left |
| A3 | As A2, listening to the right output: change sound, bypass with `E2 Bypass` at Pass, and open the tuner | The right output carries on unchanged through all three |
| A4 | As A2: in the settings, turn K3 (`K3 Cab Roll`), K4 (`K4 Cab Pres`) and K5 (`K5 Cab Vol`), then leave the settings (**changes the pedal**) | Once the settings are left, the right output's brightness, presence and level have changed. Set them back |
| A5 | Patch the left output to the right input, guitar in the left input, right output to the amplifier | The current sound, through the cab simulator. The tuner now silences the right output too, as nothing reaches the right input |

What A3 does with `E2 Bypass` at True depends on how the relay is wired, which the firmware does not establish: try it, and write down what is heard.

## Afterwards

Put `E2 Bypass`, `E2 Btn Start` and the cab settings back, take out the patch lead, and restore the sounds from the backup if they changed (**changes the pedal**).

## Report

The date, pedal, build and firmware version, the steps that passed, and for any other what was heard or shown, with the log's last lines. Results go into [roadmap.md](../roadmap.md).
