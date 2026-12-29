# Building Pedals & Amps by Hand (LTspice Guide)

If you already know how to draw and simulate a circuit in **LTspice** (or ngspice/KiCad), you can build working Pedal Box models by hand — **no C++ and no plugin rebuild required**. Drop a `pedal.txt` into a folder inside `pedals/`, click the pedal name in the plugin, and play it immediately.

This guide covers:
1. [Fastest start: scaffold or open an LTspice template](#1-fastest-start-scaffold-or-open-an-ltspice-template)
2. [LTspice → Pedal Box translation cheat sheet](#2-ltspice--pedal-box-translation-cheat-sheet)
3. [Complete annotated example](#3-complete-annotated-example)
4. [Shared parts library (`.include`)](#4-shared-parts-library-include)
5. [Testing, auditioning, and exporting back to LTspice](#5-testing-auditioning-and-exporting-back-to-ltspice)
6. [Troubleshooting common errors](#6-troubleshooting-common-errors)

For CPU performance tips on big multi-stage amps, see [OPTIMIZATION.md](OPTIMIZATION.md).

---

## 1. Fastest Start: Scaffold or Open an LTspice Template

### Option A — Start from a template in LTspice (`ltspice/` kit)
1. **Open a starter schematic in LTspice**: copy [ltspice/pedal_9v_template.asc](ltspice/pedal_9v_template.asc) (9 V overdrive) or [ltspice/amp_tube_template.asc](ltspice/amp_tube_template.asc) (300 V tube preamp). Keep it in `ltspice/` (or copy `pedalbox.lib` and `pb_*.asy` beside it).
   - Use the bundled symbols (`pb_pot`, `pb_switch`, `pb_opamp`, `pb_triode`, `pb_pentode`) and `pedalbox.lib` models so LTspice and Pedal Box match out of the box.
   - Name each `pb_pot` instance after the knob you want (e.g. `Drive`, `Tone`, `Level`) and optionally add schematic comment lines like `; .pedal "My Drive"` or `; .volts 5 80`.
2. **Convert & live-watch as you edit**:
   ```bash
   python tools/import_ltspice.py ltspice/my_drive.asc -o "pedals/Boosts and overdrives/My Drive/pedal.txt" --watch --check
   ```
   - When LTspice is installed, passing `.asc` runs `LTspice -netlist` automatically (otherwise export *View → SPICE Netlist* as `.net`, or pass a KiCad `.cir` netlist).
   - Every time you hit **Ctrl+S** in LTspice, `pedal.txt` is regenerated using `.include "parts"` and auto-placed controls, and `test_pedal.py` checks DC bias and stability.
3. **Play live in your DAW**: pick **My Drive** from the Pedal Box menu and turn on **Advanced → Auto-reload when pedal file changes** (or click the reload bar at the bottom) to hear every schematic save immediately.

### Option B — Scaffold a hand-written `pedal.txt` in one command
```bash
python tools/new_pedal.py "My Drive" --template overdrive
# Other templates: fuzz, jfet, tube-amp, blank (run --list to see categories)
# Add --ltspice to also create a matching starter .asc in ltspice/
```
Then validate DC bias, stability, level, and CPU (build `out/render.exe` once with `python build.py render`):
```bash
python tools/test_pedal.py "pedals/Boosts and overdrives/My Drive/pedal.txt" --op
```

---

## 2. LTspice → Pedal Box Translation Cheat Sheet

| Concept | In LTspice | In Pedal Box (`pedal.txt`) |
|---|---|---|
| **Audio input** | `V1 in 0 SINE(0 0.5 440)` | Delete `V1`; add `.in SRC` and `RSOURCE SRC in 1k` |
| **Audio output** | Probe node `out` | Add `.out out` and `RLOAD out 0 1Meg` |
| **Full-scale volts** | Raw volts in waveform viewer | Default ±5 V; for loud amps add `.volts 5 80` (5 V in, 80 V out = 0 dBFS) |
| **Potentiometer** | `pb_pot.asy` (`PB_POT_15A`, etc.) or two resistors | `.knob Drive 0.5` *(or `.knob Drive -20 20 0.5`)* and `P1 low wiper high 100k 15A Drive` *(pin order: **low wiper high**!)* |
| **Pot tapers** | Manual formula or `PB_POT_*` | `B` (linear), `15A` (standard audio log), `15C` (reverse log), `A`/`C` (smooth 12% log) |
| **Switches** | `pb_switch.asy` (`PB_SW`) or jumper | `.switch Clip "Si" "Si" "LED"` *(coordinates optional)* + `S1 a b Clip "Si"` or `.only Clip "LED"` … `.always` |
| **Op-amps** | `pb_opamp.asy` or `opamp2.asy` (`import_ltspice.py` reorders pins) | `.include "opamps"` (or `"parts"`) — lightweight 2-diode models |
| **Vacuum tubes** | `pb_triode.asy` / `pb_pentode.asy` | `.include "tubes"` (or `"parts"`) + native `U` / `T` parts |
| **Behavioral `B`-sources** | `B1 out 0 V=tanh(V(in))` | **Not supported** — use `E`/`G`/`F`, diodes, transistors, or built-in tube/OTA/logic models |
| **MOSFET models** | `VDMOS` / `LEVEL=3` / `BSIM` | Only SPICE **`LEVEL=1`** (`NMOS` / `PMOS`) |
| **Inline `Rser`/`Rpar`** | `L1 a b 500m Rser=40` | Separate `R` in series/parallel (`import_ltspice.py` expands these automatically) |
| **Units & syntax** | `µ`, `SINE(...)`, `+` continuations | All three are accepted directly by Pedal Box (`10µ`, `SINE(...)`, `+` lines) |
| **Circuit size limits** | Unlimited (offline) | Per stage: **48 junctions**, **96 caps/coils**, **48 delay/osc/logic sources**, **32 controls** |

### Quick Junction-Budget Rule of Thumb
Each nonlinear part counts toward the 48-junction per-stage limit:
- Diode (`D`): **1** (anti-parallel identical pair counts as **1**)
- BJT (`Q`), JFET (`J`), MOSFET (`M`), Triode (`U`/`T`): **2**
- Pentode (`U`): **3** (identical parallel output tubes count as **one** tube)
- Lightweight 2-diode Op-Amp (`X`): **2**
- Half LM13700 OTA (`Y`): **4** (6 with linearizing diodes)

*(Large amps split automatically across unidirectional `E`/`G`/`A`/`N`/`O` boundaries and `>= 20 µF` B+ supply filter caps, so each stage gets its own 48-junction budget.)*

---

## 3. Complete Annotated Example

With `.include "parts"` and optional control coordinates, a complete, ready-to-play soft-clipping overdrive fits in ~35 lines:

```spice
* Simple soft-clipping overdrive example
.pedal "Simple Overdrive"
.version 1
.about "Hand-built 9 V soft-clipping overdrive"
.include "parts"
.in SRC
.out OUT

* Coordinates are optional — Pedal Box auto-places controls cleanly
.knob Drive 0.5
.knob Tone  0.5
.knob Level 0.5

* Supply (+9 V) and half-supply bias (+4.5 V)
V9   VCC  0    9
R_B1 VCC  VB   10k
R_B2 VB   0    10k
C_B  VB   0    47u

* Input interface impedance & coupling
RSOURCE SRC IN  1k
C1   IN   G1    22n
R1   G1   VB    510k

* Clipping op-amp stage (non-inverting, anti-parallel 1N4148s in feedback)
X1   G1   M1    CLIP  VCC  0  JRC4558
R2   M1   F1    4.7k
C2   F1   0     47n
PDRV M1   CLIP  CLIP  500k 15A Drive   ; rheostat: low=M1, wiper=high=CLIP (51k min via R3)
R3   M1   CLIP  51k
C3   M1   CLIP  51p
D1   M1   CLIP  1N4148
D2   CLIP M1    1N4148

* Passive tone control & output level
R4   CLIP T1    1k
C4   T1   0     220n
PTONE T1  TW    CLIP  20k  B   Tone
C5   TW   L1    1u
PLVL 0    OUT   L1    100k 15A Level
RLOAD OUT 0     1Meg
```

> **Note on pot wiring (`P name low wiper high value taper Control`)**:
> At `0` (counter-clockwise) the wiper is at `low`; at `1` (clockwise) the wiper is at `high`.
> If a knob works backwards, swap its `low` and `high` nodes.

---

## 4. Shared Parts Library (`.include`)

Instead of copy-pasting `.model` and `.subckt` blocks into every pedal, put `.include "parts"` (or pick specific files) near the top of your `pedal.txt`. Pedal Box resolves library files from [`pedals/library/`](pedals/library/) and inlines them on load so saved DAW projects stay 100% self-contained. Any `.model` or `.subckt` defined *below* `.include` overrides the library version.

| Directive | What it provides |
|---|---|
| `.include "parts"` | Includes all six device libraries below |
| `.include "diodes"` | `1N4148`, `1N914`, `1N4001`, `1N34A`, `1N5817`, `BAT41`, `redLED`/`greenLED`/`blueLED`, `opamp_limit` |
| `.include "bjts"` | `2N3904`, `2N3906`, `2N5088`, `2N5089`, `2N2222A`, `BC547A`, `BC549C`, `2SC1815`, `MPSA18`, `AC128`, `AC176`, `GE_Q1`/`GE_Q2`, `NKT275_1`/`NKT275_2` |
| `.include "fets"` | `J201`, `2N5457`, `J113`, `2SK30AY`, `2SK117GR`, `2SK184`, `BS170`, `2N7000`, `CMOSN`, `CMOSP` |
| `.include "opamps"` | Lightweight 2-diode models (`plus minus out vcc vee`; `LM308` has 2 more diodes for its slew rate): `TL071`, `TL072`, `TL074`, `TL082`, `TL051`, `TL022`, `JRC4558`, `NJM4558`, `RC4558`, `NE5532`, `LM308`, `LM741`, `UA741`, `LF356`, `MC33172`, `OP07`, `OPA2134`, `OPAMP2` |
| `.include "tubes"` | `12AX7`/`ECC83`, `12AT7`/`ECC81`, `12AU7`/`ECC82`, `12BH7`, `6SL7`, `EL34`, `EL84`, `6L6`, `5881`, `6V6`, `KT66`, `KT77`, `6550` (plus `*PAIR` variants) |
| `.include "special"` | `VTL5C3`, `BULB`, `LM13700`, `MN3005`, `MN3007`, `MN3207`, `PT2399`, `SPRING4AB`, `CD4093`, `CD4017`, `CD4024_Q1`/`Q2`, `CD4046_VCO`/`PHASE`, `IRON_LARGE`/`SMALL` |
| `.include "speakers-8"` / `"speakers-16"` | Full 10-option reactive speaker load menu (`Speaker` button) wired to node `OUT` |

*(You can also `.include "local_file.txt"` for files in the same folder as your `pedal.txt`.)*

---

## 5. Testing, Auditioning, and Exporting Back to LTspice

Build the CLI runner once (only needed once, not when editing `pedal.txt` files):
```bash
python build.py render
```

### Quick health check + DC operating point (`.op`)
```bash
python tools/test_pedal.py "pedals/Boosts and overdrives/My Drive/pedal.txt" --op
```
This tests your circuit at quiet (0.05 V), normal (0.5 V), and hot (3 V) guitar levels, prints DC node voltages, checks `stuck == 0`, reports CPU load, and suggests a `.volts` output scale if the signal is hotter than ±5 V. You can pass knob overrides, pickup presets, or 2× oversampling:
```bash
python tools/test_pedal.py my_pedal/pedal.txt Drive=1 Tone=0.7 --pickup humbucker --twice
```

### Audition with a dry guitar WAV & compare against LTspice
1. In LTspice, export your simulation output as a WAV using a SPICE directive:
   ```spice
   .wave "ltspice_out.wav" 16 48000 V(out)/5
   ```
   *(Divide by the same `.volts` output full scale — 5 for pedals — so 0 dBFS matches!)*
2. Render the exact same dry WAV through Pedal Box and compare:
   ```bash
   python tools/test_pedal.py my_pedal/pedal.txt --wav dry.wav wet.wav --compare ltspice_out.wav
   ```
   This writes a 32-bit float `wet.wav` you can listen to and prints waveform **ESR (%)**, RMS level difference (dB), and **worst 1/3-octave band difference (dB)** against LTspice.

### Open any existing Pedal Box model in LTspice
To inspect an existing pedal or amp in LTspice (for `.ac` Bode plots, `.op` bias checks, or waveform probing):
```bash
python tools/export_ltspice.py "pedals/Boosts and overdrives/TS9/pedal.txt" Drive=0.8 Tone=0.6 --ac -o ts9.cir
```
Open `ts9.cir` directly in LTspice and click **Run**. You can also pass `--wav-in dry.wav --wav-out ltspice_out.wav` to generate a reference WAV for `test_pedal.py --compare`.

---

## 6. Troubleshooting Common Errors

| Error / Symptom | Likely Cause & Fix |
|---|---|
| `the circuit has a part that is not connected` | A floating node with no DC path to ground (e.g. two capacitors in series with no bleed resistor, or an unconnected switch throw). Add a `1Meg`–`10Meg` resistor to ground or check node spelling. |
| `no resting point found` | Extreme DC operating point (e.g. positive feedback latch, op-amp without DC feedback path, or shorted supply). Check your op-amp pin order (`plus`/`minus` swapped turns negative feedback into positive feedback!) and verify `.op` in LTspice. |
| `the output is grounded` | The node named in `.out` is shorted to `0`/`gnd` (check closed switches `S` at their starting position). |
| `too many transistors, tubes and diodes at once` | Stage exceeded 48 junctions. Replace any multi-transistor vendor op-amp `.subckt` with the 2-diode model above, or gate unused channels/EQ with `.only`. |
| **Output is silent** | Check `.in` / `.out` node names (case-insensitive, must match circuit), switch positions, or a missing `V` supply source. Run `test_pedal.py --op` to inspect bias voltages stage by stage. |
| **Harsh digital clipping in DAW** | Circuit output swings beyond ±5 V (typical for tube preamps/amps or boosted pedals). Check peak volts in `test_pedal.py` and set `.volts 5 <peak*1.3>`. |
| **Knob works backwards** | Swap the `low` and `high` nodes on that `P` line (`P name low wiper high value taper Knob`). |
| **High CPU load** | See [OPTIMIZATION.md](OPTIMIZATION.md): use `.model ... SPRING` for spring reverbs, `.only` for bypassed EQ/channels, ideal `V` sources for regulated rails, and avoid unnecessary vendor subcircuits. |
