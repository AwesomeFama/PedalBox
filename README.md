# Pedal Box

One plugin that plays any pedal described in a text file. Each pedal is a folder with its circuit and its face; adding one needs no programming and no rebuild.

It is a 64-bit Windows CLAP plugin, tested in REAPER 7.39. It is mono: it listens to the left channel and plays on both.

## Install

1. Build it if `plugin/Pedal Box.clap` is missing: `python build.py plugin` (needs the Visual Studio C++ compiler).
2. In REAPER: Options, Preferences, Plug-ins, CLAP. Add `F:\Claude Code\PCBstuff\Pedal-Box-v1\plugin` to the path and re-scan.
3. Add **Pedal Box** to a track. Click the name at the top to change pedal, read the file again or open the folder.

The plugin looks for pedals in the folder named in `Pedal Box folder.txt` beside it, else in `pedals` beside it, else in `pedals` one level up, which is where they are here.

Drag a knob up or down. Shift moves it finely, double click resets it, the wheel works too. Drag **In** and **Out** at the top for level.

**Set In once for your interface.** A fuzz reacts to real volts, and the plugin takes digital full scale as 5 V peak. If your interface's instrument input clips at another peak voltage V at the gain you use, set In to 20 × log10(V / 5) dB. For example, an input that clips at 2.5 V peak needs −6 dB.

**An interface input does not load the guitar as this pedal would.** The plugin sounds like the pedal with a buffer in front, which is also how the Quad Cortex capture and the breadboard recordings were made.

## Add a pedal

1. Make a folder in `pedals/` with the pedal's name.
2. Write `pedal.txt` in it (below). Copy the parts from the ngspice netlist; most lines are the same.
3. Optional: put a FaceplateMaker spec in `faceplate/faceplate.json` with the same knob positions, then run `python build.py face "Name"`. It writes `face.png`. Without a picture the plugin draws a plain face with the knob names.
4. Pick it from the menu. A mistake in the file is shown with its line number.
5. Compare it with ngspice before trusting it. `check.py` has examples.

**Or use a robine-spice circuit file as it is.** Put the `.cir` file in a folder in `pedals/`: the plugin draws a plain face with its knobs. Of the 64 files in robine-spice, 55 load. Six of the others need a delay line and three a supply or bias that varies by itself. For a face, a name or better knob names, add a `pedal.txt` with a `.circuit` line, as in [Orange Squeezer](pedals/Orange%20Squeezer/pedal.txt).

A project saves the pedal's name, the knobs and a copy of `pedal.txt`. If you later edit the file, old projects keep the old sound until you click the notice at the bottom of the window. A window that is already open shows no notice and plays on with its copy: click the name at the top, then **Read this pedal's file again**. Both ways keep the knobs. Choosing the pedal from the list again also loads the new file, but puts the knobs back to their starting positions.

## Our own pedals and their versions

`designs.py` writes these from each design's own part list, so a changed board can be carried over with one command.

| Pedal | Made from | Worst error against ngspice | Worst 1/3-octave band | Load, one core |
|---|---|---|---|---|
| Argus R1 | [Argus-v1](../Argus-v1/README.md) | 0.007 % | 0.06 dB | 9 to 10 % |
| Arkaim R1 (Megalith) | [Arkaim-Megalith-v1](../Arkaim-Megalith-v1/README.md) | 0.03 % | 0.15 dB | 9 to 13 % |
| Percolator R1 | [Percolator-v1](../Percolator-v1/build-r1/README.md) | 0.001 % | 0.02 dB | 18 to 23 % |
| Hyper Fuzz R1 (FZ-2) | [Hyper-Fuzz-v1](../Hyper-Fuzz-v1/build-r1/README.md) | 0.002 % | 0.14 dB | 17 to 21 % |
| Muff-TS R4 | [muff-ts-r1](../muff-ts-r1/README.md) | 0.001 % | 0.04 dB | 31 to 40 % |
| Clean Boost R2 | [clean-boost-r2](../clean-boost-r2/README.md) | 0.008 % | 4.2 dB | 4 % |

The version is in the pedal's name and at the bottom of its window: revision, date and commit of the design file. `pedal.txt` also has a check sum of the circuit.

| Command | What it does |
|---|---|
| `designs.py status` | lists each pedal as up to date or behind its design, and tells if there is a newer revision |
| `designs.py build "Argus"` | writes `pedal.txt` and the face spec again |
| `designs.py face "Argus"` | draws the face again |
| `designs.py check "Argus"` | compares it with ngspice running the design's own simulation, about 40 s for all six |

For a new revision, change `rev` and `source` in `DESIGNS` in `designs.py`, then build, face and check. It gets a folder of its own, so the old revision stays for projects that use it.

- Trimmers on the board are knobs marked INSIDE. Solder jumpers are as they come from the factory, except the Muff-TS gate, which is a switch.
- The Muff-TS has the jumper of its gate mod (JP2) as the Gate mod switch, starting on, and the trimmer (RV8) as the Gate knob, starting at 0. Off is the board without the mod, and the Gate knob then does nothing. On with Gate at 0 is close to that but not the same, because the trimmer's 100k stays across R14: 0.4 to 0.7 dB quieter on normal notes and about 2 dB on the quietest. The gate is useful up to about 0.5; near 1 the pedal is silent.
- The Clean Boost's 4 dB is above 12 kHz, 48 dB under the note, and only when it clips at full Level: its simulation clips the op-amp with a sharp corner, the plugin with a softer one. With the same corner in both the difference is 0.13 dB. Which one is nearer to a real TL072 has not been measured.
- Loads were measured with the processor less than half busy. The Muff-TS figure is from before it had its gate; measured in turns on a busy computer, the gate made no clear difference, on or off. With other programs using 80 to 96 % of it, the Muff-TS took 82 to 123 % in the plugin, which would drop out. That was before the engine got faster and has not been measured again.
- None of these has been compared with a built pedal.

## Op-amp pedals from robine-spice

These play robine-spice's circuit files and op-amp models unchanged ([licence](pedals/robine-spice%20licence.txt)).

| Pedal | Op-amp model | Worst error against ngspice | Worst 1/3-octave band | Load, one core | Compared with a real one by robine-spice |
|---|---|---|---|---|---|
| Tube Screamer TS9 | ideal | under 0.0001 % | 0.20 dB | 2 to 3 % | no |
| Boss SD-1 | ideal | under 0.0001 % | 0.28 dB | 5 % | no |
| Marshall Blues Breaker | ideal | under 0.0001 % | 0.14 dB | 6 % | no |
| MXR Distortion+ | 741 | under 0.0001 % | 0.01 dB | 4 to 5 % | bronze: 2 of 3 settings close |
| Orange Squeezer | ideal | under 0.0001 % | 0.004 dB | 5 to 6 % | no |
| Pro Co Rat | LM308 | 0.0001 % | 0.14 dB | 7 to 8 % | tin: 0 of 1 settings close |
| MXR Phase 90 | ideal, oscillator with supply limits | 0.0002 % | 0.005 dB | 15 % | no |
| Klon Centaur | TL072 | under 0.0001 % | 0.14 dB | 8 to 11 % | silver: 6 of 8 comparisons close |

- **A small error against ngspice does not mean it sounds like the pedal.** It means the plugin solves the file correctly. We have not compared any of these with a real pedal.
- An ideal op-amp never clips. The TS9, SD-1 and Blues Breaker clip in their diodes instead, but where a real op-amp would run out of supply voltage, these do not.
- Knobs turn as their files say, which may differ from the real pots.
- The Klon could need a full core with extreme input (10 V noise, or 5 V at 15 kHz), and 24 % with the guitar 20 times louder. That was before the engine got faster; its normal load has since dropped by about a third.

**An op-amp in your own pedal** is a `.subckt` copied from one of these files and an `X` line for each amplifier. [Clean Boost](pedals/Clean%20Boost%20R2/pedal.txt) is an example.

## Tube, MOSFET and coil pedals and amps from robine-spice

These also play robine-spice's files and models unchanged.

| Pedal | Parts | Worst error against ngspice | Worst 1/3-octave band | Load, one core | Compared with a real one by robine-spice |
|---|---|---|---|---|---|
| Dunlop Cry Baby | transistors and a coil | 0.0001 % | 0.02 dB | 6 to 7 % | not compared |
| Fulltone OCD | MOSFETs, op-amps | under 0.0001 % | 0.12 dB | 7 to 9 % | 0 of 7 settings close |
| MOSFET Overdrive | MOSFETs (BS170) | under 0.0001 % | 0.02 dB | 7 % | not a copy of a pedal |
| Bassman Preamp | 12AY7, 12AX7 | 0.0001 % | 0.03 dB | 6 to 7 % | not compared |
| JCM800 Preamp | 12AX7 | 0.001 % | 0.04 dB | 8 to 9 % | not compared |
| JCM2000 Preamp | 12AX7 | 0.01 % | 0.05 dB | 8 to 9 % | not compared |
| Rockerverb Preamp | 12AX7 | 0.01 % | 0.02 dB | 10 to 11 % | 0 of 12 settings close |
| Fender 5E3 | whole amp, 6V6, 15 W | 0.002 % | 0.22 dB | 16 to 23 % | 0 of 9 settings close |
| Dumble ODS | whole amp, EL34, 50 W | 0.02 % | 0.26 dB | 26 to 30 % | not compared |
| Vox AC30 | whole amp, EL84, 30 W | 0.0002 % | 0.03 dB | 33 to 38 % | 0 of 11 settings close |
| Marshall JCM800 | whole amp (2203), EL34, 100 W | 0.07 % | 0.18 dB | 34 to 49 % | 0 of 7 settings close |

- **None of these is shown to sound like the real thing.** robine-spice's own comparisons with captures of the real devices mostly found them different, and we have made none.
- **The preamps and amps need a cabinet after them**, as an impulse response in the next plugin. The four whole amps play into a fixed resistor, not a speaker.
- **Volts out differ.** An amp puts out tens of volts, so each of these files says how many volts are digital full scale. Resting the mouse on **Out** shows it.
- **Extreme input costs more.** With 5 V noise or a 5 V tone at 15 kHz the whole amps can need more than a core. With the guitar 20 times louder they do not.
- ngspice itself stops on some of the whole amps' settings unless each node gets 0.1 pF to ground. Those were compared that way.

## pedal.txt

Lines starting with `*` are comments, and so is anything after `;`. Values take the usual SPICE endings (`k`, `Meg`, `u`, `n`, `p`). Positions are millimetres from the middle of the face, up is positive.

| Line | Meaning |
|---|---|
| `.pedal "Name"` `.version 1` `.about "Text"` | shown in the window |
| `.face face.png 56 111` | picture, width and height |
| `.size 119 94` | width and height without a picture |
| `.knob Name x y start` | start is 0 to 1 |
| `.switch Name x y "start" "pos 1" "pos 2"` | two or more positions |
| `.led x y` `.foot x y` | light and footswitch |
| `.volts 5 40` | volts at digital full scale, in and out; 5 if left out, and out is the same as in if only one is given |
| `.in NODE` `.out NODE` | where the signal enters and leaves |
| `.only Switch "pos"` … `.always` | the parts between exist only in that position |
| `R1 a b 10k`, also `C`, `V`, `I` | resistor, capacitor, fixed voltage, fixed current |
| `P1 low wiper high 100k A Knob` | pot; taper A, B or C |
| `S1 a b Switch "pos 1" "pos 2"` | contact, closed in the positions listed |
| `D1 anode cathode model` | diode |
| `Q1 c b e model` | transistor |
| `J1 d g s model` | JFET |
| `T1 plate grid cathode model` | triode (tube) |
| `U1 plate grid screen cathode model` | the same as robine-spice writes it; a triode has no screen |
| `M1 d g s b model` | MOSFET |
| `L1 a b 500m` | coil |
| `X1 a b c name` | a block defined with `.subckt name x y z` … `.ends`, for example an op-amp |
| `E1 out+ out- in+ in- gain`, `G1` | voltage or current controlled by a voltage |
| `F1 a b V1 gain` | current controlled by the current through `V1` |
| `.circuit "file.cir"` | a robine-spice circuit file from the same folder, with its own knobs |
| `.rename R13 Volume` | another name for a knob in that file; goes above `.circuit` |
| `.model name TYPE KEY=value` | `D`, `NPN`, `PNP`, `NJF`, `PJF`, `NMOS`, `PMOS` (level 1), `TRIODE` (Koren's formula), and robine-spice's `DZTRIODE`, `CLTRIODE` and `PENTODE` |

`tests/` has a small working circuit for JFETs, tubes, a PNP transistor and diodes.

**Limits:** 16 knobs and switches, 128 switch combinations, 32 junctions (a transistor or triode has two, a pentode three, a diode one, an op-amp with supply limits two) and 64 capacitors and coils at a time.

**Not possible yet:** coupled coils (`K`), transformers that saturate, optical parts, delay chips and supplies that vary by themselves. Each needs a new part type in `src/engine.h`, after which every pedal can use it.

**Leave out what is not heard.** Load grows with the number of transistors in use. In the Silicon Bender the idle circuits are replaced by the current they draw.

## Why it is built this way

- **Pedals are data, not code.** A bad file can give an error, but it cannot run anything on the computer, and one fix to the engine helps every pedal.
- **The host sees 16 fixed slots**, named after the current pedal's knobs, because hosts do not expect a plugin's list of knobs to change. So automation belongs to a slot, not a name: draw it after picking the pedal.
- **Every switch position is worked out when the pedal loads.** Flipping one while playing fades over 20 ms.
- **Big circuits are solved with fewer unknowns.** A tube without grid current has one current that answers to its voltages, not two, and a diode that blocks has none. Leaving those out makes the whole amps take about half the time they did. Circuits with a few transistors are quicker the direct way and keep it.
- **The first guess follows the last two changes**, which is close enough that most samples of an amp need one round of solving.
- **The plugin adds 31 samples of delay** (0.65 ms at 48 kHz), which the host makes up for. It runs at 4× the sample rate at 44.1 and 48 kHz, 2× at 88.2 and 96.

## How accurate it is

Against ngspice with the same parts. Error is the energy of the difference divided by the energy of the signal; 1 % is 0.01.

| Circuit | Worst error | Worst 1/3-octave band | Load, one core |
|---|---|---|---|
| Silicon Bender, all modes, 4 knob settings each | 0.03 % | 0.22 dB (Mk I), 0.05 dB (others) | 7 to 13 % |
| Two J201 stages | under 0.0001 % | 0.03 dB | 6 to 8 % |
| Two 12AX7 halves, the second into grid current | under 0.0001 % | 0.10 dB | 7 to 9 % |
| PNP booster | under 0.0001 % | 0.04 dB | 3 % |
| Clipping diodes and a 2N3904 | under 0.0001 % | 0.06 dB | 9 % |

Loads are on a Ryzen 5 5600X. The Mk I's 0.2 dB is not explained yet.

This only shows that the plugin solves the circuit correctly. Whether the circuit matches the real pedal has been measured for the Mk II alone: about 1.2 % error with schematic values, see [Realtime-Model-v1](../Realtime-Model-v1/README.md). **No real JFET or tube circuit has been compared.**

## Compared with robine-spice

[robine-spice](https://github.com/bailleul-dev/robine-spice) (MIT, commit `81be102`) solves circuits the same way and knows more parts. Both engines played the same 3 s of guitar on 2026-12-24, one solve per sample at 192 kHz, on a Ryzen 5 5600X. Load is the median of three runs, in % of one core. This first table is from before the engine got faster, which changes these small circuits little.

| Circuit | Pedal Box | robine-spice, built for AVX2 | robine-spice, default build |
|---|---|---|---|
| Big Muff, four settings | 18–24 | 31–38 | 69–83 |
| Silicon Bender, three modes | 8–11 | 34–54 | 41–68 |
| PNP booster | 3 | 12 | 13 |
| Two JFET stages | 7 | 16 | 20 |
| Diode clipper | 9 | 39 | 51 |

The op-amp pedals, 2026-12-24, same rate and computer, the two engines taking turns, median of four runs:

| Circuit | Pedal Box | robine-spice, built for AVX2 |
|---|---|---|
| Tube Screamer TS9 | 2 | 6 |
| Boss SD-1 | 4 | 8 |
| Marshall Blues Breaker | 6 | 12 |
| MXR Distortion+ | 4 | 8 |
| Orange Squeezer | 5 | 12 |
| Pro Co Rat | 7 | 16 |
| Klon Centaur | 10 | 21 |
| MXR Phase 90 | 15–16 | 30–34 |

The tube, MOSFET and coil circuits, measured the same way with 1 s of guitar:

| Circuit | Pedal Box | robine-spice, built for AVX2 |
|---|---|---|
| Dunlop Cry Baby | 7 | 20 |
| Fulltone OCD | 9 | 26 |
| MOSFET Overdrive | 8 | 23 |
| Bassman Preamp | 7 | 34 |
| JCM800 Preamp | 10 | 52 |
| JCM2000 Preamp | 10 | 57 |
| Rockerverb Preamp | 10 | 51 |
| Fender 5E3 | 27 | 90 |
| Dumble ODS | 28 | 122 |
| Vox AC30 | 43 | 171 |
| Marshall JCM800 | 56 | 189 |

- The last two tables were measured while other programs used up to half of the processor, so both columns can be about a third higher than on a quiet computer. The ratio between them is what counts.
- Both are equally close to ngspice (error 0.01 % or less). The JFET circuit differs slightly because robine-spice leaves out `RD` and `RS`.
- Neither failed to solve a sample with 10 V square waves, 5 V noise or 20 V clicks.
- robine-spice keeps solving to 1 µV, Pedal Box to 1 mV. With 1 mV in both, its Big Muff costs 1.2–1.3 times ours, the Silicon Bender 3.2 times, and its accuracy stays the same.

## Checks

Run with `../tmp/nam/venv/Scripts/python`. Built files and pictures go to `tmp/pedal-box/`.

| Command | What it checks |
|---|---|
| `check.py grid`, `devices`, `opamps`, `tubes` | against ngspice: the Silicon Bender, one circuit for each kind of part, the op-amp pedals, and the tube, MOSFET and coil ones |
| `check.py knobs`, `rates` | moving knobs, other sample rates |
| `host.py sound`, `state`, `hands` | the built plugin: sound, saved projects, mouse |
| `host.py reaper` | the plugin inside REAPER, in a setup of its own |
| `host.py window "Name"` | makes a picture of the window |

## Files

| File | What it is |
|---|---|
| `src/engine.h`, `src/vec.h` | reads a pedal file and solves the circuit |
| `src/box.h` | knob smoothing, switch fades, the pedal folder |
| `src/plugin.cpp`, `src/window.h` | the plugin and its window |
| `src/clap.h` | the parts of the [CLAP](https://github.com/free-audio/clap) plugin interface used here, written out by hand |
| `designs.py`, `designs_check.py` | our own pedals: written from the designs, versions, comparison with ngspice |
| `src/render.cpp` | the engine as a command-line program, for the checks |
