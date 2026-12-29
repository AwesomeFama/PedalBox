# Guitar impedance, live

Shows what a guitar looks like to a pedal while its knobs are turned: impedance over frequency, volume and tone. It also gives the pickup's four values for the plugin. The hardware is one resistor in a box with three jacks, and an audio interface.

**Tried on one guitar so far,** with the circuit below in a cardboard box and a Quad Cortex mini. Calibration and both knobs work quite well there, after calibrating again with the present version. The tone reads 9.6 to 9.9 when it is at 10, which changes the impedance by 0.6 dB at most. All numbers below come from simulated guitars. The UMC404HD has not been tried.

## The box

```
GUITAR tip ────┬──── INPUT tip        to the interface's input 1
               │
             4.7 MΩ
               │
TONE tip ──────┘                      from the interface's output 3

all three sleeves joined
```

- The guitar goes straight through. The resistor takes at most 0.3 dB.
- Use a metal box, joined to the sleeves. Mount the resistor right at the GUITAR and INPUT tips and keep the lead to the TONE jack away from them: 1 pF across the resistor already matters at 20 kHz.
- The box can sit at either end of the guitar's cable. At the interface's end it measures guitar and cable together, which is what a pedal sees.

[`box.html`](box.html) shows a layout of the box in 3D; open it in a browser with an internet connection. It goes further than the circuit above: a small capacitor across the resistor, and a copper-covered wall between INPUT and TONE with a hole for the two. The capacitor has no value yet.

## Connections

| | From | To |
|---|---|---|
| Guitar | guitar | GUITAR |
| Guitar | INPUT | interface input 1 |
| Tones | interface output 3 | TONE |
| Copy of the tones | interface output 4 | interface input 2 |

- **Quad Cortex or Quad Cortex mini alone:** in its I/O settings, under USB, set DRY - WET to `1/2 D - 3/4 W`, so that the computer gets the raw inputs. Use an empty preset: a gate is then not in the way, and nothing but the tones reaches outputs 3 and 4. It runs at 48 kHz.
- **UMC404HD:** input 1 on INST, input 2 on LINE with its gain at minimum. It runs at 96 kHz.
- **Headphones on the Quad Cortex mini:** they can play USB 3/4 too, and then the tones are heard as a loud, high whine that nothing in Pedal Box can filter. In the I/O settings, under USB, set HP SELECT to USB 1/2.
- Turn the amplifier down: the tones pass through the pedals too. They are at 22 and 34 Hz and above 17 kHz while you play. During calibration and step 4 they cover everything in between.
- Without the fourth cable, use `--copy-input 0`. Then steps 1 to 3 are needed at every start.

## Measuring

The program takes the buffer the interface's driver is set to, and shows it at the top of the window. To change it, use the driver's own panel or REAPER; if that stops the sound, the program opens the interface again. With the Quad Cortex mini, REAPER can run at the same time. If the interface does not open, close whatever else uses it. From the repository's folder, with [the packages of the checks](../README.md#checks):

```
python impedance/impedance.py
```

1. **Nothing plugged in** the GUITAR jack.
2. **Known resistor:** 10 to 22 kΩ between tip and sleeve of the GUITAR jack. Measure it with a multimeter and type in the value; everything else rests on it.
3. **Guitar at zero:** guitar plugged in, volume at 0.
4. **Guitar full up:** volume and tone at 10, one pickup on, strings muted.
5. **Turn the volume** slowly from 10 to 0 and back. This tells the pot's value, whether there is a treble bleed, and whether much of the capacitance is inside the guitar, as with a shielded lead to the pickup. The program then works for up to half a minute. If the result does not fit the guitar, the step says so.

After that the window follows the guitar, also while it is played. Steps 1 to 3 and your measured guitars (steps 4, 5 and any extra pickups) are kept in `measured/` for the next start. Type a name in the **Guitar** bar and click **Save** to keep a guitar in the list, then pick it from the dropdown whenever you switch guitars; starting step 4 measures a new guitar without overwriting saved ones. What steps 4 and 5 heard is kept in `measured/` too, in a file ending in `-turn.json`, only to look into a guitar that is read badly. Repeat steps 1 to 3 after changing a cable or a gain knob.

To follow a pickup switch or coil split live, measure one position through steps 4 and 5, then flip to each other switch position and click **Add** in the **Pickups** box (6 seconds each; step 5 is shared; double-click a pickup to rename it). While the volume is near 10, the program detects which position is selected and updates Pedal Box automatically; while the volume is turned down, it holds the last pickup until the volume comes back up.

`--sim` starts a simulated guitar with its own knobs in the window. `--list` shows the ASIO devices, `--device "name"` picks one, `--help` shows the rest.

## What to expect

`python impedance/check.py 24` draws guitars, pots, boxes and interfaces at random and plays the guitars with a real recording. The simulated pickups have losses in their metal parts, and tone pots and capacitors 10 % off. Half of them have a treble bleed, and half have 200 or 600 pF inside the guitar. The worst of 24 guitars, without the cases with a bleed that are named below:

| | Error |
|---|---|
| Impedance, volume and tone at 10 | 0.8 % |
| The plugin's guitar with the four values, 80 Hz to 8 kHz | 0.5 dB |
| Impedance live, 80 Hz to 8 kHz | 0.5 dB typical; below 1.4 dB for 95 of 100 readings |
| Volume knob, at rest | 0.8 of 10 |
| Volume knob, in a quick turn | 1.4 of 10 |
| Volume knob, held at 0 | 0.0 of 10 |
| Tone knob, volume at 10 | 0.4 of 10 |
| Tone knob left at 10 while the volume is turned down and up | 1.0 of 10 |

- **The tone knob is hidden while the volume is down.** The pot then separates it from the tones. The window says so and keeps the last place it heard, which can be far off.
- **Knob places are on the plugin's scale.** They fit its Volume and Tone, not the numbers on the guitar, as real pots have other tapers.
- **"Full up from" says which readings count as 10**, for each knob. The small line above it shows what was heard. A real 10 of the tone knob is often heard as 9.6 to 9.9, because its last part hardly changes what the tones meet. It hardly changes the sound either, so 9.5 is a safe start. The volume is different: into a fuzz, 9.9 instead of 10 takes up to 5 to 7 dB off the highs. The tones hear that well, so it starts at 9.95. If your volume at its stop is heard as less, set it just below what is heard; a volume you turn down by that little then counts as 10 too. Readings a bit below the setting are raised a little, so nothing jumps. The settings are kept for the next start.
- **The guitar is assumed to be wired like the plugin's:** one volume, one tone with 22 nF, not active. A treble bleed and capacitance inside the guitar are found in step 5. Another wiring still gets a correct step 4. Live it shows wrong knobs, or "Not the guitar that was measured".
- **With a treble bleed, a tone that is turned down can upset the volume.** With the tone at 10 the volume is followed as without one. With the tone down, the volume can be read wrong while you play or when it is down too. Pedal Box is told the knobs but not the bleed, so with the volume down it sounds as if there were none.
- **Pedal Box is not told about capacitance inside the guitar.** It takes all of it for the cable's. With 200 to 600 pF inside, it can be up to 8 dB off with the knobs turned down.
- **Tones and a real fuzz do not mix.** With the volume halfway, the tones reach up to 30 mV with the UMC404HD and 0.1 V with the Quad Cortex mini. Pedal Box filters them out; a real pedal or a capture cannot. `--level -20` makes them 7 times quieter; the live readings then become unsteady while playing.

## With Pedal Box

```
python impedance/impedance.py --link
```

Every open Pedal Box on the same computer then takes the guitar from here, if its Pickup is not Off. It uses the pickup's values, the volume and the tone, and it leaves out what the box and the interface already load the guitar with. It removes the tones and is silent during steps 1 to 4. When the program closes or stops answering, Pedal Box goes back to its own settings. The [main README](../README.md) says what to expect.

- **Interface:** Pedal Box and this program need the signal at the same time. The Quad Cortex mini's driver allows that. Many others do not, so test it first. With two interfaces, measure with one and play through the other; the guitar's signal then has to reach both, and each input loads it.
- **Recordings keep the tones:** a guitar recorded while this program ran has them in it. Pedal Box recognizes and removes them, also in a render or with this program closed, if its Pickup is not Off. The first 0.05 seconds of each clip get through. Other plugins do not remove them. A recording made at 88.2 kHz or more has to be played at such a rate too.
- **Trying it without the box:** `--sim --link` sends a simulated guitar with its own knobs. Turn them and watch Volume and Tone in Pedal Box.
- [`link.py`](link.py) is the sending side: 112 bytes of shared memory called `Local\PedalBoxGuitar`.
