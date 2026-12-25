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
5. **Need little skill to build and check.** JLCPCB fits the small parts; what is left is ordinary soldering.
6. **Leave room for op-amps and CD chips** without a new main board.

## How it works

The part's three legs go to three lines, C, B and E. A program on the PC picks each point, the Arduino Nano sets it and reads it back, and the program fits the model to all the points.

| Step | What does it |
|---|---|
| Set the voltages | A 12-bit converter (IC5) and three amplifiers (IC1) put 0 to 10.1 V on each line |
| Measure the current | C and B are each fed through a known resistor; the voltage across it gives the current |
| Fit the current's size | Relays switch that resistor between 1M, 10k and 100 Ω, so the same circuit reads from nanoamperes to milliamperes |
| Measure the voltages | Followers (IC2) read C and B at the part itself, so the drop in the resistors does not count. They take almost no current of their own |
| Read it all | Two 16-bit converters (IC3, IC4) read over whole cycles of 50 Hz, so mains hum averages out |
| Know the temperature | A thermistor touches the part; the fit converts from that temperature to the plugin's 27 °C |

All three lines can go up and down, so NPN and PNP, and N and P channel, use the same socket.

## How each goal is met

**Exactness comes from calibration.** The program measures an empty socket, then a wire link, then a 10k 0.1 % resistor. That takes out the errors of the amplifiers, the dividers and the 1 % resistors. The 10k is on the board: a wire from the hole marked CAL to C, then to B, connects it.

On 12 simulated boards, each with its own errors, the worst results were:

| Part | Worst difference from the true part |
|---|---|
| Germanium PNP | gain 2.5 %, base voltage 0.9 mV, leakage 3.2 % |
| Silicon NPN | gain 0.5 %, base voltage 1.8 mV |
| JFETs | current 1.1 %, cut-off 3 mV |
| 1N34A | voltage 0.8 mV, reverse current 0.8 % |

**Small currents are protected on the board.** The lines from the 1M resistors to the part are kept short, with 0.5 mm to everything else. Leakage across the board there would look like leakage in the part.

**The part is protected in three ways.** The program keeps it to about 9 mA and 20 mW, and lets it rest between points so that it stays at room temperature. The relays move only while nothing is driven. If the program stops, the Nano sets everything to zero after three seconds.

**The board is protected from a wrong supply.** The 12 V input has a fuse that resets itself and a diode against reversed polarity. The jumper JP1 keeps 12 V from the op-amps until it is soldered, so the voltage can be measured first. They break above 16 V, so the supply must be a regulated 12 V one with plus in the centre.

**JLCPCB fits 73 of the 93 parts in the schematic**, all on the top side. By hand you solder the 12 V socket, two strips for the Nano, the test socket, the two add-on sockets and the thermistor. JP1 comes last. Thirteen test points help to find a fault.

## Add-on boards

An op-amp or a CD chip does not fit three lines, and each kind needs its own surroundings. An add-on board provides those, and the main board does the measuring.

The two sockets have 2.54 mm between pins and sit 15 holes apart with pin 1 in the same row, so a piece of stripboard fits both.

| Socket | Pins, from 1 |
|---|---|
| J3, lines | C, GND, B, GND, E |
| J4, power and bus | 12 V, GND, 5 V, GND, SDA, SCL, D7, D8 |

- C, B and E are the measuring lines, the same as at the test socket.
- The 12 V comes after the fuse and the diode, but before JP1.
- SDA and SCL let an add-on carry converters of its own. D7 and D8 are free Nano pins, for a relay or a signal.
- **An add-on can be plugged in the wrong way round.** Ground then still meets ground, but the chip on the add-on could be damaged. The board prints each pin's name beside the sockets; mark the add-on the same way.

Likely first uses:

- **Op-amps:** how close the output gets to the supply at 9 V, and how low the input may go. The TL072 is sold as two different chips, and the Desolate Fuzz depends on that second number.
- **CD chips:** the curves of the CD4069 in the Protolith, and how fast the CD4046's oscillator in the Flock runs with resistors below 10k, which TI's curves do not cover. The Nano can time that oscillator on D8.

No add-on is designed yet, and the measuring program knows only transistors, JFETs and diodes. Each add-on needs its own small circuit and its own part of the program.

## What it does not do

- The main board measures steady voltages and currents only. Capacitance, speed and noise are not measured, so a model keeps its present capacitances.
- It does not measure tubes.
- A good fit shows that the formulas follow this part. It says nothing about the next one: measure five if you have them.

## Where it stands

| Piece | State on 2026-12-25 |
|---|---|
| Measuring and fitting program | works against a simulated board |
| Nano's program | runs in the simulation, not yet compiled for a Nano; needs a longer wait for this board's relays |
| [Schematic](Easily-readable.pdf) | done, passes KiCad's electrical check |
| Board layout | not finished: trial layouts connect everything but still break spacing rules |
| JLCPCB files | not made |
| Real hardware | nothing ordered, built or measured |

The accuracy figures are therefore a forecast. The first real test is a part that is already well known, such as a 2N3904.
