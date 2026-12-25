# Tester Design Review (R2)

Review of the R2 component tester design (`033175c`–`12aeb29`) covering the schematic (`tester/board/draw.py`), firmware (`tester/firmware/firmware.ino`), measurement/fitting software (`tester/tester.py`, `tester/parts.py`), and simulator/checks (`tester/sim/sim.cpp`, `tester/check.py`).

## 1. What Changed in R2 and How It Looks

R2 made substantial, well-targeted improvements over R1:

- **Independent E dividers (`R28/R29/C16 -> S_EC` and `R38/R39/C18 -> S_EB`)**: Eliminates the R1 `IC3`/`IC4` ADC crosstalk bug on a shared unbuffered `6 kΩ` `S_E` node, while keeping symmetric `6 kΩ` source impedance on both inputs (`A1` and `A3`) of each `ADS1115` so common-mode loading cancels differentially. Arguably cleaner than buffering `S_E` alone.
- **Unconditional hardware current limiters (`R7 = 1.5 kΩ` 250 mW on C, `R14 = 33 kΩ` on B)**: Guarantees `< 8.9 mA` combined return current at 12.6 V into a dead short even if the PC hangs, firmware stalls, and both relays weld shut. As a big side benefit, shrinking the collector middle-to-low step from `100×` (`10 kΩ -> 100 Ω`) to `7.6×` (`11.4 kΩ -> 1.5 kΩ`) lifted sense voltages by `15×` around `100 µA`, cutting simulated germanium PNP gain error from `2.5%` to `1.35%` and open-base leakage error from `3.2%` to `1.76%`.
- **Pre-drive passive power/current bounding and thermal drift checks**: `bias()` now bounds worst-case passive load power $V^2/(4R)$ *before* driving, starts voltage-mode probes on the middle range (`11.4 kΩ` / `124 kΩ`) instead of the low range, checks for stuck relays on the `1 MΩ` range before closing any contacts, tracks cooling energy across intermediate retries, enforces stricter `--ge` limits (`4.5 mA`, `7 mW`), polls temperature every 20 points, and runs 3× `1 V` leakage anchor checks on germanium parts to catch die self-heating that the external NTC lags behind.
- **Hardened firmware and simulator checks**: `RELAY_MS = 15` ms wait on both open and close, rejection of conflicting relay masks, retryable `zero()` on I²C failure, `REVISION = 2` lockout against stale calibrations, `R30` upgraded to 0.1% with `--ref-c` offset calibration, keyed shrouded IDC headers (`J3` 2×3, `J4` 2×5) plus `A6`/`A7`, and automated schematic/short/load assertions in `check.py`.

Overall, R2 turned a fragile stripboard-derived circuit into a much safer, better-verified instrument. The main remaining concerns are **(a) new compliance limits introduced by `R7 = 1.5 kΩ` and `bound`**, **(b) hardware/firmware details not yet addressed before PCB layout**, and **(c) whether to upgrade the ADC before routing**.

---

## 2. New Trade-Offs & Issues Introduced in R2

### 2.1 `R7 = 1.5 kΩ` starves medium-current JFETs (including priority parts) and LEDs
At `1.5 V/mA`, `R7` consumes most of the `9.1 V` collector drive span (`TOP = 10.1 V`, `E = 1.0 V`) well before `6 mA`:
- **JFETs**: When `measure()` raises `E` to `off + 0.4 V` to generate negative `V_GS`, remaining drain headroom is `10.1 - E`. For a typical `2N5458` (`I_DSS = 5 mA`, `V_p = 3.5 V`, `E = 3.9 V`), only `6.2 V` remains above `E`: at `V_DS = 3.5 V` (just entering saturation), `R7` allows at most `(6.2 - 3.5) / 1500 = 1.8 mA`. For a `2N5952` (`I_DSS = 4–8 mA`, `V_p = 1.3–3.5 V`), `6 mA × 1.5 kΩ = 9.0 V` exceeds the entire headroom, pinning $V_{GS} = 0$ deep in triode (`V_DS < 1 V`). Both `2N5458` and `2N5952` are on the *Which parts to measure first* list, and `check.py` did not expose this because its simulated `2N5457` (`2.1 mA`, `-1.37 V`) and `2N5460` (`3.5 mA`, `-2.4 V`) sit at the low end of their specs.
- **LEDs & high-$V_{CE}$ BJTs**: At `5.5 mA`, `R7` drops `8.25 V`, leaving only `0.85 V`—so red LEDs (`1.8 V`) cap at `4.8 mA` and blue/white LEDs (`3.2 V`) cap at `3.9 mA`. BJTs at `V_CE = 7 V` cap at `1.4 mA`.
- **Add-on boards on `J3`**: Testing op-amp or `CD4069` output swing under load becomes very limited when `PIN_C` has a fixed `1.5 kΩ` output impedance and `PIN_B` has `33 kΩ` (`255 µA` max).

**Suggestions:**
- Add a realistic medium-current JFET (e.g., `2N5458` at `I_DSS = 5.5 mA, V_TO = -3.2 V` or `2N5952` at `6 mA, -2.5 V`) and a red LED to `check.py` so compliance loss is visible in simulation.
- Consider relaxing `R7` to **`1.0 kΩ`** (or **`680–820 Ω`**) if you are comfortable with `12–18 mA` worst-case dead-short fault current (still safe for a 250 mW 1206 resistor and `LMC6484`, while software continues enforcing `9 mA` / `4.5 mA`). Alternatively, keep `1.5 kΩ` for discrete safety and document explicitly that JFETs above `~3 mA` `I_DSS` will only be measured in triode near $V_{GS} = 0$ (and rely on the lower-$I_D$ points for the fit).
- On Base, `R14 = 33 kΩ` caps $I_B$ at `~255 µA`, which is fine for small-signal guitar-pedal bias points, though dropping to `10–15 kΩ` would allow deeper BJT saturation sweeps if needed.

### 2.2 Pre-drive `bound` + fixed `0.9 V` `pick()` threshold prematurely clamps germanium `V_CE = 7 V` points
In `tester.py`:
- `pick(k, current, 0.9)` switches Collector from `11.4 kΩ` to `1.5 kΩ` as soon as `I_C > 79 µA`.
- With `--ge` (`power_limit = 7 mW`), the worst-case passive-load bound `f^2 / (4 * 1500) <= 0.95 * 0.007` clamps total Collector drive `f` to **`6.32 V`** (`sqrt(39.9)`).
- As a result, any germanium BJT point above `79 µA` requesting `V_CE = 7 V` gets clamped down to `~6.1 V` and immediately exits the `bias()` loop (`scale > 1`), even when the transistor is only dissipating `~0.6–1 mW`. The same clamp caps `1N34A` forward current at `~3.9 mA` instead of `4.0 mA`.

**Suggestion:**
- Make `pick()` headroom-aware: stay on `11.4 kΩ` whenever `abs(current) * R < min(available_headroom - 0.5, 4.0)` V (e.g., up to `~200 µA` at `V_CE = 7 V`, where `9.3^2 / (4 * 11400) = 1.9 mW << 7 mW`, and up to `~350 µA` at low `V_CE`).
- Keep the strict `V^2/(4R)` cap on `turn == 0` (blind initial probe), or relax it once a measurement on the current point confirms the DUT is high-impedance (e.g., an active-region BJT collector where `I_C` is set by `I_B`, not `V_CE / R`).

### 2.3 `board.py` needs updating before layout
`tester/board/board.py` still predates R2: it expects the single `S_E` net, old `1×5` / `1×8` footprints and silkscreen labels for `J3`/`J4`, and does not include `R38/R39/C18` or the new high-Z nets (`CL`, `CMID`, `BL`, `BMID`).

---

## 3. Remaining Pre-Layout Hardware Improvements

1. **Add overvoltage protection on the 12 V input**
   - `LMC6484` abs max is `16 V`, and guitar-pedal workbenches commonly have `18 V` supplies in the exact same 2.1 mm barrel plug.
   - You already have a `0.2 A` resettable PTC fuse (`F1`). Adding a `13 V` or `14 V` TVS/Zener (e.g. `SMBJ13A` or `BZT52C13` / 15 V TVS rated to hold until `F1` trips) from `V12` to `GND` turns `F1` into overvoltage protection for pennies.

2. **Move `K1..K4` to 12 V coils on `V12`**
   - Currently `K1..K4` are `5 V` `G6K-2F-Y` relays (`21.1 mA` each, `4.0 V` must-operate) powered from the Nano's USB `+5V` pin. Behind a Nano's USB Schottky diode, `+5V` typically sits at `4.4–4.7 V` (leaving tight margin above `4.0 V` once `2N7002` drop is included), and `42 mA` relay transients share the same rail as both ADCs and the DAC.
   - Switching to **`G6K-2F-Y DC12`** (`9.1 mA`, `9.6 V` must-operate, same footprint, `2N7002` and `1N4148W` unchanged) powered from `V12` (`~11.6 V`) removes all relay transients from `+5V` and adds solid operating margin.

3. **Minimize high-Z leakage area and flux traps on range 0 (`1 MΩ`)**
   - When `K1..K4` are open, `CL`, `CMID`, `BL`, and `BMID` are only `1.5 kΩ` / `33 kΩ` away from `PIN_C` / `PIN_B`, so surface leakage on any of those four nets is indistinguishable from DUT leakage.
   - **Schematic tweak**: Put `R6` (`10 kΩ`) and `R13` (`100 kΩ`) on the **`CD`/`BD` side** of `K1`/`K3` (`CD -> R6 -> K1 pins 3,6` and `K1 pins 4,5 -> CL`). When `K1`/`K3` are open, `R6`/`R13` and `CMID`/`BMID` sit on the low-Z driver side, leaving only the relay `NO` pins (`4,5`, farthest from the coil) on `CL`/`BL`.
   - **Layout rules**: Include `CL` and `BL` (plus `CMID`/`BMID` if kept on the high-Z side) in the `0.5 mm` `Pins` netclass and high placement weight, keep ground pour clear underneath them, and consider routing **driven guard rings from `CF` and `BF`** around `PIN_C`/`CL` and `PIN_B`/`BL`.
   - **Shrouded `J3` flux risk**: On a hand-soldered shrouded `2×3` IDC header, rosin/no-clean flux traps easily under the plastic shroud between `PIN_C`/`PIN_B` (pins 1, 3) and the adjacent `GND` row (pins 2, 4). Plan to clean aggressively under `J3` (ultrasonic/IPA brush), or use a removable jumper / unshrouded keyed connector if sub-nanoamp leakage shows up on the prototype.

4. **Wire `ADS1115` `ALERT/RDY` pins to the Nano, and protect `J4` MCU pins**
   - `IC3` pin 2 and `IC4` pin 2 (`ALERT/RDY`) are currently NC while Nano pins `D9–D13` and `A0–A3` are unused. Wiring `ALERT/RDY` to `D9` and `D10` costs two traces and unlocks exact conversion-ready reads instead of blind `1250 µs` polling.
   - Add `1–4.7 kΩ` series protection resistors (or clamp diodes) on `A6`, `A7` (and optionally `D7`, `D8`) before `J4` so an add-on running at `9–12 V` (such as the `CD4046` VCO in the Flock) cannot easily damage the Nano if a level shifter is omitted or miswired.

5. **Check `G6K-2F-Y` thermal EMF during first-board validation**
   - Unlike specialized low-thermal reed relays, the `G6K-2F-Y` dissipates `100 mW` continuously in a tiny package next to the contacts. With R2's larger sense resistors (`1.5 kΩ` / `33 kΩ`), `20–30 µV` of contact thermal EMF is tiny (`< 0.03%` at `100 mV` drop), which is another nice win of R2—still worth verifying on step 3 of the first-board checks after holding a relay energized for 30 s.

---

## 4. Remaining Firmware & Software Improvements

1. **Fix asynchronous `ADS1115` polling (`firmware.ino` + `sim.cpp`)**
   - `measure()` runs both `ADS1115` chips in continuous `860 SPS ± 10%` (`774–946 SPS`) mode and polls every `1250 µs` (`800 Hz`). Below `800 SPS` it double-reads samples; above `800 SPS` it skips 1–3 conversions per 20 ms cycle, reducing 50 Hz rejection. Also, `delay(3)` after changing the mux is tight against a worst-case `2.58 ms` two-conversion settling window at `774 SPS` (`sim.cpp` declares `tick[k]` on line 24 but never uses it).
   - **Fix**: Either use the `ALERT/RDY` pins (with `D9`/`D10`) to read every genuine conversion over a 20 ms window, or increase mux settling to `4–5 ms` and simulate the actual `tick[k]` asynchronous sampling in `sim.cpp` to verify worst-case 50 Hz rejection.

2. **Stop ignoring the ADC saturation (`full`) flag (`tester.py:44`)**
   - `firmware.ino` already computes and returns `full` (per-sample `±32767` clipping), and `tester.py` discards it with `_`. Strong 50 Hz hum on the `1 MΩ` range can clip peaks in `PGA 5` while the average stays below `31000`, rectifying into a DC offset. Step `r` down (`r - 1`) whenever `full == '1'`.

3. **Small cleanups in `tester.py` and `parts.py`**
   - **Trim algebra (`tester.py:57–58`, `146`)**: `cal['link']` and `cal['empty']` are recorded untrimmed, so apply `(v[k] - (o + s*self.force[2])) / trim` (and similarly for `d[k]`) instead of dividing before subtracting the untrimmed offset.
   - **Redundant thermometer read (`tester.py:63`)**: `temperature()` calls `self.raw((6, 6), 2, 1)` twice and discards one channel each time. Replace with `(a, b), _ = self.raw((6, 6), 2, 1)` so both channels are captured simultaneously in half the time.
   - **Fail fast on backwards BJTs (`tester.py:166–169`)**: Run the `1 V` gain/polarity check *before* the `V_CE = (.3, 1, 3, 7)` leakage sweep so a reversed or wrong-polarity transistor exits immediately instead of spending ~10 s sweeping leakage first.
   - **Temperature scaling of `LEAK` and PGA-aware `sv` (`parts.py`, `tester.py:121`)**: `LEAK` (`R_..._leak`) is not scaled from ambient to 27 °C, even though real germanium voltage-dependent leakage rises quickly with temperature—either scale it or note in the `fit` output that `R_..._leak` is at the measured room temperature. Also, `sv = 2e-4` is slightly optimistic on `PGA 1` (`312 µV/LSB` referred to the pin); scaling `sv` with `FULL[gv]` would make the whitening weights more faithful at high `V_CE`.
   - **MOSFET support**: PedalBox uses `BS170` in Fulltone OCD and MOSFET Overdrive. The R2 hardware already supports enhancement-mode N- and P-MOSFETs (`V_GS` up to `8 V`) with zero hardware changes—only software support in `tester.py` and `parts.py`.

---

## 5. Larger Architectural Alternatives Still Worth Weighing Before Routing

Because the PCB is not laid out yet, two bigger upgrades remain easy to consider now and hard to retrofit later:

1. **Swap the two `ADS1115`s for two `ADS1219`s (highest leverage PCB upgrade)**
   - The `ADS1115` is a great stripboard breakout chip, but on a JLCPCB SMT board, two **`ADS1219`** chips (24-bit, I²C, 4-ch, integrated high-Z rail-to-rail buffers, native **simultaneous 50/60 Hz rejection at 20 SPS** with single-cycle settling) eliminate four headaches at once:
     - **No PGA switching** (`~2 µV` RMS noise at Gain 1 beats `ADS1115` at `PGA 5`, removing `cal['trim']` and autoranging loops).
     - **High-Z buffered inputs** (eliminates the `710 kΩ` input-impedance loading math and divider sensitivity).
     - **True 80+ dB 50 Hz and 60 Hz rejection** (eliminates the 800 Hz polling hack and works in both 50 Hz and 60 Hz regions).
     - **More margin for a smaller `R7`**: Because low-millivolt sense resolution improves dramatically, you can drop `R7` (e.g., to `470 Ω` or `1 kΩ`) to recover JFET/LED compliance without losing low-current accuracy.

2. **Grounded emitter + bipolar supply (`±12 V` or `±15 V` with `OPA4197`)**
   - Only worth the extra power-supply complexity if you need to measure high-$V_p$ JFETs (`2N5457`/`2N5458`/`2N5460` above `4.8 V` pinch-off) at realistic `9–15 V` $V_{DS}$, or want clean `±10 V` compliance for 16–18 V preamp JFETs (Figment, Mofeta) and 9 V op-amp add-ons without per-add-on regulators. Otherwise, staying single-supply is much simpler.
