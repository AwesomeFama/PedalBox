# The tester board: goals and how it meets them

A circuit board that measures a real transistor, JFET or diode, so that Pedal Box can use a model of that part instead of a guessed one. It holds the circuit described in [the tester's guide](../README.md), made for assembly at JLCPCB, plus sockets for add-on boards.

**The board is a design, not yet a product.** [Where it stands](#where-it-stands) says what is done.

## The problem

Pedal Box computes a pedal from its circuit, and each transistor and diode in it from a `.model` line. Many of those lines come from data sheets or from someone else's collection. They describe a typical part under the data sheet's conditions, not an old germanium transistor at 50 µA and 0.3 V. Where a pedal's sound depends on such a detail, the numbers can only come from a real part.

## Goals

1. **Answer the open questions about parts in the pedals.** Examples are the gain and leakage of the Percolator's germanium PNP at low current, the curves of germanium diodes, and how much one J201 differs from the next.
2. **Give a `.model` line that can be used as it is**, fitted with the plugin's own formulas.
3. **Be exact enough that the part is the unknown, not the tester.** The aim is a few per cent in current and gain, and a millivolt or two in voltage.
4. **Not harm or warm the part.** Old germanium parts are scarce, and their leakage changes quickly with temperature.
5. **Need little skill to build and check.** JLCPCB fits the small parts; what is left is ordinary soldering, the four relays being the smallest of it.
6. **Leave room for op-amps and CD chips** without a new main board.

## How it works

The part's three legs go to three lines, C, B and E. A program on the PC picks each point, the Arduino Nano sets it and reads it back, and the program fits the model to all the points.

| Step | What does it |
|---|---|
| Set the voltages | A 12-bit converter (IC5) and three amplifiers (IC1) put 0 to 10.1 V on each line |
| Measure the current | C and B are each fed through a known resistor; the voltage across it gives the current |
| Pick the range | C uses 1.0015 MΩ, 11.40 kΩ or 1.5 kΩ. B uses 1.033 MΩ, 123.91 kΩ or 33 kΩ |
| Measure the voltages | Followers (IC2) read C and B at the part itself, so the drop in the resistors does not count. They take almost no current of their own |
| Read it all | Two 16-bit converters (IC3, IC4) read over whole cycles of 50 Hz, so mains hum averages out |
| Know the temperature | A thermistor on a plug (J6) is held against the part; the fit converts from that temperature to the plugin's 27 °C |

All three lines can go up and down, so NPN and PNP, and N and P channel, use the same socket. Its five holes, C B E C B, take [every order of legs](../README.md#measure): any three neighbours, either way round.

## How each goal is met

**Exactness comes from calibration.** The program measures an empty socket, then a wire link, then a 10k 0.1 % resistor. That takes out the errors of the amplifiers, the dividers and the 1 % resistors. The 10k is on the board: a wire from the separate one-hole socket marked CAL (J5) to C, then to B, connects it. The empty socket also shows what leaks between the pins, and from C or B to ground or to 12 V. The program takes that off every reading, says so when it is below 1 GΩ and stops below 100 MΩ.

IC3 and IC4 each have their own divider from E. R38/R39/C18 feed the base ADC and R28/R29/C16 feed the collector ADC. Sharing a divider lets one ADC's gain-dependent input current shift the other reading. These two dividers and the feedback of the E driver (R18) read E on a track of their own that begins at NT1, a piece of copper beside the E hole of the socket, so the current through the part does not add to V_BE. R30 in the thermometer is also 0.1 %. The program samples temperature at the start, every 20 recorded points and at the end.

The [12-board results](../README.md#how-exact-it-should-be) include the worst fitted errors, current, power and simulated temperature rise for each part.

## Current and power limits

C always has 1.5 kΩ in series: R7 and R40, each 3 kΩ, 1 % and 125 mW, side by side. B always has R14 (33 kΩ, 1 %). Only the resistance upstream of them can be bypassed. With the relays open the extra resistance is 1 MΩ. K1 or K3 parallels it with 10 kΩ or 100 kΩ respectively. K2 or K4 shorts the extra resistance. This still leaves the fixed resistors in circuit even with both contacts welded closed.

For an unpowered part connected only to J2's C, B and E pins, with a regulated 12 V ±5 % supply and drivers within the rails, the worst DC return through E is bounded by

```
12.6 V / (1.5 kΩ × 0.99) + 12.6 V / (33 kΩ × 0.99) = 8.87 mA
```

This assumes the resistors stay within 1 %. R7 and R40 can each dissipate up to 54 mW under these conditions. If one of them opens, less current flows, and the other one's share does not grow. The bound excludes switching transients, external connections to ground or power, a CAL link left installed and powered add-ons. E is actively driven through only 47 Ω. Never short E to a supply or ground.

For each trial the PC bounds power in a passive part by summing the two terms `(drive − E)² / (4 × range resistance)`. It scales the drives if needed, checks measured current and power and allows cooling time for intermediate attempts too. The normal targets are 9 mA and 20 mW, or 4.5 mA and 7 mW for germanium. The program finds out which it is, with at most 1 mA and 1 mW, before the sweep. These power budgets depend on the program running. Fixed resistors alone allow up to about 28 mW at the worst supply voltage. Check the part's voltage ratings too, particularly for reverse sweeps.

The Nano commands zero before moving relays, allows 15 ms each for release and operation, rejects conflicting selections and attempts to zero after three seconds of inactivity. A stuck bus moves no output and opens the relays: the outputs change only after a whole message, and the Nano gives up on the bus after 25 ms. That needs an Arduino core whose Wire library has a time limit (AVR core 1.8.3 or later). A stalled processor can still defeat the timeout. The fixed resistance remains in circuit.

**The board is protected from a wrong supply.** The 12 V input has a fuse that resets itself and a diode against reversed polarity. The jumper JP1 keeps 12 V from the op-amps until it is soldered, so the voltage can be measured first. The op-amps break above 16 V, so the supply must be a regulated 12 V one with plus in the centre.

The Nano measures the voltage before JP1 (R43, R44 and C19 on A0). `check` says whether JP1 may be soldered, and every calibration and measurement refuses less than 10.8 V or more than 13 V behind D1. The Nano's own 5 V does not matter, because A1 reads a known voltage from IC5 beside it. D6, an [SMBJ12A](https://www.lcsc.com/product-detail/C19077565.html) (JLCPCB Preferred part), begins to conduct at 13.3 to 14.7 V and holds back short peaks. Whether F1 trips before D6 overheats on a wrong adapter has not been tested, so do not rely on it.

**The socket is protected from the hand that uses it.** R41 and R42, 10k each, stand between C and B and the inputs of IC2. They limit what a static discharge or a powered add-on can push into it. They carry no measurable current, so they add no error.

**The Nano is protected from an add-on.** R45 to R48, 2.2k each, stand between its pins and D7, D8, A6 and A7 on J4.

The R2 schematic contains 109 parts, among them 13 test points and NT1, which is only copper. TP3 (GND), beside TP2 (5 V), has a 1 mm hole for a loop of wire that a scope's ground clip can hold. The relays, F1, jack, Nano strips, test and CAL sockets, keyed headers and the thermistor's connector J6 are intended for hand assembly.

**The four relays (K1 to K4) and fuse F1 are bought separately:**
- **K1 to K4**: Omron G6K-2F-Y with a **12 V DC** coil ([C397192](https://www.lcsc.com/product-detail/C397192.html)). Not the 5 V one: the coils are fed from the 12 V behind D1, so that USB's 5 V does not have to pull them, and 12 V would burn a 5 V coil. Without the 12 V supply no relay moves. JLCPCB's Economic oven is hotter than they allow, so the order files leave them out and their pads get no solder paste. The pads fit only one way round: the end with the stripe goes where the gap between the pads is wider.
- **F1**: 0.2 A 30 V resettable PTC fuse in a 1206 package (e.g. Techfuse `nSMD020-30V` / [C69680](https://www.lcsc.com/product-detail/C69680.html) or Littelfuse `1206L020`, non-polarized). Left out of JLCPCB assembly (no paste on its pads) to avoid a $3 Extended feeder fee—the large 1206 pads are easy to solder by hand alongside the relays.

**Hand-soldered connector parts:**
- **J1**: horizontal 2.1 mm DC barrel jack matching KiCad's `BarrelJack_Horizontal` (e.g. CUI `PJ-002A` / `PJ-102A` or generic `DC-005` — confirm slot/pin spacing against the footprint before ordering).
- **J2, J5**: 2.54 mm **machined round-pin** SIP socket strip (e.g. Mill-Max / Preci-Dip) rather than stamped square-pin headers, which spread open permanently after thick diode leads.
- **J3, J4**: 2.54 mm shrouded vertical IDC box headers (`2 × 3` and `2 × 5`).
- **J6**: JST `B2B-XH-A` 2-pin vertical header (2.50 mm pitch).
- **A1**: two 1 × 15 2.54 mm female pin sockets for the Arduino Nano (KiCad 9's footprint uses 1.0 mm holes).

The thermistor is not on the board. It hangs on soft leads from J6, a 2-pin JST XH, because a part can sit in any three of the five holes and can be a small plastic body, a tall metal can or a glass diode. [How to make and hold it](../README.md#measure).

## First-board checks

1. With power off and no part fitted, check that C has 1.5 kΩ (R7 and R40 together) and B 33 kΩ (R14) in series, and verify that neither socket pin has a direct path around its fixed resistor. Confirm both ADC A3 inputs go to separate divider taps.
2. Leave J3 disconnected. Run `check` before bridging JP1; it approves or refuses the supply. Check the polarity with a meter, bridge JP1 with power off, then run `check` again and `calibrate` with a wire from CAL to the requested pin for each resistor step. Remove that wire afterwards.
3. Use a scope and sacrificial resistive loads to verify zero drive through relay travel and bounce, the 47 Ω emitter servo's settling, peak current on range changes and the timeout. Verify both drive polarities. Check that B–E still reads zero with B linked to E as C changes.
4. Check that all four relays click when 12 V is present, and that none does on USB alone.
5. Compare measured currents with an independent meter before trying a known transistor. Verify thermal drift on inexpensive parts first.

## Add-on boards

An op-amp or a CD chip does not fit three lines, and each kind needs its own surroundings. An add-on board provides those, and the main board does the measuring.

Use matching polarised IDC ribbon plugs on the two shrouded 2.54 mm headers. Separate cables let the add-on use power and the bus with its signal cable removed. Disconnect power before changing cables.

| Socket | Pins, from 1 |
|---|---|
| J3, 2 × 3 | C, GND, B, GND, E, GND |
| J4, 2 × 5 | 12 V, GND, 5 V, GND, SDA, SCL, D7, D8, A6, A7 |

- C, B and E are the measuring lines, the same as at the test socket.
- The 12 V comes after the fuse and the diode, but before JP1.
- SDA and SCL let an add-on carry converters of its own. The pull-ups on this board are 2.2k (R31, R32), so an add-on needs none. D7 and D8 are free Nano pins, for a relay or a signal.
- A6 and A7 are analogue inputs on the classic Nano. Keep them within the Nano's input range. Remove the J3 cable at the tester for all discrete measurements to avoid leakage.

Likely first uses:

- **Op-amps:** how close the output gets to the supply at 9 V, and how low the input may go. The TL072 is sold as two different chips, and the Desolate Fuzz depends on that second number.
- **CD chips:** the curves of the CD4069 in the Protolith, and how fast the CD4046's oscillator in the Flock runs with resistors below 10k, which TI's curves do not cover. The Nano can time that oscillator on D8.

No add-on is designed yet, and the measuring program knows only transistors, JFETs and diodes. Each add-on needs its own small circuit and its own part of the program.

## Room for later

The ALERT outputs of IC3 and IC4 are wired to D9 and D10, so that a later program can wait for each reading instead of for the clock. The present one does not use them.

## What it does not do

- The main board measures steady voltages and currents only. Capacitance, speed and noise are not measured, so a model keeps its present capacitances.
- It does not measure tubes.
- A good fit shows that the formulas follow this part. It says nothing about the next one: measure five if you have them.

## Where it stands

| Piece | State on 2026-12-26 |
|---|---|
| Measuring and fitting program | works against a simulated board, which is compared with the schematic |
| Nano's program | runs in the simulation, and compiles for the Nano without warnings of its own (Arduino AVR core 1.8.8): 7236 bytes of program (23 %) and 465 bytes of memory (22 %). It has not run on a real Nano, so relay timing remains unverified |
| [Schematic](Easily-readable.pdf) | R2, 109 parts and 64 nets. KiCad netlist matches and ERC has zero errors and warnings |
| Board layout | trial only. [board.py](board.py) places and routes R2 on 100 × 80 mm, and its default placement (seed 4) passes KiCad's design-rule check without errors. It leaves nine warnings: five are the hand-soldered SMD pads (relays and F1) without solder paste, which is intended, and four are print near the board's edge. Any other warning, or a via in a solder pad, stops the order files. The script keeps the 12 V, the relay coils and the ground pours about 2 mm from the lines of C and B (and keeps the coils and ground pours 2 mm from IC2's follower inputs CI/BI), because a leak there would spoil small currents, and makes no order files below 1.9 mm; in the default placement 12 V is 2.30 mm away, coils to CI/BI 4.00 mm, the ground pour 2.00 mm, and the bus 0.55 mm from what the converters read. Ground tracks do come as close as 0.5 mm. The test points for 12 V and 5 V are kept about 10 mm apart or more (70 mm in the default placement), so that a slipping probe cannot join them, and `D6` sits 5 mm from `D1`, where the 12 V comes in |
| JLCPCB files | `board.py` makes them, but none are kept here. They leave out the relays and F1: 82 parts of 21 types (15 Basic, 1 Preferred `D6` `C19077565`, and 5 Extended: `LMC6484`, `ADS1115`, `MCP4728`, `10k 0.1 %`, `15k 0.1 %`). Rotations in `TURN` are keyed by LCSC part number; check `D6` (`C19077565`) and all diode cathode stripes in JLCPCB's placement preview. `R19` (`C23182`) is Basic and in stock at JLCPCB (826k on 2026-12-26; spare `C114623` is Extended) |
| JLCPCB's Economic assembly | the board and the part types qualify by JLCPCB's published limits, with a green 1.6 mm board and 2 to 50 pieces (assembling **2** boards instead of 5 cuts IC spend by 60 %). With `D6` on a Preferred part and `F1` hand-soldered alongside `K1`–`K4`, only the 5 core analog/precision types incur Extended feeder fees. Its oven is set to 255 ± 5 °C, but [Omron](https://datasheet.octopart.com/G6K-2F-YDC12-Omron-datasheet-5395161.pdf) allows the relays 250 °C at the terminals and 255 °C on top of the case. K1 to K4 are therefore soldered by hand |
| Real hardware | nothing ordered, built or measured |

The accuracy figures are therefore a forecast. The first real test is a part that is already well known, such as a 2N3904.
