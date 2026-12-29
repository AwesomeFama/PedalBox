# The pedal.txt format

How to make a pedal, step by step: [BUILDING_PEDALS.md](BUILDING_PEDALS.md).

Lines starting with `*` are comments, and so is anything after `;`. Values take the usual SPICE endings (`k`, `Meg`, `u`, `n`, `p`). Positions are millimetres from the middle of the face, up is positive.

| Line | Meaning |
|---|---|
| `.pedal "Name"` `.version 1` `.about "Text"` | shown in the window |
| `.face face.png 56 111` | picture, width and height |
| `.size 119 94` | width and height without a picture |
| `.knob Name [x y] [start]` | start is 0 to 1 (default 0.5); omit `x y` to auto-place on the face |
| `.switch Name [x y] "start" "pos 1" "pos 2"` | two or more positions; omit `x y` to auto-place |
| `.menu Speaker [x y] Load Cabinet` | a button that opens these switches as a menu, with a sub-menu for each. They get no levers of their own, so the place in their `.switch` lines does not count. A sub-menu is grey while nothing in use depends on its switch |
| `.dip Name [x y] ["Off"]` | one lever of a DIP switch, with the positions `"Off"` and `"On"`. Levers 2.54 mm apart make a block; omit `x y` to auto-place |
| `.led x y` `.foot x y` | light and footswitch |
| `.volts 5 40` | volts at digital full scale, in and out; 5 if left out, and out is the same as in if only one is given |
| `.in NODE` `.out NODE` | where the signal enters and leaves. A second node after `.out` is a second output, for the right channel. Beside a `.circuit` line, `.in` puts your own parts in front of that file |
| `.only Switch "pos"` … `.always` | the parts between exist only in that position |
| `R1 a b 10k`, also `C`, `V`, `I` | resistor, capacitor, fixed voltage, fixed current |
| `V1 a b SIN(middle height Hz)` | oscillator; also `PULSE(low high 0 rise fall width period)`. With `BY=V2` behind either, the current through `V2` sets the speed, and the hertz are those for one ampere |
| … `MIN=.8 MAX=10 GANG=Speed` | added to an oscillator: the knob sets how many Hz |
| `P1 low wiper high 100k A Knob` | pot; taper A, B or C, or 15A or 15C. A has 12 % at half a turn and is one smooth curve. 15A is the 15 % curve in [a pot maker's chart](https://cdn.sparkfun.com/datasheets/Components/General/TAPER.pdf): nearly straight up to 60 % of the turn, 17.5 % at half, then steep, and nothing changes in the first and last 5 %. C and 15C are the same turned round |
| `S1 a b Switch "pos 1" "pos 2"` | contact, closed in the positions listed |
| `D1 anode cathode model` | diode |
| `Q1 c b e model` | transistor |
| `J1 d g s model` | JFET |
| `T1 plate grid cathode model` | triode (tube) |
| `U1 plate grid screen cathode model` | the same as robine-spice writes it; a triode has no screen |
| `M1 d g s b model` | MOSFET |
| `L1 a b 500m` | coil |
| `K1 L1 L2 .995` | couples two or more coils into a transformer; 1 is perfect. The first node of each coil is its dotted end |
| `K1 L1 L2 .995 IRON` | the same on a core that saturates, which has a `.model`. `K1 L1 1 IRON` is one coil on a core |
| `A1 out+ out- in+ in- DELAY=300m` | delay line; `MIN=30m MAX=600m GANG=Time` puts the time on a knob, `SWEEP=node` lets a voltage move it |
| `A1 out+ out- in+ in- chip MIN=… MAX=… GANG=Time` | the same through a chip that has a `.model` |
| `A1 out+ out- in+ in- chip BY=V1` | the current through `V1` sets the time: `BASE + SCALE / current` seconds, both from the chip's `.model`. For a PT2399 that is the current out of pin 6, and current pushed back into the pin stops its clock; for a bucket brigade the one that drives its clock |
| `A1 out+ out- in+ in- tank` | a spring reverb tank whose `.model` is `SPRING` |
| `.chip A1 chip` | puts a chip in place of an ideal line in a robine-spice file; goes above `.circuit` |
| `O1 anode cathode cell cell … model` | lamp (LED) and up to eight photocells, two nodes for each |
| `O1 lamp lamp cell cell cell cell … model` | a filament lamp and up to eight photocells, two nodes for each |
| `Y1 out in+ in- bias V+ V- model` | half an LM13700: an amplifier whose gain is set by the current into its bias pin. With its linearizing diodes, their pin goes before the model |
| `Y2 in out V+ model` | the buffer beside it |
| `N1 out clock reset V+ V- model` | a counter of CMOS logic, such as one output of a CD4017 or CD4024. A switch after the model moves the output along without a break: position 1 is the count in the model, position 2 the next |
| `N1 out in in V+ V- model` | a NAND gate with Schmitt trigger inputs, such as the CD4093. The second input may hang on its own output through a resistor and a capacitor, which makes an oscillator |
| `N1 out control r1 V+ V- model` | the oscillator of a CD4046; the resistor to ground at `r1` sets its range |
| `N1 out signal compare V+ V- model` | phase comparator 2 of a CD4046 |
| `X1 a b c name` | a block defined with `.subckt name x y z` … `.ends`, for example an op-amp |
| `E1 out+ out- in+ in- gain`, `G1` | voltage or current controlled by a voltage |
| `F1 a b V1 gain` | current controlled by the current through `V1` |
| `.include "parts"` | also `.inc`; pulls in a file beside `pedal.txt` or from `pedals/library/` (`parts`, `diodes`, `bjts`, `fets`, `opamps`, `tubes`, `special`, `speakers-8`, `speakers-16`). Inlined when loaded so saved projects stay self-contained; definitions later in `pedal.txt` override library ones |
| `.circuit "file.cir"` | a robine-spice circuit file from the same folder, with its own knobs |
| `.rename R13 Volume` | another name for a knob in that file; goes above `.circuit` |
| `.model name TYPE KEY=value` | `D`, `NPN`, `PNP`, `NJF`, `PJF`, `NMOS`, `PMOS` (level 1), `TRIODE` (Koren's formula), and robine-spice's `DZTRIODE`, `CLTRIODE` and `PENTODE` |
| `.model name PENTODE … VS1=8 VS2=14` | not in robine-spice: the screen takes over the current that the plate turns away at low voltage. They are the plate volts at which that has faded, `VS1` slowly (EL34, EL84), `VS2` quickly (beam tubes such as the 6V6, KT66, KT77 and 6550). Without them the screen ignores the plate, as in Koren's formula. Below 5 V at the screen the current falls to nothing with it, where the formula has it jump. Only a tube wired as a triode gets there, as in the Mark IIC+ |
| `.model name BBD STAGES=1024 SMEAR=.15 K2=.0075 K3=.01 FULL=2.03` | bucket brigade: stages, charge left behind, distortion, volts at which it clips |
| `.model name ECHO CELLS=44000 BASE=… SCALE=… K3=… K3S=… FULL=…` | PT2399; copy it from [PT2399 Echo](pedals/Delays%20and%20reverbs/PT2399%20Echo/pedal.txt) |
| `.model name SPRING T1=33m T2=41m DECAY=2.4 FC=4300 CHIRPS=100 A=.75 DAMP=10.6k RIPPLE=.12 HIGH=.008 GAIN=.116` | two-spring tank after Välimäki, Parker and Abel (JAES 2010), running at ~48 kHz outside the matrix solver: one-way spring delays (`T2=0` for one spring), decay time, transition frequency, stretched all-pass count per spring (0 to 256), dispersion coefficient, loop damping, all-pass pre-echo/ripple diffusion, high-frequency chirp mix, and output transfer gain |
| `.model name OPTO S2=1` | VTL5C3. `S2=`, `S3=` … is how much better the second, third … photocell conducts than the first, the same if left out |
| `.model name LAMP VOLTS=28 AMPS=40m COLD=105` | a filament lamp: its rating and its ohms when cold. `HEAT=` is how much energy warms it by one kelvin (J/K), `TEMP=2200` its kelvins at the rating |
| … `OHMS=5k GAMMA=.7 S2=1.8` | its photocells: the ohms of the first at the rated light, how strongly they follow the light, and how much better the second, third … conduct than the first. `DARK=10Meg` is the most they reach, `RISE`, `TAU` and `LAG` set how fast they follow |
| `.model name OTA` | LM13700. `BF=125` sets the current its inputs draw, `BB=74` the buffer's, `HIGH=.8` and `LOW=.6` how near the output gets to the supplies, in volts |
| `.model name COUNTER OF=10 AT=3 WIDTH=1` | counts to `OF` and starts over; the output is high from count `AT` on, for `WIDTH` counts. It counts rising edges, with `FALL=1` falling ones |
| `.model name NAND VP=.59 VN=.39` | where its inputs switch on the way up and on the way down, as shares of the supply. The defaults are the typical ones of a CD4093B at 9 V |
| `.model name VCO C=100n VTO=1.37 KP=150u SWING=.31` | the capacitor, the threshold and the gain (A/V²) of the transistor between the control pin and the pin `r1`, and how far the capacitor charges in a period, as a share of the supply. Hertz = current through `r1` / (C × SWING × supply). Below the threshold the current dies away by a factor of e every 39 mV. What is shown are the defaults, except C (1n), fitted to TI's data sheet of the CD4046B |
| `.model name PHASE` | no values |
| `.model name CORE VOLTS=178 HERTZ=40` | core: the RMS volts on the first coil, and the hertz, at which its magnetising current has doubled. `FLUX=` gives the same in volt-seconds |
| … `POWER=7 AIR=.001` | how sharply it saturates, and how much inductance is left when it has |
| … `HYST=.5 STEINMETZ=1.6` | hysteresis: its share of the magnetising current at the knee, 0 (none, the default) to .95, and the power of the flux that the losses grow with, 1.2 to 2. The coil's henries then hold just below the knee; at a hundredth of the knee's flux `HYST=.5` leaves about 27 % |

`tests/` has a small working circuit for JFETs, tubes, a PNP transistor, diodes, delay chips, the photocell, two photocells on one LED, the filament lamp, the LM13700, logic, a Schmitt trigger, an oscillator made of a Schmitt gate, coupled coils, cores and hysteresis.

**Limits:** 32 knobs and switches, 48 junctions (a transistor or triode has two, a pentode three, equal tubes in parallel no more than one of them, a diode one, an op-amp with supply limits two, a core one, half an LM13700 four, or six with its linearizing diodes, and its buffer one) and 96 capacitors and coils at a time (a core counts as one more). Delay lines, oscillators and logic outputs share 48 places; the oscillator of a CD4046 takes two.

**Logic is ideal:** no resistance at its outputs, inputs that switch at half the supply, and an edge comes out 2 steps (10 µs at 48 kHz) after the one that caused it. Edges fall between the steps, so pitch is exact. The second input of a NAND gate is looked at ahead of time, so that an oscillator made of it keeps its pitch: within 0.1 % up to 6 kHz and 0.3 % at 12 kHz.

**Not possible yet:** programmable effect chips such as the FV-1.
