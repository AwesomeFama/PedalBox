# CD4046 oscillator

Measures the oscillator of a CD4046 on a breadboard and writes the `.model` line for it, so that Track, the drop and the glide of the [Flock](../README.md#flock) no longer rest on a data sheet. It takes a multimeter that reads volts and ohms. The pitch is heard through the audio interface.

**Nobody has done this with a real chip yet.** The program has measured simulated chips only. Windows accepts its settings for the Quad Cortex mini, but it has not listened to it.

## Parts

- **CD4046BE**, the 16-pin chip that fits a breadboard. Not a 74HC4046, which is not made for 9 V. Chips differ, so two or three from different makers tell more than one.
- 100 nF film capacitor, 5 % or better. Its error ends up in the result, as the multimeter cannot measure it. A second 100 nF, any kind, for the supply.
- Resistors: about 100 Ω, 1 k, 3.3 k and 10 k for R1, and 100 k and 4.7 k for the output.
- A linear 10 k pot, and a 10 µF capacitor.
- A fresh 9 V battery (at least 8.5 V), or a pedal supply of 9 V.
- A jack for the cable to the interface.

## Wiring

Pin 1 is at the notch, on the left. The pins run down the left side to 8 and up the right side from 9 to 16.

| Pin | Goes to |
|---|---|
| 16 | +9 V |
| 8 | ground |
| 16 to 8 | the 100 nF for the supply, close to the chip |
| 3, 5, 14 | ground |
| 6 to 7 | the 100 nF film capacitor |
| 11 | R1, its other end to ground |
| 9 | the middle leg of the pot; its outer legs to +9 V and ground |
| 9 to 8 | the 10 µF, plus at pin 9 |
| 4 | 100 k to the tip of the jack |
| 1, 2, 10, 12, 13, 15 | nothing |

4.7 k from the tip of the jack to ground, and the jack's sleeve to ground.

- **Never connect pin 4 to the interface directly.** It swings the full 9 V. The two resistors turn that into 0.4 V, about as loud as a guitar. Check them before plugging in the cable.
- Take the battery off before changing R1 or the chip.

## Measuring

From the repository's folder, with [the packages of the checks](../README.md#checks):

```
python cd4046/cd4046.py measure TI-1 --device "mini (1+2)"
```

`TI-1` is a name for the chip. `list` instead of `measure TI-1` shows the inputs, and `--device` takes any part of a name that only one of them has. On the Quad Cortex mini use input 1, an empty preset, and `1/2 D - 3/4 W` for DRY - WET in the I/O settings under USB.

The program asks for everything in turn: 22 readings with four resistors. For each one:

1. Black lead on ground, meter on DC volts. Turn the pot until pin 9 has about the voltage asked for, and type in what the meter really shows.
2. Red lead on pin 11. Type that in too. Use the most sensitive range that shows it.
3. Take the red lead off and press Enter. The program listens for 2 seconds, or 12 more if the pitch is very low.

Measure each R1 with the ohms range before it goes into the breadboard. The program works out the current from it, so the meter's current range is not needed.

- "Hardly any signal": wrong input, or no oscillation. Look at the wiring of pins 5, 6, 7 and 11 first.
- At 2 V and below some chips stop or get too slow to hear. Leave such a reading out with `s`.
- Every reading is saved at once in `measured/`. After a stop, the same command goes on where it was. To start over, use another name.

## The result

```
python cd4046/cd4046.py fit TI-1
```

This prints each reading beside what the Flock's present oscillator and the new one would do, and then the new line. Several names also give the middle of those chips.

- **Put the line into** `pedals/Fuzzes/Flock/pedal.txt` in place of the `.model oscillator` line.
- **`RPIN` in the same file** then becomes the lowest resistance of a 10 k pot turned to its end, between the middle leg and that end. The 1 k there now is a guess.
- A project saved in REAPER keeps its own copy of the pedal, so load the Flock again there.

## How exact it should be

`python cd4046/cd4046.py check` measures 20 random chips with a random multimeter (0.5 % off, plus a digit) and compares the fit with the true chip for R1 from 1 to 11 k. Above 40 Hz the middle chip is off by about 4 % at worst and the worst of them by about 5 %. The data sheet's oscillator is off by 12 to 380 % on the same chips. Those chips follow the same kind of formula as the plugin. A real one may bend differently, and then `fit` shows it as a large error.

To try the program without a chip, use `measure demo --sim` and then `fit demo`.
