# Building Pedals & Amps by Hand (LTspice Guide)

If you already know how to draw and simulate a circuit in **LTspice** (or ngspice/KiCad), you can build working Pedal Box models by hand — **no C++ and no plugin rebuild required**. Drop a `pedal.txt` into a folder inside `pedals/`, click the pedal name in the plugin, and play it immediately.

This guide covers:
1. [10-minute workflow from LTspice](#1-10-minute-workflow-from-ltspice)
2. [LTspice → Pedal Box translation cheat sheet](#2-ltspice--pedal-box-translation-cheat-sheet)
3. [Complete annotated example](#3-complete-annotated-example)
4. [Copy-paste verified parts library](#4-copy-paste-verified-parts-library)
5. [Testing, auditioning, and comparing against LTspice](#5-testing-auditioning-and-comparing-against-ltspice)
6. [Troubleshooting common errors](#6-troubleshooting-common-errors)

For CPU performance tips on big multi-stage amps, see [OPTIMIZATION.md](OPTIMIZATION.md).

---

## 1. 10-Minute Workflow from LTspice

1. **Draw & verify your circuit in LTspice** as usual (check `.op` DC bias voltages and a quick `.tran` sine wave so you know the schematic itself works).
2. **Export the netlist**: in LTspice choose **View → SPICE Netlist**, then right-click → **Save As** (e.g. `my_drive.net`).
3. **Convert to a starter `pedal.txt`**:
   ```bash
   python tools/import_ltspice.py my_drive.net -o "pedals/Boosts and overdrives/My Drive/pedal.txt" --name "My Drive"
   ```
   The converter strips LTspice-only directives (`.tran`, `.op`, `.backanno`, `.lib`), expands `.param` constants and inline `Rser`/`Rpar`, converts `µ` → `u` and `SINE` → `SIN`, swaps common op-amp names (`TL072`, `JRC4558`, `NE5532`, `LM308`, `LM741`) for Pedal Box's fast 2-diode op-amp model, lays out `.knob` coordinates automatically, and prints line-numbered warnings for anything that needs manual attention (such as `B`-sources or tube subcircuits).
4. **Replace any two-resistor pots with `P` lines** and review any warnings from step 3.
5. **Validate DC bias, stability, level, and CPU** (build `out/render.exe` once with `python build.py render`):
   ```bash
   python tools/test_pedal.py "pedals/Boosts and overdrives/My Drive/pedal.txt" --op
   ```
6. **Play it in your DAW**: pick **My Drive** from the Pedal Box menu. While tweaking `pedal.txt`, click the pedal name at the top → **Read this pedal's file again** to hot-reload your changes without leaving the DAW.

---

## 2. LTspice → Pedal Box Translation Cheat Sheet

| Concept | In LTspice | In Pedal Box (`pedal.txt`) |
|---|---|---|
| **Audio input** | `V1 in 0 SINE(0 0.5 440)` | Delete `V1`; add `.in SRC` and `RSOURCE SRC in 1k` |
| **Audio output** | Probe node `out` | Add `.out out` and `RLOAD out 0 1Meg` |
| **Full-scale volts** | Raw volts in waveform viewer | Default ±5 V; for loud amps add `.volts 5 80` (5 V in, 80 V out = 0 dBFS) |
| **Potentiometer** | Two resistors `{R*k}` and `{R*(1-k)}` or `.subckt pot` | `.knob Drive -20 20 0.5` and `P1 low wiper high 100k 15A Drive` *(pin order: **low wiper high**!)* |
| **Pot tapers** | Manual formula | `B` (linear), `15A` (standard audio log), `15C` (reverse log), `A`/`C` (smooth 12% log) |
| **Switches** | Manual jumper or `S` VSWITCH | `.switch Clip 20 20 "Si" "Si" "LED"` + `S1 a b Clip "Si"` or `.only Clip "LED"` … `.always` |
| **Op-amps** | 30-transistor vendor `.subckt` | Lightweight 2-diode `.subckt` (see [Section 4](#op-amps-lightweight-2-diode-models)) |
| **Vacuum tubes** | Koren `.subckt` using `B`-sources | Built-in `U` / `T` parts + `.model ... DZTRIODE` / `TRIODE` / `PENTODE` |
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

Here is a complete, ready-to-play soft-clipping overdrive pedal (similar to a minimal Tube Screamer) showing every section of a `pedal.txt`:

```spice
* Simple soft-clipping overdrive example
.pedal "Simple Overdrive"
.version 1
.about "Hand-built 9 V soft-clipping overdrive"
.size 56 111
.led 0 -13
.foot 0 -40
.in SRC
.out OUT

*       name     x mm   y mm  start (0..1)
.knob   Drive   -16     32    0.5
.knob   Tone      0     10    0.5
.knob   Level    16     32    0.5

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
PDRV M1   CLIP  CLIP  500k 15A Drive   ; rheostat: low=M1, wiper=high=CLIP (50k min via R3)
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

* Lightweight 2-diode op-amp (pin order: plus minus out vcc vee)
.subckt JRC4558 plus minus out vcc vee
Rin plus minus 1e9
Ggain 0 stage plus minus 1m
Rgain stage 0 1e8
Cgain stage 0 5.305e-11
Vhigh vcc top 1.8
Dhigh stage top opamp_limit
Vlow bottom vee 1.8
Dlow bottom stage opamp_limit
Gout 0 out stage out 0.01
.ends

.model opamp_limit D IS=1e-14 N=1
.model 1N4148 D IS=2.52n N=1.752 RS=.568 CJO=4p M=.4 TT=20n
```

> **Note on pot wiring (`P name low wiper high value taper Control`)**:
> At `0` (counter-clockwise) the wiper is at `low`; at `1` (clockwise) the wiper is at `high`.
> If a knob works backwards, swap its `low` and `high` nodes.

---

## 4. Copy-Paste Verified Parts Library

All models below are taken directly from verified circuits in `pedals/`.

### Diodes
```spice
.model 1N4148 D IS=2.52n N=1.752 RS=.568 CJO=4p M=.4 TT=20n
.model 1N34A  D IS=.2u N=1.3 RS=7 CJO=.5p VJ=.1 M=.27          ; germanium
.model 1N5817 D IS=3.2u N=1.04 RS=.05 CJO=190p                 ; Schottky
.model redLED D IS=1.5e-19 N=1.84 RS=3 CJO=30p                 ; red LED clipper (~1.7 V)
```

### BJTs (`Q name collector base emitter model`)
```spice
.model 2N3904 NPN IS=6.734f VAF=74.03 BF=416.4 NE=1.259 ISE=6.734f IKF=66.78m BR=.7371 NC=2 RC=1 CJC=3.638p MJC=.3085 VJC=.75 CJE=4.493p MJE=.2593 VJE=.75 TR=239.5n TF=301.2p RB=10
.model 2N3906 PNP IS=1.4f BF=200 VAF=19 IKF=80m RB=10 RC=2.5 CJE=8p CJC=9.7p TF=.18n TR=34n
.model 2N5088 NPN IS=5.9e-15 BF=1120 VAF=62 IKF=15m ISE=5.9e-15 NE=1.39 RB=10 RC=1.6 CJE=5p CJC=4p TF=.82n TR=5n
.model 2N5089 NPN IS=5.911f VAF=62.37 BF=1122 NE=1.394 ISE=5.911f IKF=14.92m BR=1.262 NC=2 RC=1.61 CJC=4.017p MJC=.3174 VJC=.75 CJE=4.973p MJE=.4146 VJE=.75 TR=4.673n TF=821.7p RB=10
.model BC549C NPN IS=1.822E-14 BF=600 NF=.9932 ISE=2.894E-16 NE=1.4 IKF=.1357 VAF=82 NR=.9931 ISC=1.784E-14 NC=1.4 BR=10.04 IKR=.105 VAR=17 RB=10 RE=.649 RC=.7014 CJE=1.244E-11 VJE=.7579 MJE=.3656 TF=4.908E-10 CJC=3.347E-12 VJC=.5463 MJC=.391
```

### JFETs (`J name drain gate source model`) & MOSFETs (`M name drain gate source bulk model`)
```spice
.model J201    NJF VTO=-.67 BETA=1m LAMBDA=5m IS=30f CGS=4p CGD=4p RD=5 RS=5
.model 2N5457  NJF VTO=-1.372 BETA=1.125m LAMBDA=2.3m IS=1e-14 CGS=3p CGD=6p PB=1
.model BS170   NMOS LEVEL=1 VTO=1.824 KP=0.1233 IS=1e-15
.model 2N7000  NMOS LEVEL=1 VTO=1.96 KP=0.109 IS=8e-14
```

### Op-Amps (Lightweight 2-Diode Models)
> **Watch the pin order!**
> - Pedal Box convention: `.subckt TL072 plus minus out vcc vee`
> - LTspice `opamp2.asy` symbol: `.subckt TL072 plus minus vcc vee out`
>
> `tools/import_ltspice.py` defaults to LTspice's `opamp2` pin order automatically.

```spice
* TL072 (2.5 MHz, stops ~2.1 V from rails, 100 ohm output)
.subckt TL072 plus minus out vcc vee
Rin plus minus 1e9
Ggain 0 stage plus minus 1m
Rgain stage 0 1e8
Cgain stage 0 6.366e-11
Vhigh vcc top 2.1
Dhigh stage top opamp_limit
Vlow bottom vee 2.1
Dlow bottom stage opamp_limit
Gout 0 out stage out 0.01
.ends
.model opamp_limit D IS=1e-14 N=1
```
To make other op-amps, just adjust `Vhigh`/`Vlow` (headroom) and `Cgain` (`Cgain = 1e-3 / (2*pi*GBW)`):
- **JRC4558 / NJM4558** (~3 MHz): `Vhigh=1.8`, `Vlow=1.8`, `Cgain=5.305e-11`
- **NE5532** (~10 MHz): `Vhigh=2.1`, `Vlow=2.1`, `Cgain=1.592e-11`
- **LM308** (~1 MHz): `Vhigh=2.0`, `Vlow=2.0`, `Cgain=1.592e-10`
- **LM741** (~1 MHz): `Vhigh=2.2`, `Vlow=1.9`, `Cgain=1.592e-10`, `Gout=0.01333`

### Vacuum Tubes (`U name plate grid cathode model` or `U name plate grid screen cathode model`)
```spice
* 12AX7 / ECC83 (Dempwolf & Zoelzer DAFx-11; add CGP 1.7p, CGK 1.6p externally if needed)
.model ecc83 DZTRIODE(G=2.242e-3 MU=1.032e2 GAMMA=1.26e0 C=3.4e0 GG=6.177e-4 XI=1.314e0 CG=9.901e0 IG0=8.025e-8)

* 12AT7 / ECC81 (Koren triode)
.model ecc81 TRIODE(MU=71.9 EX=1.1 KG1=344.4 KP=267.7 KVB=1684)

* Power pentodes (with Reefman screen-current redistribution VS1/VS2)
.model el34 PENTODE(MU=11.55 EX=1.35 KG1=650.2 KG2=1420 KP=51.85 KVB=25.4 VS1=8 RGK=1e3 VG=1 KN=1)
.model 6l6  PENTODE(MU=10.4 EX=1.248 KG1=785.1 KG2=4355 KP=37.12 KVB=35.19 VS1=4.4 RGK=1e3 VG=1 KN=1)
.model 6v6  PENTODE(MU=9.285 EX=1.395 KG1=2720 KG2=11000 KP=55.22 KVB=29.79 VS1=74 VS2=25 RGK=1e3 VG=1 KN=1)
.model el84 PENTODE(MU=19.56 EX=1.35 KG1=593 KG2=1750 KP=131.34 KVB=17.5 VS1=8 VS2=14 RGK=1e3 VG=1 KN=1)
```

### Native Spring Reverb Tank & Reactive Speaker Load
```spice
* Native 100-section SIMD spring reverb tank (A name out+ out- in+ in- model)
ATANK ret 0 drv 0 spring4ab
.model spring4ab SPRING T1=33m T2=41m DECAY=2.8 FC=4300 CHIRPS=100 A=.75 DAMP=10.6k RIPPLE=.12 HIGH=.008 GAIN=.116

* Reactive 8-ohm 12" guitar speaker load (resonance ~95 Hz, 6.7 ohm voice coil)
RSP1 spk spa 6.7
LSP1 spa spb 600u
RSP2 spa spb 24
RSP3 spb 0 35
LSP2 spb 0 15m
CSP1 spb 0 187u
```

---

## 5. Testing, Auditioning, and Comparing Against LTspice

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
