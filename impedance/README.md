# Guitar impedance, live

Shows what a guitar looks like to a pedal while its knobs are turned: impedance over frequency, volume and tone. It also gives the pickup's four values for the plugin. The hardware is one resistor in a box with three jacks, and an audio interface.

**Nobody has built the box yet.** The program has measured simulated guitars only. On the real Quad Cortex mini it has opened the inputs and outputs, but played nothing but silence. The UMC404HD has not been tried.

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

## Connections

| | From | To |
|---|---|---|
| Guitar | guitar | GUITAR |
| Guitar | INPUT | interface input 1 |
| Tones | interface output 3 | TONE |
| Copy of the tones | interface output 4 | interface input 2 |

- **Quad Cortex or Quad Cortex mini alone:** set USB to dry in its I/O settings, and turn the input gate off. Its preset must not send anything to outputs 3 and 4. It runs at 48 kHz.
- **UMC404HD:** input 1 on INST, input 2 on LINE with its gain at minimum. It runs at 96 kHz.
- Turn the amplifier down: the tones pass through the pedals too. They are at 22 and 34 Hz and above 17 kHz while you play. During calibration and step 4 they cover everything in between.
- Without the fourth cable, use `--copy-input 0`. Then steps 1 to 3 are needed at every start.

## Measuring

Close REAPER, or whatever else uses the interface. From the repository's folder, with the Python of the checks (`../PCBstuff/tmp/nam/venv/Scripts/python`):

```
python impedance/impedance.py
```

1. **Nothing plugged in** the GUITAR jack.
2. **Known resistor:** 10 to 22 kΩ between tip and sleeve of the GUITAR jack. Measure it with a multimeter and type in the value; everything else rests on it.
3. **Guitar at zero:** guitar plugged in, volume at 0.
4. **Guitar full up:** volume and tone at 10, one pickup on, strings muted.
5. **Turn the volume** slowly from 10 to 0 and back. This tells the pot's value.

After that the window follows the guitar, also while it is played. Steps 1 to 3 are kept in `measured/` for the next start. Repeat them after changing a cable or a gain knob, and steps 4 and 5 for another guitar or pickup.

`--sim` starts a simulated guitar with its own knobs in the window. `--list` shows the ASIO devices, `--device "name"` picks one, `--help` shows the rest.

## What to expect

`python impedance/check.py` draws guitars, pots, boxes and interfaces at random and plays the guitars with a real recording. The simulated pickups have losses in their metal parts, and tone pots and capacitors 10 % off. The worst of 24 guitars:

| | Error |
|---|---|
| Impedance, volume and tone at 10 | 0.5 % |
| The plugin's guitar with the four values, 80 Hz to 8 kHz | 0.5 dB |
| Impedance live, 80 Hz to 8 kHz | 0.2 dB typical, below 1.4 dB for 95 of 100 readings |
| Volume knob | 0.4 of 10 |
| Tone knob, volume at 10 | 0.3 of 10 |

- **The tone knob is hidden while the volume is down.** The pot then separates it from the tones. The window says so and keeps the last place it heard, which can be far off.
- **Knob places are on the plugin's scale.** They fit its Volume and Tone, not the numbers on the guitar, as real pots have other tapers.
- **The guitar is assumed to be wired like the plugin's:** one volume, one tone with 22 nF, no treble bleed, not active. Another wiring still gets a correct step 4. Live it shows wrong knobs, or "Not the guitar that was measured".
- **Tones and a fuzz do not mix well.** With the volume halfway, the tones reach up to 30 mV with the UMC404HD and 0.1 V with the Quad Cortex mini. `--level -20` makes them 7 times quieter; the live readings then become unsteady while playing.
- The program does not set the plugin's knobs yet.
