# Review of tester board R2 (Opus)

Reviewed on 2026-12-26 at commit `9447356`: schematic, scripted layout, JLCPCB files, and the firmware and software where they touch the board. This follows [neon-r2-review.md](neon-r2-review.md). Its points are not repeated, only confirmed, corrected or added to.

**Verdict: I found no wiring error, and nothing that stops R2 from working. Do not order it yet.** Fix the three items under "Before ordering" and look at JLCPCB's placement preview. The rest is improvement.

## What was checked

| Check | Result |
|---|---|
| Fresh layout build, seed 1, in a scratch copy | 0 DRC errors, 9 warnings, the same nine as in [board/README.md](board/README.md) |
| `check.py` on the simulated boards | passes |
| All LCSC numbers against LCSC's catalogue | each is the intended part and value |
| Copper gaps, track resistance, decoupling distances | measured on that build, figures below |
| Ratings of F1, C1/C2, D1, R7/R40 | fine. R7 and R40 see about half of their 125 mW at worst |

Gaps and distances are from the seed 1 build. Another seed moves them, so the fixes belong in `board.py`, not in one layout.

## Before ordering

**Fixed on 2026-12-26**, all three; the text below describes the board as reviewed.

- **1:** R41 and R42, 10k, stand in front of IC2 pins 3 and 5.
- **2:** R43, R44 and C19 bring the 12 V to Nano A0, measured against IC5's output D on A1. `check` judges it before JP1 is soldered, and nothing is measured below 10.8 V or above 13 V. D6 is an SMBJ12A. Not tested: whether F1 trips before D6 overheats.
- **3:** The 12 V is now 2.75 mm and the pour 2.00 mm from the lines of C and B, and `board.py` makes no order files below 1.9 mm. Ground *tracks* still come as close as 0.5 mm. `calibrate` warns of a leak to ground or 12 V below 1 GΩ and stops below 100 MΩ; `check.py` tests it with 400 and 80 MΩ. R6 and R13 are on the driver side of their relays.


### 1. The socket goes straight into the op-amp

`PIN_C` and `PIN_B` run from J2 and J3 to IC2 pins 3 and 5 with nothing in between ([draw.py:43](board/draw.py#L43)). These are the two nodes a person touches every time a part goes in, and J3 can take them out on a cable. A static discharge, or an add-on that is powered while the tester is not, goes directly into the LMC6484's protection diodes. The 100p capacitors C10 and C11 go to E, not to ground, so they help little.

**Fix:** 10k in series with each of the two inputs, close to IC2. The input current is far below a nanoampere, so this adds no measurable error. With C10 and C11 left on the pin side, settling hardly changes. `check.py` lists what may sit on `PIN_C` and `PIN_B`, so its `protection()` needs the new parts too.

This does not protect the socket completely. Low-leakage clamps would do more, but their leakage counts on the 1 MΩ range, so I would not add them.

### 2. A 12 V supply that is too high goes unnoticed

The LMC6484 breaks above 16 V. The software notices missing 12 V, because the outputs do not reach 10 V, but it cannot see 15 or 18 V. The only protection is measuring by hand before soldering JP1, and that covers only the first supply used.

**Fix, two parts:**

- **Measure it.** Nano A0 to A3 are free. A divider from `V12` (before JP1) to A0, for example 30k over 10k with 100n, reads 12 V as 3 V and 18 V as 4.5 V. `check` can then approve the supply before JP1 is soldered, and every measurement can refuse a wrong one.
- **Clamp it.** Neon proposes an SMBJ13A. An **SMBJ12A** suits the 16 V limit better: from memory it breaks down at about 13.3 to 14.7 V, against 14.4 to 15.9 V for the 13A. Confirm in the data sheet, along with its leakage at 12.6 V and whether F1 trips before the clamp overheats.

### 3. +12 V runs beside the most sensitive lines, and calibration hides the leak

Neon covers the ground pour. The same applies to +12 V: on the bottom layer it passes `PIN_C` at 0.51 mm, `PIN_B` at 0.53 mm and the node between R12, R13 and R14 at 0.63 mm.

- 100 MΩ of dirt from +12 V to C, with C at 5 V, gives 70 nA. That is 70 mV across the 1 MΩ range.
- `calibrate` checks leakage only from pin to pin. A leak to +12 V or ground goes into the "empty" table without a warning, and it then drifts with humidity.
- The simulation has dirt only between the pins, so `check.py` cannot show this.

**Fix:** keep +12 V and the ground pour a few millimetres away from the `Pins` nets, or put a guard driven by `CF` and `BF` between them. In `calibrate`, warn when the 1 MΩ "empty" values are larger than the dividers can explain. Look at both the offset and the slope, because a +12 V leak shows in both.

Neon's advice to move R6 and R13 to the driver side of K1 and K3 gains a reason here: their relay ends now sit 0.50 mm from `A7` and 0.51 mm from `D8`, and both stay connected to the measuring line on the 1 MΩ range.

## Worth improving in the same pass

**Fixed on 2026-12-26**, except as noted; the text below describes the board as reviewed.

- **4:** NT1, a copper tie beside E of J2, starts a track of its own to R18, R28 and R38. The current takes the other one, which is 0.5 mm wide. They share 2 mΩ in the default placement, against 41 to 48 mΩ before.
- **5:** `board.py` keeps SDA, SCL and SYNC 0.5 mm from E and from what the converters read, and makes no order files below 0.4 mm. The default placement has 0.55 mm.
- **6:** The capacitors are pulled harder towards their chips. Each now stands 3.0 to 4.0 mm from its chip's supply pin. C4 and C5 remain about 8 mm from the ground pin, which is on the other side of IC1 and IC2; the ground pours join them.
- **7:** Any warning that is not on a short list of expected ones now stops the order files.
- **8:** A replacement for R19 is [C114623](https://www.lcsc.com/product-detail/C114623.html), 47 Ω 1 % 0603. Look at the stock of both when ordering.
- **9:** TP2 and TP3 stand together. R17 and R19 have names; R18, R23 and R38 now have none. In the crowd between IC1 and K1 some names still stand beside a neighbour, so look parts up in the board file there.

### 4. E is not sensed at the socket

From the E hole to the points where the converters sense E there are 41 mΩ (R28) and 48 mΩ (R38) of track, and part of that carries the emitter current. At 9 mA the error is about 0.4 mV in V_BE. It looks like 40 to 50 mΩ of extra emitter resistance, and calibration does not remove it. That is within the goal of a millivolt or two, but not negligible beside an `RE` of 0.6 Ω.

**Fix:** take R18, R28 and R38 from J2 pin 3 on their own track, and carry the current from R19 on another. A simpler half-measure is to widen `PIN_E`, which is in no net class now and gets the default width.

### 5. SDA runs 0.21 mm from E and from a sense tap

The bus is busy while the converters sample. `SDA` passes `PIN_E` and `S_BD` at 0.21 mm and `S_CF` at 0.26 mm, and `SYNC` passes the E amplifier's inverting input at 0.27 mm. The 10n at each tap should make this harmless, so it is a precaution: give these nets 0.5 mm from the bus in `board.py`.

### 6. Decoupling is long for some chips

Pad to pad, IC2's C5 is 8.2 mm from the supply pin, IC4's C7 is 7.5 mm, and C4 is 9.8 mm from IC1's ground pin. At these speeds that should work. Pull each capacitor towards both supply pins of its chip in the placement cost.

### 7. Two vias on E nearly touch

The one warning that needs action. The holes at (45.69, 60.17) and (45.33, 60.61) are 0.27 mm apart, against the 0.5 mm set. Both are on `PIN_E`, so there is no short to fear, but the fab may query it. Delete one in the script after routing, and make this warning fail the build.

### 8. R19 may be hard to get

LCSC's catalogue showed **stock 0** for C23182 (47 Ω, R19). The board's README says all parts were in stock at JLCPCB the same day. That is a separate stock, so check again when ordering and have a second 47 Ω 1 % 0603 ready.

### 9. Small print

- R17 and R19 have no name on the board, for lack of room. R19 is one you would look for when the E driver misbehaves.
- "R39" is printed nearer R22, C6 and R38 than is helpful.
- TP2 (5 V) and TP3 (GND) are at opposite sides of the board, so a meter needs both hands.

## Neon's points against this build

**The points marked Open are fixed since**, on 2026-12-26: C10 and C11 are pulled to J2 (4 to 7 mm from its holes, against 15 to 21), TP3 beside TP2 takes a wire loop, unexpected warnings and vias in pads stop the order files, and nothing is printed under the Nano. The relays have 12 V coils fed from behind D1, the ALERT outputs reach D9 and D10 (wires only, the firmware does not use them), D7, D8, A6 and A7 have 2.2k towards J4, and the pull-ups are 2.2k. The firmware sets a bus timeout and moves LDAC only after a whole message; `check.py` tests both.

| Neon's point | Now |
|---|---|
| Nano drill may be 0.8 mm | **Settled.** KiCad 9's footprint has 1.0 mm holes |
| Labels hidden under the Nano | **None in this build.** The script still allows it with another seed |
| Vias in solder pads | **None in this build.** Still only printed, not refused |
| +5 V tracks too thin | True (241 mm of 0.20 to 0.25 mm), but **low priority**: both converter types use their own reference, so a few millivolts of drop do not reach the readings |
| C10 and C11 far from the socket | **Open.** 15 to 21 mm from J2; the guide says right at its pins |
| TP2 and TP3 placed at random, no ground loop for a scope | **Open** |
| Warnings do not fail the build | **Open** |
| 12 V relay coils, ALERT/RDY wires, resistors on J4, 2.2k pull-ups | **Open, and I agree.** The relay coils matter most: from USB through the Nano's diode the 5 V relays may get little more than the voltage they need |
| `Wire.setWireTimeout`, LDAC pulsed after a failed write | **Open, and I agree.** Without the timeout a stuck bus defeats the three-second shutdown |

## Suggested order

1. Schematic: 10k at IC2 pins 3 and 5, `V12` divider to A0, clamp on `V12`, 12 V relay coils, R6 and R13 on the driver side.
2. `board.py`: keep +12 V and the pour away from the `Pins` nets, sense E at J2, pull C10 and C11 to J2, fail on warnings that are not expected.
3. Rebuild, run `check.py` and look at the result by eye.
4. Check stock and JLCPCB's placement preview, above all the diodes' direction, then order.

## Not verified

- **Part rotations.** EasyEDA refused my requests, so I could not repeat the comparison noted in `board.py`. JLCPCB's preview decides.
- **The relay's pads and lowest working voltage**, and the LMC6484's offset near the rails. I found no usable data sheet figures.
- **ERC** was not rerun, and the firmware was not compiled for a real Nano.
- **Neon's software findings** in `tester.py` and `parts.py` were not retested. `check.py` passing does not disprove them.
- Findings 1, 2 and 5 come from reading the circuit and layout, not from a simulation or a measurement.
