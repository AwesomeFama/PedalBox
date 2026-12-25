# Component tester

Measures a transistor, JFET or diode and writes the `.model` line for it, fitted with the same formulas as the plugin. An Arduino Nano sets three voltages, picks the sense resistors and reads the currents; `tester.py` on the PC does the rest.

**Nobody has built it yet.** The program and the sketch have run against a simulated board only, and the sketch has not been compiled for an Arduino.

| It measures | Range |
|---|---|
| NPN and PNP | about 5 µA to 8 mA of collector current, 0.1 to 7 V, leakage, reverse gain |
| N and P channel JFETs | cut-off up to about 5 V, up to 9 mA, 0.05 to 8 V |
| Diodes | 10 nA to 8 mA forward, up to 8 V in reverse |

A part gets at most about 9 mA and 20 mW, and rests between points so that it stays at room temperature. The tester does not measure capacitances, tubes, op-amps or CD chips. An op-amp or CD part needs a board of its own.

This guide builds it by hand on stripboard. [The tester board](board/README.md) is the same circuit for assembly at JLCPCB, with sockets for such add-ons, and is still being designed.

## Try it without the board

From the repository's folder, with the Python of the checks (`../PCBstuff/tmp/nam/venv/Scripts/python`):

```
python build.py tester
python tester/tester.py calibrate --sim
python tester/tester.py pnp demo --ge --sim --like germanium
python tester/tester.py fit demo --sim --like germanium
```

The simulated part is the model named by `--like`, so the fit should give it back. The picture ends up in `out/tester-sim/`.

## Parts

Prices include VAT and were read on 2026-12-24. Look at stock before ordering: some were low.

| Part | Number | Price for all | Where |
|---|---|---|---|
| Arduino Nano or Uno, 5 V | 1 | 99 kr | [compatible, USB-C](https://www.electrokit.com/nano-usb-c-with-headers-kompatibel) |
| ADS1115 module | 2 | 298 kr | [Electrokit](https://www.electrokit.com/ads1115-16-bit-adc-4ch-med-16x-pga) |
| MCP4728 module | 1 | 129 kr | [Electrokit](https://www.electrokit.com/da-omvandlare-4-kan-12-bit-i2c-qwiic) |
| LMC6484IN, DIP-14 | 2 | 139.50 kr | [DigiKey](https://www.digikey.se/en/products/detail/texas-instruments/LMC6484IN-NOPB/164521) |
| Reed relay, 5 V, 500 Ω coil, one contact | 4 | 152 kr | [Electrokit](https://www.electrokit.com/reedrela-sip-4-5v-0.5a) |
| 10k 0.1 % resistor: 5 for the board, 1 to calibrate with | 6 | 53 kr | [Electrokit](https://www.electrokit.com/motstand-mf-0.5w-10k-0.1) had one left; DigiKey has YAGEO MFP-25BRD52-10K |
| 15k 0.1 % resistor | 5 | about €0.55 each | DigiKey, YAGEO MFP-25BRD52-15K |
| NTC thermistor, 10k at 25 °C, B 3950, 1 % | 1 | 3.50 kr | [Electrokit](https://www.electrokit.com/ntc-termistor-10kohm-3950k) |
| 1 % metal film: 1M ×2, 100k ×3, 15k ×3, 10k ×6, 100 Ω ×2, 47 Ω ×1 | 17 | | |
| Capacitors: 100p ×3, 10n ×6, 100n ×2, 100µ 25 V ×1 | 12 | | |
| 1N4148 ×4, 1N5819 ×1 | 5 | | |
| Three-hole socket, two DIP-14 sockets, stripboard, wire | | | |
| 12 V **regulated** supply, 100 mA or more | 1 | | |

The parts with a price come to about 900 kr without shipping.

- **The supply must be regulated.** The LMC6484 breaks above 16 V, and an unregulated 12 V adapter can give more than that when it has little to do.
- Only the 0.1 % resistors decide how exact the tester is. The calibration takes care of the others.

## Wiring

![Wiring](wiring.svg)

| Nano | Goes to |
|---|---|
| 5V, GND | all three modules; GND also to the 12 V supply's minus |
| A4, A5 | SDA, SCL of all three modules |
| D2, D3 | relays K1 and K2: collector 10k and 100 Ω |
| D4, D5 | relays K3 and K4: base 10k and 100 Ω |
| D6 | LDAC of the MCP4728 |

- Keep the wires from the 1M resistors to C, B and the followers short and the board around them clean. A fingerprint of flux there is a leak.
- The two 100p at the socket belong right at its pins.
- The modules need pull-up resistors on SDA and SCL. Most have them; if a module does not answer, put 4.7k from each line to 5 V.
- Let the NTC reach the part in the socket.

## First start

1. Put `firmware/firmware.ino` on the Nano with the Arduino IDE. It needs no libraries.
2. Leave IC1 and IC2 out of their sockets. Plug in USB, then 12 V. Pin 4 of both sockets should have about 11.7 V, and pin 11 should be ground.
3. Unplug both, put IC1 and IC2 in, and plug in USB first, then 12 V.
4. `python -m pip install pyserial`, once.
5. `python tester/tester.py check` with an empty socket. It names the part of the circuit to look at if something is off.
6. `python tester/tester.py calibrate`. It asks for an empty socket, then a wire link across C, B and E, then the 10k 0.1 % resistor from C to E and from B to E. If you have measured that resistor yourself, add for example `--ref 10003`.
7. Measure a part you know, such as a 2N3904, before trusting it with an odd one.

Add `--port COM5` if the PC has more than one serial port.

## Measure

| Part | C | B | E |
|---|---|---|---|
| NPN, PNP | collector | base | emitter |
| JFET | drain | gate | source |
| Diode | anode | empty | cathode, the end with the band |

```
python tester/tester.py pnp AC128-1 --ge
python tester/tester.py fit AC128-1 --like germanium
```

The first line measures: about a minute for a transistor, a quarter for a diode. The second prints the `.model` line, the gain and leakage at 27 °C, how far the present model and the new one are from the measured points, and saves a picture of both.

- `--ge` says the part is germanium. The temperature conversion needs to know.
- `--like` names the model a pedal uses now. The capacitances and everything else the tester cannot see come from it.
- `--from 5u --to 500u` fits only those collector currents, when a pedal works in a small range and one line cannot fit all of it.
- Several names after `fit` also give the middle of them. One part does not speak for its type: measure five if you have them.
- `R_…_leak` in the output is a resistor to put beside the part in the pedal, for leakage that grows with the voltage.
- Do not hold germanium parts in your fingers just before measuring; wait a minute. Keep glass diodes in the dark, since light makes current in them.
- A transistor with collector and emitter swapped measures without a complaint. If you are not sure of the pins, measure both ways: the higher gain is right.

Measurements are kept in `measured/`, the calibration in `calibration.json`.

## How exact it should be

Known parts on 12 simulated boards, each with its own errors in resistors, amplifiers and converters, plus leakage, noise, hum and self-heating. Worst board, fitted model against the true one at 27 °C:

| Part | Worst difference |
|---|---|
| Germanium PNP | gain 2.5 %, base voltage 0.9 mV, open-base leakage 3.2 % |
| Silicon NPN | gain 0.5 %, base voltage 1.8 mV; its leakage is too small to see |
| J201, 2N5457, 2N5460 | current 1.1 %, cut-off 3 mV |
| 1N34A | voltage 0.8 mV, reverse current 0.8 % |

The simulated parts follow the plugin's own formulas. The table therefore shows the tester's errors, not how well those formulas describe a real part; for that, look at "off by" and the picture after `fit`. How fast the board settles, voltages from warm relay contacts, and light are not simulated.

`python tester/check.py 12` makes the table again.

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
| `wiring.svg` | the drawing |
