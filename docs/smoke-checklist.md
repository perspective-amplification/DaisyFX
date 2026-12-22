# Hardware smoke checklist

A short, repeatable check by the owner that a pedal's basic functions work: the jacks, bypass, the tuner, knob pickup and what the pedal remembers. Run it on each build after a change to routing, controls or storage, before a release, and on a newly built pedal. It does not measure anything (see the [measurement check](measurement-check.md)) or judge the sound of an effect; the [table of useful checks](design/build-and-validation.md#validation-strategy) lists what else to try after a change in a particular area.

The steps come from the design documents and the code. Steps that store something on the pedal are marked **changes the pedal**.

## Before starting

- A guitar, an amplifier or headphones that can listen to either output, and two spare leads. Keep the volume low.
- Connect [DaisyControl](https://perspective-amplification.github.io/DaisyControl/). Write down the date, the pedal (original, or Daisy Seed 3), the build and the firmware version.
- Back up the sounds (Sounds tab, Back up to file) and note the settings.
- To open the pedal's settings, hold footswitches 1 and 2 together; holding footswitch 1 leaves and saves them. Turn E1 to select a setting, push E1 to start editing it, turn E2 to change it and push E1 to finish. `Bypass Type` is Pass (the firmware passes the input through) or True (the relay does).

"Bypass" below is a short press of footswitch 3. The tuner is a hold of footswitch 2, and a hold of footswitch 1 leaves it. A hold is about a second; up to v1.2.0 a short press of footswitch 1 left the tuner and the settings.

## Both builds

On the amp build, listen to the left output with nothing patched, except where a step says otherwise.

| # | Do | Look for |
| --- | --- | --- |
| 1 | Turn the pedal on, with the guitar in the left input | It starts on a sound, and the guitar is heard through its effect |
| 2 | Press footswitch 1 several times, then footswitch 2 | One sound forward or back for each press, wrapping at the ends; no loud click or stuck output |
| 3 | Knob pickup: choose a sound and note a value set by a knob. Turn that knob from well away from the value, slowly, through it. Go to another sound and back, and turn it from the other side, quickly | The value does not move until the knob reaches it, then follows the knob, both ways. DaisyControl's Effect section shows the same |
| 4 | Set `Bypass Type` to Pass (**changes the pedal**). Bypass, then engage again | The dry guitar, then the effect again |
| 5 | Set `Bypass Type` to True (**changes the pedal**). Bypass, then engage again | The same, with the relay switching |
| 6 | With the effect engaged, open the tuner, play a string, then leave | The left output is silent and the note shows; leaving returns to the same sound, not the next one |
| 7 | With `Bypass Type` at Pass, bypass, open the tuner, play, then leave. Engage the effect again | As step 6, but leaving returns to bypass: the dry guitar, and `BP` on the display |
| 8 | With `Bypass Type` at True, bypass, open the tuner, play, then leave. Engage the effect again | As step 7, the relay releasing as the tuner opens and switching back as it closes. See the note below |
| 9 | Change a value of a sound and save it, from the sound menu (hold footswitch 1) or DaisyControl's Save current sound (**changes the pedal**). Turn the pedal off (USB and supply), wait ten seconds, and turn it on | The sound list is in the same order, and the sound has the saved value |
| 10 | Set `Start On` to Last (**changes the pedal**). Choose a sound other than the first, play for at least five seconds, then stay silent for a few seconds. Turn off and on as in step 9 | It starts on that sound. With `Start On` at First, it starts on the first |
| 11 | With DaisyControl connected and its Settings and firmware tab open, open the pedal's settings. Turn E1 through every setting; edit one with E2; change another in the app; turn K1 through the metronome level (**changes the pedal**). Leave, and set them back | The app marks the setting selected on the pedal. Each change shows on the other side at once, and is still there after leaving |
| 12 | Watch the display while changing sound, turning E1 through the parameters, pushing E1 to edit and back, opening and closing the sound menu (hold footswitch 1), the settings and the tuner, and going between a sound with a scroll bar and one without | Every row, the status line and the scroll bar are right each time, with nothing left over from the screen before |
| 13 | Open the tuner. Play strings of different notes, bend one slowly sharp and flat, let it die away, then leave. Open it again | The note and the bar follow without lag, with nothing left over from the note or bar before; the bar turns orange when sharp and the bottom line dims with no note; it opens clean the second time |
| 14 | In the tuner, then the settings, then the sound menu: tap footswitch 1, then hold it, and let go | The tap does nothing; the hold leaves after about a second, to the same sound, and letting go does nothing more |
| 15 | On Delay, select `Time` with E1 and push E2, so that it shows `Tempo`. Tap footswitch 4 in time, then hold it for the metronome, then hold it again | The tempo LED flashes on the beat and follows the taps; the click is heard only while `Met` is on the display. On the amp build neither worked up to v1.5.0 |

These steps are for firmware with protocol version 19 or later (DaisyControl's firmware details show it). Before it, the settings menu had `E2 Bypass` on encoder 2 and `E2 Btn Start` on its push.

**Step 8** fails before protocol version 19 (seen on a pedal by the owner, 2026-12-21): the relay stays on when the tuner opens, so the tuner gets no signal and does not work, and leaving it cancels bypass. A press of footswitch 3 twice puts the relay right. Version 19 releases the relay while the tuner is open and returns to bypass on leaving: seen working on both builds (the owner, 2026-12-21, with v1.1.0-19-gde846bf).

## Stereo build

| # | Do | Look for |
| --- | --- | --- |
| S1 | Guitar in the left input, nothing in the right. Leads in both outputs; listen to each | Sound from both: the left input stands in for the right |
| S2 | `Bypass Type` at Pass, and bypassed. Guitar in the right input only, leads in both outputs | Sound from the right output only |
| S3 | As S2, then pull the lead out of the right output and listen to the left | The guitar now comes from the left output, at about half the level: the two sides are averaged when the right output is empty |
| S4 | Open the tuner with leads in both outputs and the guitar in the left input | Both outputs silent |

## Amp build

The right side is a separate path: the right input goes through the cab simulator to the right output, for a DI feed, whatever the left side is doing.

| # | Do | Look for |
| --- | --- | --- |
| A1 | Guitar in the left input only; listen to the right output | Nothing: the left input does not stand in for the right |
| A2 | Guitar in the right input only; listen to the right output, then the left | The guitar on the right, duller for the cab simulator; nothing on the left |
| A3 | As A2, listening to the right output: change sound, bypass with `Bypass Type` at Pass, and open the tuner | The right output carries on unchanged through all three |
| A4 | As A2: in the settings, turn K3 (`K3 Cab Roll`), K4 (`K4 Cab Pres`) and K5 (`K5 Cab Vol`), then leave the settings (**changes the pedal**) | The right output's brightness, presence and level change as each knob turns, once it has reached the setting's value. Set them back |
| A4a | As A2, with an impulse response stored in slot 1 (protocol version 23): in the settings, turn `Cab` from `Filter` to `IR 1`, then `IR 2` (empty), then back (**changes the pedal**) | `IR 1` changes the sound and `IR 2` is as `Filter`, with no click. With `IR 1`, K5 still changes the level; K3 and K4 do nothing |
| A5 | Patch the left output to the right input, guitar in the left input, right output to the amplifier | The current sound, through the cab simulator. The tuner now silences the right output too, as nothing reaches the right input |

What A3 does with `Bypass Type` at True depends on how the relay is wired, which the firmware does not establish: try it, and write down what is heard.

## Afterwards

Put `Bypass Type`, `Start On` and the cab settings back, take out the patch lead, and restore the sounds from the backup if they changed (**changes the pedal**).

## Report

The date, pedal, build and firmware version, the steps that passed, and for any other what was heard or shown, with the log's last lines. Results go into [roadmap.md](../roadmap.md).
