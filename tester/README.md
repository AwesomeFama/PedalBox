# Component tester

Measures a transistor, JFET or diode and writes the `.model` line for it, fitted with the same formulas as the plugin. An Arduino Nano sets three voltages, picks the sense resistors and reads the currents; `tester.py` on the PC does the rest.

**Nobody has built it yet.** The program and the sketch have run against a simulated board only, and the sketch compiles for the Nano and the Uno but has not run on one.

| It measures | Range |
|---|---|
| NPN and PNP | about 5 µA to 5–6 mA of collector current, 0.1 to 7 V, leakage, reverse gain |
| N and P channel JFETs | cut-off up to about 5 V, up to about 6 mA at low drain voltage, 0.05 to 8 V |
| Diodes | 10 nA to about 5.5 mA forward (4 mA for germanium), up to 8 V in reverse |

**Use R2 wiring, firmware and a fresh calibration together.** Fixed resistors limit current even if a relay sticks. Each milliamp on C uses 1.5 V of the available drive, so the top current and top voltage cannot be reached together. The software records the voltages and currents actually reached. See [limits and assumptions](board/README.md#current-and-power-limits).

The tester does not measure capacitances, tubes, op-amps or CD chips. An op-amp or CD part needs a board of its own.

This guide builds it by hand on stripboard. [The tester board](board/README.md) is the same circuit for assembly at JLCPCB, with sockets for such add-ons, and is still being designed.

## Try it without the board

From the repository's folder, with the Python of the checks (`../PCBstuff/tmp/nam/venv/Scripts/python`):

```
python build.py tester
python tester/tester.py calibrate --sim
python tester/tester.py pnp demo --sim --like germanium
python tester/tester.py fit demo --sim --like germanium
```

The simulated part is the model named by `--like`, so the fit should give it back. The picture ends up in `out/tester-sim/`.

## Parts

Prices include VAT and were read on 2026-12-24 and 25. Look at stock before ordering: some were low.

| Part | Number | Price for all | Where |
|---|---|---|---|
| Arduino Nano or Uno, 5 V | 1 | 99 kr | [compatible, USB-C](https://www.electrokit.com/nano-usb-c-with-headers-kompatibel) |
| ADS1115 module | 2 | 298 kr | [Electrokit](https://www.electrokit.com/ads1115-16-bit-adc-4ch-med-16x-pga) |
| MCP4728 module | 1 | 129 kr | [Electrokit](https://www.electrokit.com/da-omvandlare-4-kan-12-bit-i2c-qwiic) |
| LMC6484IN, DIP-14 | 2 | 139.50 kr | [DigiKey](https://www.digikey.se/en/products/detail/texas-instruments/LMC6484IN-NOPB/164521) |
| Reed relay, 5 V, 500 Ω coil, one contact | 4 | 152 kr | [Electrokit](https://www.electrokit.com/reedrela-sip-4-5v-0.5a) |
| 10k 0.1 % resistor, 7 for the board and 1 to calibrate with | 8 | | DigiKey, YAGEO MFP-25BRD52-10K |
| 15k 0.1 % resistor | 6 | about €0.55 each | DigiKey, YAGEO MFP-25BRD52-15K |
| NTC thermistor on leads, 10k at 25 °C, B 3950, 1 % | 1 | 4.50 kr | [Electrokit](https://www.electrokit.com/ntc-termistor-10kohm-3950k-med-kabel) |
| Its connector, JST XH with 2 pins | 1 | 7.30 kr | [Electrokit](https://www.electrokit.com/stiftlist-xh-2-pol-2.5mm) |
| Plug for it, on 140 mm of wire | 1 | 12.50 kr | [Electrokit](https://www.electrokit.com/batterisladd-jst-xh-2-pol-140mm) |
| 1 % metal film, 1M ×2, 100k ×5, 33k ×2, 15k ×3, 10k ×9, 1.5k ¼ W ×1, 47 Ω ×1 | 23 | | |
| Capacitors, 100p ×3, 10n ×7, 100n ×3, 100µ 25 V ×1 | 14 | | |
| 1N4148 ×4, 1N5819 ×1 | 5 | | |
| SA12A, a clamp for the 12 V | 1 | | |
| Five-hole socket strip, two DIP-14 sockets, stripboard, wire | | | |
| 12 V **regulated** supply, 100 mA or more | 1 | | |

The parts with a price come to about 900 kr without shipping.

- **The supply must be regulated.** The LMC6484 breaks above 16 V, and an unregulated 12 V adapter can give more than that when it has little to do. The tester measures the supply and refuses to work above 13 V or below 10.8 V behind the 1N5819. The SA12A holds back short peaks, not a wrong adapter.
- Use a regulated 12 V supply within ±5 % for the current limits below. Keep the two emitter dividers separate all the way from E to their respective ADC inputs.

## Wiring

![Wiring](wiring.svg)

| Nano | Goes to |
|---|---|
| 5V, GND | all three modules; GND also to the 12 V supply's minus |
| A4, A5 | SDA, SCL of all three modules |
| D2, D3 | K1 selects 10k, K2 bypasses the parallel network. Always leave 1.5k in series with C |
| D4, D5 | K3 selects 100k, K4 bypasses the parallel network. Always leave 33k in series with B |
| D6 | LDAC of the MCP4728 |
| A0 | the 12 V behind the 1N5819, through 100k, with 33k and 100n to ground |
| A1 | output D of the MCP4728, which A0 is compared with |

- Keep the wires from the 1M resistors to C, B and the followers short and the board around them clean. A fingerprint of flux there is a leak.
- The socket is a row of five holes, C B E C B, so that [any order of legs fits](#measure). Join the two C holes and the two B holes with short wires, and write the letters beside them.
- The two 100p at the socket belong right at its pins, and the 10k in front of pins 3 and 5 of IC2 right at IC2. Those two protect it from what comes in through the socket.
- Keep the 12 V and ground wires a few millimetres away from C, B and the 1M resistors.
- The modules need pull-up resistors on SDA and SCL. Most have them; if a module does not answer, put 4.7k from each line to 5 V.
- Solder the NTC to the wires of the plug, either way round, and cover both joints. Its leads must be long and soft enough to reach a part in any of the holes. No bare metal may show: the can of many old transistors is connected to one of its legs.

## First start

1. Put `firmware/firmware.ino` on the Nano with the Arduino IDE. It needs no libraries, only *Arduino AVR Boards* 1.8.3 or later in the Boards Manager.
2. Leave IC1 and IC2 out of their sockets. Plug in USB, then 12 V. Pin 4 of both sockets should have about 11.7 V, and pin 11 should be ground.
3. `python -m pip install pyserial`, once. Then `python tester/tester.py check`: it measures the supply and says whether IC1 and IC2 can go in.
4. Unplug both, put IC1 and IC2 in, and plug in USB first, then 12 V.
5. `python tester/tester.py check` again, with an empty socket. It names the part of the circuit to look at if something is off.
6. `python tester/tester.py calibrate`. It asks for an empty socket, then a wire link across C, B and E, then the 10k 0.1 % resistor from C to E and from B to E. If you have measured that resistor yourself, add for example `--ref 10003`. With the socket empty it also measures what leaks from pin to pin, which is then taken off every reading. Below 100 MΩ it stops: clean the board. It does the same for what leaks from C or B to ground or to 12 V, and says so below 1 GΩ. This leakage follows the humidity, so calibrate again on the day you measure leakage.
7. Optionally add `--ref-c 23.2` to calibration, substituting a trusted thermometer reading after the NTC and thermometer have settled together. This stores a one-point offset.
8. Verify the [first-board checks](board/README.md#first-board-checks) and measure a known part such as a 2N3904 before trying a scarce one.

Add `--port COM5` if the PC has more than one serial port.

## Measure

| Part | C | B | E |
|---|---|---|---|
| NPN, PNP | collector | base | emitter |
| JFET | drain | gate | source |
| Diode | anode | empty | cathode, the end with the band |

The socket has five holes in a row: **C B E C B**. Look up the order of the legs in the part's data sheet and use the three neighbouring holes that match, turning the part round if needed:

| Order of the legs | Holes | JFET, in the first order |
|---|---|---|
| C B E or E B C | 1, 2, 3 | drain, gate, source |
| B E C or C E B | 2, 3, 4 | gate, source, drain |
| E C B or B C E | 3, 4, 5 | source, drain, gate |

A diode goes from hole 1 or 4 to hole 3.

**Press the NTC against the part.** Slide a short piece of soft sleeve over both, or hold them together with a bit of foam and a small clip. The clip must not be metal where it can touch a leg. Then wait a minute, so that both have the same temperature. If the NTC is unplugged, the tester says so and does not measure.

```
python tester/tester.py pnp AC128-1
python tester/tester.py fit AC128-1 --like germanium
```

The first line finds out what is in the socket, then measures it and pauses between points to reduce heating. The second prints the `.model` line, the gain and the leakage apart from each other, how far the present model and the new one are from the measured points, and saves a picture of both.

**What it checks before every part.** That the 12 V is neither too low nor too high, that neighbouring ranges of C and of B read the same current through the part, and that the wire from CAL is out. A relay that has stopped closing or opening is named, and the part is not measured. A part that conducts too little for one of the ranges cannot check it: a white LED, a Darlington's base, and the highest resistance on the C of a JFET that passes several milliamperes. The tester then says which relays it did not check.

**What it finds out first.** NPN or PNP, N or P channel, germanium or silicon, and which leg is where. The part gets at most 1 V, 1 mA and 1 mW for this, or 1.8 V if nothing conducts between base and emitter, and 3 V for a diode that does not conduct at 1 V, such as an LED. The sweep does not start if the type is not the one you named, a leg is in the wrong hole or the part is shorted. For a transistor it compares the gain with collector and emitter exchanged and stops if they are clearly the wrong way round. If the two gains are close it says so and measures the part as it is. It cannot tell a JFET's drain from its source.

**Two temperatures.** Gain and leakage are printed as measured, at the temperature of the part, and calculated for 27 °C with a usual temperature law. The law is a guess about your part and can put the leakage several per cent off, more the further from 27 °C you measure. The first `.model` line is for 27 °C. A second one, marked "NOT for 27 C", plays the part as it was when measured, without that guess. JFETs have only one line, for the temperature they were measured at.

- Germanium gets a germanium temperature conversion and a 4.5 mA, 7 mW sweep budget. If the tester is not sure which it is, it asks for `--ge` or `--si`. If you give one of them and the part is clearly the other, it stops. For germanium transistors and diodes the tester also repeats a 1 V leakage measurement outside the fit. A change exceeding both 5 % and 3 nA, or a temperature span over 0.5 °C, flags the file. Let the part cool and repeat if warned.
- `--max-v 4` limits what a diode gets in reverse, from 1 to 9.5 V, also while the tester finds out what it is. Without it an LED gets 5 V and any other diode 8 V. If nothing conducts within the limit, the tester cannot tell which way round the diode is and does not measure it: a red LED needs about 2 V and a blue or white one 3 V.
- `--like` names the model a pedal uses now. The capacitances and everything else the tester cannot see come from it.
- The printed line is read back and compared with the measured points: that is "the new line: off by". Above 5 % of the current or 10 mV, or if a value went as far as the search allows, there is no line. `--anyway` prints it.
- `VAR` and `IKR` are not measured. If the model given with `--like` has them, they stay, and the other values are fitted round them.
- `--from 5u --to 500u` fits only those collector currents, when a pedal works in a small range and one line cannot fit all of it.
- Several names after `fit` also give the middle of them. One part does not speak for its type: measure five if you have them.
- `R_…_leak` in the output is a resistor to put beside the part in the pedal, for leakage that grows with the voltage.
- Do not hold germanium parts in your fingers just before measuring; wait a minute. Keep glass diodes in the dark, since light makes current in them.

Measurements are kept in `measured/`, the calibration in `calibration.json`.

## How exact it should be

Known parts on 12 simulated boards, each with its own errors in resistors, amplifiers and converters, plus leakage, noise, hum and self-heating. Worst board, fitted model against the true one at 27 °C:

| Part | Worst fitted difference | Peak terminal current | Peak part power | Peak junction rise |
|---|---|---:|---:|---:|
| Germanium PNP | gain 1.37 %, base voltage 0.95 mV, open-base leakage 1.78 %, or 0.36 % as measured | 4.25 mA | 6.65 mW | 0.69 °C |
| Silicon NPN | gain 0.89 %, base voltage 1.62 mV | 6.01 mA | 13.89 mW | 1.37 °C |
| J201 | current 0.99 %, cut-off 1.02 mV | 0.48 mA | 3.79 mW | 0.35 °C |
| 2N5457 | current 0.91 %, cut-off 1.62 mV | 2.12 mA | 8.49 mW | 0.80 °C |
| 2N5460 | current 0.86 %, cut-off 2.85 mV | 3.48 mA | 14.03 mW | 1.14 °C |
| 1N34A | voltage 0.56 mV, reverse current 0.58 % | 3.94 mA | 1.68 mW | 0.13 °C |

These are separate maxima over seeds 1–12. The thermometer was within 0.23 °C of simulated ambient without offset calibration. The silicon NPN leakage is below useful resolution. Its error reached 12.32 % of the check's 3 nA floor. The model checks retain the original comparison points, including extrapolation beyond the reduced sweep range (for example 5 mA for the germanium diode).

The simulator accounts for separate E dividers, fixed resistors, contact resistance and emitter output saturation. It tracks DC peaks during intermediate attempts, including discarded points. A short across C, B and E with ±10 V requested across all nine range combinations reached 6.92 mA on E in both directions on seed 1. The checks also exercise 680 kΩ, 47 kΩ and 3.3 kΩ loads on each channel in both polarities, leaking films of 110 to 300 MΩ between the pins, relays that stay open or closed after calibration, a worn contact, dirt from C or B to ground or 12 V, a missing, too low or too high 12 V, a forgotten wire from CAL, and what the tester makes of parts of every type put in rightly and wrongly.

The simulated parts follow the plugin's own formulas. The table therefore shows the tester's errors, not how well those formulas describe a real part; for that, look at "off by" and the picture after `fit`. How fast the board settles, voltages from warm relay contacts, and light are not simulated.

Rebuild with `python build.py tester`, then run `python tester/check.py 12`. The checks use the project Python environment and need no KiCad installation.

The simulator knows nothing of the schematic, so the check compares them first: `circuit.py` solves the parts of `board/draw.py` as a circuit, with the sketch's pin numbers, and every converter input has to agree with a simulated board without errors (`tester-sim.exe 0`) in 128 combinations of voltages, relays and loads. What direct current does not show, such as supplies, capacitors and diodes, has rules. It then alters the schematic in more than 1100 ways, one value or wire at a time, and every one has to be noticed. It does not read `wiring.svg` or a board layout.

## Which parts to measure first

| Part | Used in | Open question |
|---|---|---|
| Germanium PNP | Percolator | gain at tens of µA and at 0.2 to 0.45 V, leakage against voltage |
| 1N34A, other germanium diodes | Klon, Distortion+, Blender, Percolator, Transformer Octave, Ring Modulator, Orange Squeezer | forward curve, reverse current |
| J201 | Desolate Fuzz, Nein Fuzz | spread between parts |
| 2N5457, 2N5458, 2N5952 | Figment Preamp, Mofeta, Orange Squeezer, Rat, Phase 90, Tremolo | spread between parts |

## Files

| File | What it is |
|---|---|
| `firmware/firmware.ino` | the Nano's program |
| `tester.py` | check, calibrate, measure, fit |
| `parts.py` | the plugin's formulas and the fit |
| `check.py`, `sim/` | the simulated board and the accuracy check |
| `circuit.py` | compares the simulated board with the schematic |
| `wiring.svg` | the drawing |
