# Comparing the Echo Dream 2 with your Drömtydning

Seven readings, then twelve takes of about a minute each. They show how close the [Echo Dream 2](../../pedals/Delays%20and%20reverbs/Echo%20Dream%202/pedal.txt) here is to a real one.

## First the voltages

Only this part needs the pedal open. The supply is the largest guess in the circuit, so the first two rows matter most. Multimeter on DC volts, black lead on ground, 9 V from a regulated supply, nothing plugged into the input.

Set **Speed** to its minimum, so that one sweep takes about ten seconds and the meter can follow it, **Depth** and **Delay Time** to their maximum.

| Where | Here | Yours |
|---|---|---|
| The 9 V going in | 9.0 V | |
| R28, the end at C26 (before it) | 15.9 V | |
| R28, the end at C27 (VCC) | 12.5 V | |
| Across C28 (VEE) | 6.2 V | |
| XR2206 pin 2, Waveform on sine: lowest and highest | 1.4 and 9.4 V | |
| R25, the end away from ground, on sine: lowest and highest | 0.3 and 1.9 V | |
| the same on square: lowest and highest | 0.04 and 0.63 V | |
| Seconds for one full sweep | 10 s | |

## Before you record

- [ ] Run `../PCBstuff/tmp/nam/venv/Scripts/python "recordings/Echo Dream 2/echo.py" make` from the PedalBox folder. It writes `Echo test file.wav` and `1 volt tone.wav` here.
- [ ] Turn the monitors down. Take 11 howls.
- [ ] Set up the Quad Cortex: computer, USB, FX loop send, pedal, FX loop return, USB, computer. Nothing else in the preset: no gate, amp or EQ. Send at 0 dB.
- [ ] Set the project to 48 kHz. Record 24 bits, no normalising, no effects on the track.
- [ ] Play `1 volt tone.wav` and measure the send on AC volts. It should read 1.00 V. Write it down: ______ V
- [ ] Set the pedal as for take 07, the loudest. Play the test file and set the return so that it peaks between -12 and -3 dBFS. **Do not touch send or return after that.**

## The takes

Play `Echo test file.wav` from its start for each one, and keep recording until it ends. Wait for old echoes to die away first. Save each take in this folder under exactly this name, as WAV. Min and max are the stops of the knob.

**Loud is at max in every take but 06 and 10.** Waveform is on sine unless it says square. If you left out the footswitches FEED and FZZ, nothing changes: they are never used here.

| | File | Dry | Delay Amount | Delay Time | Feedback | Fuzz | Speed | Depth | What it is for |
|---|---|---|---|---|---|---|---|---|---|
| [ ] | `01 cable.wav` | a cable instead of the pedal | | | | | | | what the loop itself does |
| [ ] | `02 dry.wav` | on | min | min | min | min | min | min | input and mixer |
| [ ] | `03 dry fuzz max.wav` | on | min | min | min | max | min | min | the fuzz alone |
| [ ] | `04 echo time min.wav` | on | max | min | min | min | min | min | **the shortest echo, and its treble** |
| [ ] | `05 echo time max.wav` | on | max | max | min | min | min | min | **the longest echo**, far outside the PT2399's data sheet |
| [ ] | `06 echo noon.wav` | on | noon | noon | noon | noon | min | min | Loud at noon too. How the knobs turn between their stops |
| [ ] | `07 echo fuzz max.wav` | on | max | min | min | max | min | min | echo and dry sound clipping together |
| [ ] | `08 sine fast.wav` | **off** | max | min | min | min | max | max | the sine's speed and depth |
| [ ] | `09 square fast.wav` | **off** | max | min | min | min | max | max | the same on **square** |
| [ ] | `10 sine noon.wav` | **off** | noon | noon | noon | noon | about 4 o'clock | noon | Loud at noon too. The sweep in ordinary use |
| [ ] | `11 runaway.wav` | on | max | min | **max** | min | min | min | how loud it gets by itself |
| [ ] | `12 echo time min again.wav` | on | max | min | min | min | min | min | turn every knob away and back first. Shows how well a take repeats |

**Short of time?** The voltages and 01, 03, 04, 05, 08 and 09 answer most of it.

## Before you unplug

- [ ] Run `../PCBstuff/tmp/nam/venv/Scripts/python "recordings/Echo Dream 2/echo.py" check`. It names every take to record again: missing, clipped, cut short or 16 bits. It also measures the echo times and the sweeps.
- [ ] Take a photo of the pedal's front. The build document does not show where the knobs sit.

`check` was tried on made-up takes, played by the pedal here with hiss and a late start added. That gave the numbers to compare yours with:

| Take | Here |
|---|---|
| 04, 06 and 05 | echo after 37, 237 and 1183 ms |
| 08 | pitch swept by 500 cents both ways, 27.8 times a second |
| 09 | from -70 to +140 cents, 27.8 times a second |

## How the result will be read

| If | then |
|---|---|
| VCC is not 12.5 V | the chips' current here is wrong. That moves the sweep's range and where the fuzz clips |
| only the longest echo is off | the straight line past the data sheet's 342 ms is wrong, and take 05 gives the right one |
| the echoes are brighter or duller at every setting | C13 and C14 beside the chip's memory work differently from its block diagram |
| the speed is off but the depth fits | the Speed pot. A 1M pot may be 20 % off, but at max only R21 counts |

The WAV files stay out of git.
