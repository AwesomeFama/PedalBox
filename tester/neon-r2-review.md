# Tester Board Design Review (R2 — Commit `62ab500`)

Follow-up review of the latest R2 tester revision (`f3e831a`–`62ab500`), focusing on everything added since [Neon-review.md](Neon-review.md) (`1666900`): the automated PCB layout and JLCPCB export script ([board/board.py](board/board.py)), schematic/hardware updates ([board/draw.py](board/draw.py), [wiring.svg](wiring.svg)), the schematic-vs-simulator verifier ([circuit.py](circuit.py)), and the new pre-sweep safety, identification, and fitting logic ([tester.py](tester.py), [parts.py](parts.py)), plus the highest-priority open items before ordering boards.

---

## 1. What Improved Since the Last Review

The commits between `1666900` and `62ab500` closed several major risks and raised the bar on verification:

- **Schematic-to-simulator proof ([circuit.py](circuit.py))**: Solving `board/draw.py` directly with `firmware.ino`'s pin numbers against `tester-sim.exe 0` across 128 states—and verifying that all 835 single-fault schematic mutations are caught—eliminates an entire class of schematic/simulator drift bugs.
- **5-hole `C B E C B` test socket (`J2`) & pluggable thermistor (`J6`)**: Any pinout order fits without bending leads across each other, and moving the NTC onto a 2-pin JST XH plug with an unplugged check makes thermal contact realistic across TO-92, TO-18/TO-39 cans, and glass diodes.
- **Pre-sweep self-checks & part identification (`lines()`, `ranges()`, `identify()`, `cal['between']`)**: Checking 12 V rails, cross-checking adjacent sense ranges through the part itself, detecting a forgotten `CAL` jumper wire, catching backwards/miswired/wrong-type parts at ≤ 1 V / 1 mA / 1 mW, and subtracting calibrated pin-to-pin leakage are all big usability and safety wins.
- **Honest model reporting (`as_measured()`, `at_limit()`, `off_by()`, `--anyway`)**: Printing both the 27 °C and measurement-temperature lines, preserving `VAR`/`IKR` from `--like`, and withholding poor fits by default keeps bad `.model` lines out of pedals.
- **End-to-end R2 PCB script ([board/board.py](board/board.py))**: Places R2 on 100 × 80 mm (JLCPCB cheapest tier), routes via Freerouting, pours stitched ground planes, checks DRC with schematic parity, exports Gerbers/BOM/CPL, and already caught the `IC5` (`MCP4728`, `C108207`) MSOP-10 rotation error (`62ab500`).

---

## 2. PCB Layout & JLCPCB Manufacturing Issues (`board/board.py`)

Because `board.py` has not been reviewed or previewed on JLCPCB yet, these are the most important items to resolve before ordering boards.

### 2.1 Ground pour right up to high-Z nodes (`PIN_C`, `PIN_B`, `CL`, `BL`, `CMID`, `BMID`)—and hidden pin-to-GND leakage
In [board/board.py](board/board.py#L65) and [board/board.py](board/board.py#L202-L205):
- `F.Cu` and `B.Cu` ground zones span the entire board (`0.5 mm` from the edge) with only `0.5 mm` lateral clearance to the `Pins` netclass and **full `GND` pour directly underneath** on `B.Cu` (and right around the `J2`/`J3` through-hole pads on both layers).
- On range 0 (`1 MΩ`), any flux residue or humidity bridging `0.5 mm` from `PIN_C`, `PIN_B`, `CL`, `BL`, `CMID`, or `BMID` to the adjacent `F.Cu` ground pour creates a **pin-to-GND** leak.
- Worse, in [tester.py](tester.py#L133-L155), `calibrate()` only checks `worst > DIRTY` (`100 MΩ`) on `cal['between']` (pin-to-pin C-E, C-B, B-E). Any pin-to-GND leak below `~60 MΩ` (`< 0.1 V` drop on `1 MΩ` at `6 V`) passes `apart`, gets **silently absorbed into `cal['empty']`'s slope `s`**, and reports `"over 100 Gohm"` for `cal['between']`—even though that humid flux film will drift between calibration and measurement.

**Improvements:**
- Add a copper-pour keepout (`F.Cu` and `B.Cu`) around the high-Z region (`J2` pins 1, 2, 4, 5, `R5`/`R6`/`R7`/`R40`, `R12`/`R13`/`R14`, `IC2` pins 3 & 5, and `K1`–`K4` contact sides), or—even better—surround `PIN_C`/`CL` and `PIN_B`/`BL` with **driven guard rings from `CF` and `BF`**.
- Move `R6` (`10 kΩ`) and `R13` (`100 kΩ`) to the `CD`/`BD` (driver) side of `K1`/`K3` so `CMID` and `BMID` are disconnected from `CL`/`BL` when the relays are open (still open from [Neon-review.md](Neon-review.md) §3.3).
- Keep `F.Cu` pour back from `IC1`'s inverting inputs (`CM`, `BM`, `EM`) to minimize feedback-node stray capacitance.

### 2.2 CPL rotation table (`TURN`) is still keyed by package, and `D_SOD-123` (`D1`–`D5`) polarity is unguarded
In [board/board.py](board/board.py#L318-L328):
```python
TURN = {'SOT-23': 180, 'SOIC-14_3.9x8.7mm_P1.27mm': 270, 'VSSOP-10_3x3mm_P0.5mm': 270, 'Relay_DPDT_Omron_G6K-2F-Y': 270}
```
- The comment explicitly notes *"It goes by the part, not the package: IC5's MSOP-10 (C108207) needs no turn, the ADS1115's VSSOP-10 does"*, yet `TURN` is still keyed by `pack(r_)` (footprint name) instead of `P[r_]['lcsc']`. Substituting an out-of-stock LCSC part in the same package can silently flip its orientation.
- **`D1` (`B5819W`, `C8598`) and `D2`–`D5` (`1N4148W`, `C81598`)** both use `D_SOD-123` and are omitted from `TURN` (defaulting to `0°`). Comparing EasyEDA footprints *by pad number* is a notorious trap for diodes because some EasyEDA diode symbols/footprints number Pin 1 = Anode (opposite KiCad's Pin 1 = Cathode). A backwards `D1` merely blocks 12 V (caught at `JP1`), but **backwards `D2`–`D5` short `+5V` through `Q1`–`Q4` to `GND` the moment any relay energizes**.
- In the generated BOM ([board/board.py](board/board.py#L322-L325)), both 0.1% thin-film resistors (`C95204`, `C326733`) and 1% thick-film resistors (`C25804`, `C22809`) appear with identical `Comment` values (`10k`, `15k`). Appending `note` (`10k 0.1%`, `15k 0.1%`, `22u 25V`, `100p C0G`, `3k 125mW`) makes manual BOM checking on JLCPCB much less error-prone.

**Improvements:**
- Key `TURN` by LCSC part number and assert that every polarized/multi-pin fitted LCSC part (`C8598`, `C81598`, `C8545`, `C67713`, `C37593`, `C108207`, `C47190`) is explicitly listed in `TURN` (even when `0`).
- Before paying on JLCPCB, visually verify **both** diode cathode bands (`D1` and `D2`–`D5`) and Pin 1 dots (`IC1`–`IC5`, `K1`–`K4`, `Q1`–`Q4`) in JLCPCB's 3D/2D placement preview.

### 2.3 Silkscreen labels can be placed underneath the Arduino Nano (`A1`), and `JP1` is unpinned
In [board/board.py](board/board.py#L168-L178):
```python
busy += [box_of(F[r_], False) for r_ in FIXED if r_ != 'A1'] + ...
name('ARDUINO NANO', 18.4, 20, 1.0, 9); name('USB THIS END', 18.4, 13, 1.0, 7)
for r_ in order: ...
```
- `A1` is excluded from `busy` so `'ARDUINO NANO'` and `'USB THIS END'` can be placed between its header rows—**but `A1`'s bounding box is never added back to `busy` before placing all other component labels**. Any part placed near `A1` (especially `JP1` with `reach = 10 mm`, `TP*` with `reach = 5 mm`, `C3`, `R31`, `R32`) can have its silkscreen text dropped inside the Nano's footprint, completely hidden once the Nano is installed.
- `JP1` (`12V ON: SOLDER LAST`) is left to simulated annealing with no preference to sit in an open, easy-to-solder area away from tall hand-soldered parts (`J1`, `A1`, `K1`–`K4`, `J4`), and its `19 mm`-wide text can land up to `10 mm` away without a `'JP1'` label or arrow pointing to the actual jumper pads.

**Improvements:**
- Append `box_of(F['A1'], False)` to `busy` immediately after placing `'ARDUINO NANO'` and `'USB THIS END'`.
- Fix `JP1` at a known accessible coordinate near `J1` (e.g., next to `D1`/`TP1` in clear board space) and print `'JP1'` directly beside the pads in addition to the note.

### 2.4 `TP2` (`+5V`) and `TP3` (`GND`) float unconstrained; `C1`/`C2`/`C10`/`C11` lack targeted placement pull; no clippable `GND` loop
- In [board/board.py](board/board.py#L113-L122), `WEIGHT` sets `'GND': 0` and `'+5V': 0`, and neither `TP2` (`+5V`) nor `TP3` (`GND`) appears in the explicit `TERMS` list. Both have **zero placement cost terms** and wander randomly during annealing, potentially landing in the high-Z analog corner or far from `TP1` (`12V`).
- `C1` (`V12`) and `C2` (`+12V`) have very weak pull (`0.3` and `0.1`) with no explicit proximity terms to `D1`/`JP1`/`IC1`/`IC2`.
- `C10` and `C11` (`100 pF` C0G) are only tied to the full `PIN_B`/`PIN_C` nets (which span `J2`, `J3`, `IC2`, `R7`/`R14`), even though [tester/README.md](README.md#L82) specifies they belong *right at the socket pins*. Add explicit terms pairing `C10` and `C11` to `J2`.
- All 13 test points use flat 1.5 mm SMD pads (`TestPoint:TestPoint_Pad_D1.5mm`), yet [board/README.md](board/README.md#L73) First-board check #3 calls for **oscilloscope measurements**. A flat SMD pad cannot hold a scope ground clip. Replacing `TP3` (or adding a second `GND` test point) with a plated through-hole loop or single 2.54 mm pin near the board edge prevents slipped-probe shorts during bring-up.

### 2.5 Mechanical & hand-assembly footprint checks needed before ordering
- **`A1` (`Module:Arduino_Nano`) pad drill size**: Standard KiCad `Module:Arduino_Nano` footprints historically used `0.8 mm` drills (tight for round machined pins and **too small for standard `0.64 mm` square-pin 2.54 mm female header strips**, whose diagonal is `0.91 mm`). Verify `F['A1']`'s drill diameter in KiCad 9 and assert/override it to `≥ 1.0 mm` in `board.py` if it is `0.8 mm`.
- **`J1` (`Connector_BarrelJack:BarrelJack_Horizontal`) exact part match**: `board/README.md` does not name exact MPNs for the hand-soldered parts. `BarrelJack_Horizontal` uses specific pin coordinates and hole/slot sizes (and note Pin 3 side varies between CUI `PJ-002A` vs `PJ-102A` vs generic `DC-005`). Document exact matching MPNs for `J1`, `J3`, `J4`, `J6` (`B2B-XH-A`), Nano female strips, and **`J2`** (strongly recommend a **machined round-pin SIP socket** for `J2` rather than a stamped square-header socket, which loosens permanently after inserting thick diode leads).

### 2.6 Smaller routing, stitching, and DRC bugs in `board.py`
1. **Post-routing via widening can break clearances ([board/board.py](board/board.py#L60), [L156-L159](board/board.py#L156-L159))**: `ds.m_ViasMinSize` is set to `0.5 mm` while the post-processing loop widens `0.5 mm` vias to `0.6 mm` *after* Freerouting finishes, without checking clearance to neighboring copper. Set `ds.m_ViasMinSize = mm(.6)` directly so Freerouting routes `0.6 mm` vias from the start.
2. **Via-in-pad is only printed, not blocked ([board/board.py](board/board.py#L161))**: Turn `'vias in solder pads'` into a hard failure (`assert`) so a different seed cannot silently produce solder-wicking via-in-pad joints on JLCPCB.
3. **Island-stitching vias can overlap silkscreen or sit under component bodies ([board/board.py](board/board.py#L187-L188), [L218](board/board.py#L218))**: `fed` calls `clear(*t, .35)`, reducing the clearance margin around `bodies` and `LABELS` from `0.4 mm` to **`0.05 mm`**—smaller than the `0.3 mm` via radius. Keep `less <= 0.05` (or compute `m` separately for pads vs bodies/silkscreen).
4. **`+5V` trace width left at `0.25 mm` ([board/board.py](board/board.py#L63-L66))**: Because `--router.automatic_neckdown=true --router.neck_width_um=200` is already enabled for Freerouting, `+5V` can use a `0.5 mm` track width / `0.2 mm` clearance netclass so main `+5V` trunks to `K1`–`K4` and `J4` stay low-impedance and only neck down at `IC3`–`IC5` pads.
5. **DRC warnings are not gated ([board/board.py](board/board.py#L214-L217))**: Only `sev == 'error'` fails the build. Explicitly fail on `courtyards_overlap`, `unconnected_items`, `schematic_parity`, and flag any `silk_over_copper` / `starved_thermal` warnings.

---

## 3. Schematic, Hardware & Firmware Issues

### 3.1 I²C reliability & safety timeout (`firmware.ino`, `draw.py`)
- **Missing I²C bus timeout ([firmware/firmware.ino](firmware/firmware.ino#L76))**: `Wire.begin(); Wire.setClock(400000);` does not enable `Wire.setWireTimeout(25000, true)`. If a glitch or loose `J4` ribbon cable stalls SDA/SCL, `Wire.endTransmission()` or `Wire.requestFrom()` can block forever—defeating the `QUIET = 3000 ms` safety watchdog.
- **`LDAC` pulsed even on failed DAC write ([firmware/firmware.ino](firmware/firmware.ino#L18))**: `digitalWrite(TOGETHER, LOW)` runs unconditionally even when `Wire.endTransmission() != 0`, which can latch a partially written subset of the four channels on a mid-transaction I²C NACK. Only pulse `TOGETHER` low when `ok` is true.
- **`4.7 kΩ` I²C pull-ups at `400 kHz` with `J4` ribbon cable ([board/draw.py](board/draw.py#L67))**: `4.7 kΩ` is fine on-board (~50 pF, `t_r ≈ 200 ns`), but adding a 15–20 cm `J4` ribbon cable and an add-on board pushes bus capacitance toward `100 pF` (`t_r ≈ 400 ns > 300 ns` Fast-Mode max). Dropping `R31`/`R32` to `2.2 kΩ` (still only `2.3 mA` sink, within the 3 mA I²C spec of all three chips) keeps clean edges with add-ons attached.

### 3.2 Small blind spots in `circuit.py`
[circuit.py](circuit.py) is already unusually thorough, and a few lines in `rules()` would close its remaining gaps:
- Verify **`J3`** (`PIN_C, GND, PIN_B, GND, PIN_E, GND`) and **`J4`** (`V12, GND, +5V, GND, SDA, SCL, D7, D8, A6, A7`) pinouts, which are currently skipped in `changes()` ([circuit.py](circuit.py#L139)) and unchecked in `rules()`.
- Verify component ratings that DC analysis cannot see: `R7`/`R40` are `125 mW` / `0805` (or `250 mW` combined), `C9`/`C10`/`C11` are `C0G`, and `C1`/`C2` are `25 V`.

### 3.3 Still-open hardware items from [Neon-review.md](Neon-review.md) (easiest to change *before* PCB fab)
These earlier findings remain unaddressed in `62ab500` and are much cheaper to fix now than after ordering boards:

| Item | Why it still matters before ordering |
|---|---|
| **12 V overvoltage clamp** | `LMC6484` abs max is `16 V`, and 18 V pedal adapters share the exact 2.1 mm barrel plug. One `SMBJ13A` (or 14 V TVS) from `V12` to `GND` pairs with `F1` (`0.2 A` PTC) for real OVP. |
| **12 V coils for `K1`–`K4`** | `G6K-2F-Y DC5` (`4.0 V` must-operate, `21 mA` each) runs on the Nano's USB `+5V` (`~4.4–4.7 V` after Schottky drop), leaving thin margin and injecting `42 mA` transients into the ADC/DAC rail. `G6K-2F-Y DC12` (`9.1 mA`, `9.6 V` must-operate, same footprint) on `V12` removes both issues. |
| **Wire `ADS1115` `ALERT/RDY` to Nano `D9`/`D10`** | Currently NC (`IC3`/`IC4` pin 2) while `D9`–`D13` are free. Two traces unlock exact conversion-ready reads instead of blind `800 Hz` polling against `860 ± 10% SPS` and tight `delay(3)` mux settling. |
| **Series resistors on `J4` MCU pins (`A6`, `A7`, `D7`, `D8`)** | Currently wired straight to the Nano; `1–4.7 kΩ` series resistors protect the ATmega328P if an add-on drives 9–12 V logic or powers up out of sequence. |
| **`R7 \|\| R40 = 1.5 kΩ` compliance trade-off** | Still limits medium-current JFETs (`2N5458`, `2N5952` on the priority list) and blue/white LEDs (see [Neon-review.md](Neon-review.md) §2.1). Easy to adjust now (or keep `1.5 kΩ` and accept triode-only points at high $I_D$). |

---

## 4. Software Issues (`tester.py` & `parts.py`)

### 4.1 `identify()` falsely rejects normal vintage germanium transistors with `I_CBO > 13.2 µA` at 2 V
In [tester.py](tester.py#L219-L234):
- When `identify()` tests C–E with `B` held `1.0 V` reverse (`held = -base`, `most = 1.0 V`), a PNP's collector-base junction is reverse-biased by **`2.0 V`** (`C = 4 V`, `B = 6 V`, `E = 5 V`).
- Collector drive uses range `1` (`11.4 kΩ`), and `ways(up, down)` requires `low > 0.85 * most` (`0.85 V`) to treat the path as non-conducting.
- Any germanium transistor whose collector-base leakage at `2 V` exceeds
  $$I_{CBO} > \frac{0.15\text{ V}}{11.4\text{ k}\Omega} = 13.2\text{ }\mu\text{A}$$
  pulls `|V_CE|` below `0.85 V` in the normal collector polarity (`c == base`), causing line 234 to **abort the measurement** with:
  `"The base looks to be in E, not in B, or the part leaks too much to be measured."`
- The simulated `germanium PNP` in `check.py` only has `~1.7 µA` `I_CBO` at 2 V so it never hits this, but real vintage germanium transistors (AC128, OC44, OC71, 2N404, MP38A) routinely exhibit `10–30 µA` `I_CBO` at 25 °C—well below the `~70–80 µA` (`|V_CE| ≈ 0.15–0.25 V`) of an actual forward-biased miswired junction.

**Fix:** Run the `ends` check on range `2` (`1.5 kΩ`, where `0.15 V / 1.5 kΩ = 100 µA`, still `< 0.67 mA` into a dead short) or raise the leakage threshold in `c == base` direction when `volts < 0.38`, and consider a `--force` / `--skip-id` escape hatch for unusual vintage devices.

### 4.2 `calibrate()` does not detect pin-to-GND leakage
In [tester.py](tester.py#L133-L155):
- `cal['between']` only fits C–E, C–B, and B–E conductance and checks `worst > DIRTY` (`100 MΩ`).
- Pin-to-GND leakage (e.g., `80 MΩ` flux film from `PIN_C` to the surrounding `F.Cu` ground pour) produces a voltage-proportional offset in `cal['empty'][k][0]` (`s ≈ 1 / 80 = 0.0125 V/V` on the `1 MΩ` range), which is silently calibrated out without warning and never trips `DIRTY`.

**Fix:** Check `abs(cal['empty'][k][0]['2'][1])` (common-mode slope on the `1 MΩ` range) during `calibrate()`: once the divider mismatch is small (`0.1%` resistors -> `< 0.002 V/V`), any slope above `~0.012 V/V` (`< 100 MΩ` to GND) should warn or stop just like `cal['between']`.

### 4.3 Diode reverse sweep is hard-coded to `-8 V` (risky for LEDs)
In [tester.py](tester.py#L269):
- `for v in (.03, .1, .3, 1, 2, 4, 6, 8): go(('v', -v), None, 9.8)` drives every diode to **`-8 V`** reverse, even though `ranges()` ([L195](tester.py#L195)), `identify()` ([L242](tester.py#L242)), and `README.md` explicitly support LEDs—whose absolute maximum reverse voltage is typically **`5 V`** (and some red/amber LEDs break down around `6–8 V`).
- Also note: `identify()` only probes diodes at `1.0 V`, so a **backwards LED** passes `identify()` with `"nothing conducts at 1 V"` and only fails after running all 25 forward sweep points.

**Fix:** Add a `--max-v` (or `--vr`) flag, and cap default reverse sweep at `5 V` when `identify()` returns `volts is None` (likely an LED); optionally probe at `3.0 V` in `identify()` for diodes when `1.0 V` does not conduct (matching `ranges()` line 195) so backwards LEDs are caught up front.

### 4.4 `picture()` can crash `fit` with `ValueError` before printing the `.model` line
In [tester.py](tester.py#L294) and [L299](tester.py#L299):
- For BJTs, `max(ib[u])` crashes with `ValueError: max() arg is an empty sequence` if no point satisfies `(ib > 1e-8) & (abs(vce - .35) < .1) & (ic - leak > .02*leak)` (e.g., a very leaky germanium part or a part whose `0.35 V` points were skipped/clamped).
- For JFETs, `vce[u & (vce < 4.5)].max()` and `min(vbe[sat])` crash if `sat` is empty.
- Because `picture()` runs *before* `report()` prints the `.model` line, an empty plot mask aborts the entire `fit` command. Guard both with `if u.any():` / `if sat.any():`.

### 4.5 `middle()` ignores `told['LEAK']`
In [tester.py](tester.py#L333):
- `report()` only prints `R_<name>_leak` when `told['LEAK']` is true, whereas `middle()` calls `leak_line('typical', kind, mid)` with the default `told=True`.
- For diodes, the `LEAK` prior center in [parts.py](parts.py#L31) is `1e8` (`100 MΩ`), which is *below* `leak_line`'s `5e8` cutoff. If a batch of low-leakage diodes leaves `LEAK` poorly constrained below `500 MΩ`, `middle()` prints a spurious `R_typical_leak` even though none of the individual parts did. Pass `told` into `middle()` (or raise `DIODE['LEAK']`'s prior center to `1e9` like `BIPOLAR`).

### 4.6 Still-open software cleanups from [Neon-review.md](Neon-review.md)
Still present in `62ab500` and easy to batch into a quick software pass:
- `tester.py:44` still discards the firmware's ADC saturation flag (`full`) with `_`.
- `tester.py:57–58, 146` still divides by `trim` before subtracting untrimmed `link`/`empty` offsets.
- `tester.py:63` `temperature()` still executes `self.raw((6, 6), 2, 1)` twice instead of unpacking `(a, b), _ = self.raw((6, 6), 2, 1)`.
- `tester.py:103–104` fixed `0.9 V` `pick()` + passive `bound` still clamps germanium `V_CE = 7 V` points above `79 µA` to `~6.1 V`.
- `tester.py:121` fixed `sv = 2e-4` does not scale with `PGA` (`312 µV/LSB` at `PGA 1`), and `parts.py` does not yet support enhancement-mode MOSFETs (`BS170`).

---

## 5. Recommended Priority Before Ordering Prototype Boards

**Fix before generating Gerbers / ordering from JLCPCB:**
1. Inspect JLCPCB's 2D/3D placement preview for **all** polarized parts—especially `D1` (`C8598`) and `D2`–`D5` (`C81598`)—and key `TURN` in `board.py` by LCSC part number.
2. Add `A1`'s bounding box back to `busy` after placing the Nano's own labels, pin `JP1` and `TP1`–`TP3` sensibly, add a clippable through-hole `GND` test loop, and pull `C10`/`C11` directly to `J2`.
3. Keep `F.Cu`/`B.Cu` ground pour clear of the high-Z `Pins` netclass (and optionally move `R6`/`R13` to the driver side of `K1`/`K3`, plus add `CF`/`BF` guard rings).
4. Verify `Module:Arduino_Nano` drill size (`≥ 1.0 mm` for square-pin headers) and lock down exact MPNs for hand-soldered `J1` and `J2`.
5. Decide on the cheap hardware hardening upgrades while the board is still unfabricated: **12 V OVP TVS** on `V12`, **12 V `G6K-2F-Y DC12` relays** on `V12`, **`ALERT/RDY` traces** to `D9`/`D10`, **`2.2 kΩ` I²C pull-ups**, and **series resistors on `J4` MCU pins**.
6. Fix `board.py` minor guards: `m_ViasMinSize = mm(.6)`, assert zero vias in SMD pads, fix `clear(*t, .35)` on `fed` vias, and widen `+5V` trunks to `0.5 mm`.

**Can be fixed in firmware/software right after (or in parallel):**
- Add `Wire.setWireTimeout(25000, true)` and gate `LDAC` on `ok` in `firmware.ino` (and compile with Arduino CLI/IDE to confirm native AVR build).
- Fix `identify()`'s `13.2 µA` germanium `I_CBO` false rejection, pin-to-GND leakage check in `calibrate()`, `-8 V` LED reverse sweep cap, `picture()` empty-mask guards, `middle()` `told['LEAK']` propagation, and the remaining `tester.py` cleanups.
