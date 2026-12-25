# Recording the SF300

Twelve takes of about a minute each. They show how close the [Boss FZ-2](../../pedals/Fuzzes/Boss%20FZ-2/pedal.txt) here is to a real Behringer SF300, and whether the two pedals are the same circuit. Leave the pedal closed: opening it is only worth it if the takes disagree with the circuit.

## Before you start

- [ ] Run `../PCBstuff/tmp/nam/venv/Scripts/python recordings/SF300/sf300.py make` from the PedalBox folder. It writes `SF300 test file.wav` and `1 volt tone.wav` here.
- [ ] Turn the monitors down. The test file has loud steady tones.
- [ ] Set up the Quad Cortex as for the breadboard: computer, USB, FX loop send, pedal, FX loop return, USB, computer. Nothing else in the preset: no gate, amp or EQ. Send at 0 dB.
- [ ] Set the project to 48 kHz. Record 24 bits, no normalising, no effects on the track.
- [ ] Power the pedal from a regulated 9 V supply, with no battery inside. Write the measured voltage down: ______ V
- [ ] Play `1 volt tone.wav` and measure the send with a multimeter on AC volts. It should read 1.00 V. Write it down: ______ V
- [ ] Set the pedal as for take 05, the loudest. Play the test file and set the return so that it peaks between -12 and -3 dBFS. **Do not touch send or return after that.**

## The takes

Play `SF300 test file.wav` from its start for each one, and keep recording until it ends. Save each take in this folder under exactly this name, as WAV.

Turn knobs fully to their stops where it says min or max. Those are the only positions that can be repeated exactly.

| | File | Mode | Level | Gain | Bass | Treble | What it is for |
|---|---|---|---|---|---|---|---|
| [ ] | `01 cable.wav` | a cable instead of the pedal | | | | | what the loop itself does |
| [ ] | `02 off.wav` | pedal in, switched off | | | | | the bypass buffers |
| [ ] | `03 boost level max.wav` | Boost | max | min | max | max | input and tone stages without the fuzz |
| [ ] | `04 boost level min.wav` | Boost | **min** | min | max | max | **is it an FZ-2?** There Level does nothing in Boost |
| [ ] | `05 boost gain max.wav` | Boost | max | max | max | max | where the op-amps clip |
| [ ] | `06 fuzz1 gain max.wav` | Fuzz 1 | max | max | max | max | |
| [ ] | `07 fuzz1 gain min.wav` | Fuzz 1 | max | min | max | max | the octave, which is clearest here |
| [ ] | `08 fuzz1 tone min.wav` | Fuzz 1 | max | max | min | min | the range of the tone knobs |
| [ ] | `09 fuzz2 gain max.wav` | Fuzz 2 | max | max | max | max | the second fuzz's own filter |
| [ ] | `10 fuzz2 gain min.wav` | Fuzz 2 | max | min | max | max | |
| [ ] | `11 fuzz1 noon.wav` | Fuzz 1 | max | noon | noon | noon | how the knobs turn between their stops |
| [ ] | `12 fuzz1 gain max again.wav` | Fuzz 1 | max | max | max | max | turn every knob away and back first. Shows how well a take repeats |

**Short of time?** 01, 03, 04, 06, 07 and 09 answer most of it.

## Before you unplug

- [ ] Run `../PCBstuff/tmp/nam/venv/Scripts/python recordings/SF300/sf300.py check`. It names every take to record again: missing, clipped, cut short or 16 bits. It also says whether Level works in Boost and how well the same setting repeats.
- [ ] Take a photo of the pedal with its knobs at noon.

## How the result will be read

| If | then |
|---|---|
| Level changes the sound in Boost | the SF300 is not wired like the FZ-2 there |
| Boost fits, the fuzzes do not | first suspect the balance of the octave's two halves. The pedal here has a Balance knob for that |
| everything fits about as well as takes 06 and 12 fit each other | this circuit is as good as the recording can tell |
| one stage is off at every setting | open the SF300 and read the parts around it |

A good fit says the two sound the same at these settings. It cannot prove that every part is the same.

## What is in the test file

56 seconds, 5 V at full scale, which is what the Quad Cortex sends: a click, silence, two sweeps from 20 Hz to 20 kHz at 10 and 100 mV, tones at 640 and 160 Hz from 1 mV to 1 V in steps of 10 dB, six passages of the guitar recording used for the breadboard, and a last click. The 640 Hz tones are the ones [heartfx.net measured](https://heartfx.net/sf300.html) on an SF300 of their own. Quiet tones and notes that die away matter most: the octave's balance shows there.

`check` was tried on twelve made-up takes, played by the Boss FZ-2 here with hiss and delays added, not on a recording yet. The WAV files stay out of git.
