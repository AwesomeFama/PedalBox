# Pedal Box

One plugin that plays any pedal described in a text file. Each pedal is a folder with its circuit and its face; adding one needs no programming and no rebuild.

It builds as a 64-bit CLAP and VST3 plugin for Windows, macOS (Universal: Apple Silicon + Intel) and Linux (x86-64 / ARM64), tested on Windows in REAPER 7.39 and validated with `clap-validator` and Steinberg's VST3 `validator`. On x86-64 it needs a processor with AVX2 (Intel Core since 2013, AMD Ryzen); on an older one it does not load. It plays in mono (the left channel in, both out) or in stereo. A pedal with two outputs plays them left and right.

## Install

1. Build CLAP (`python build.py plugin`) or both CLAP and VST3 via CMake + `clap-wrapper` (`python build.py vst3`). Needs Visual Studio C++ on Windows, Xcode command-line tools on macOS, or `g++` + X11/Cairo/Pango dev libraries on Linux.
2. Point your DAW to the `plugin` folder in this repository (or copy the built `Pedal Box.clap` / `Pedal Box.vst3` into your system CLAP/VST3 folder) and re-scan.
3. Add **Pedal Box** to a track. Click the name at the top to change pedal, read the file again or open the folder.

The plugin looks for pedals in the folder named in `Pedal Box folder.txt` beside it, else in `pedals` beside the plugin/bundle, else inside `Contents/Resources/pedals` of a `.vst3`/`.clap` bundle, else in `pedals` one level up, which is where they are here.

**The menu follows the folders.** Each folder in `pedals` that holds pedal folders is a category with a sub-menu of its own:

| Category | Pedals | What goes in |
|---|---|---|
| Amps and preamps | 38 | anything for guitar that needs a cabinet after it |
| Bass amps | 7 | bass amps, which need a cabinet after them too |
| Boosts and overdrives | 7 | boosts, and overdrives that keep some of the clean sound |
| Compressors and filters | 6 | compressors, wahs, EQs and envelope filters |
| Delays and reverbs | 8 | echoes and reverbs |
| Distortions | 4 | hard clipping |
| Fuzzes | 23 | fuzzes, octave fuzzes and the Big Muff family |
| Modulation | 8 | chorus, phaser, tremolo, ring modulator, octaver, and later flangers and vibratos |
| Personal | your own | your own designs and breadboards. Git ignores this folder, and neither the packages nor the checks use it |

To add, rename or remove a category, do it to the folder. A pedal folder straight in `pedals` also works and is listed below the categories. A project remembers the category and the pedal. If the pedal has moved since, the plugin finds it by the name of its own folder, so keep those names different from each other.

Drag a knob up or down. Shift moves it finely, double click resets it, the wheel works too. Click a DIP lever to flip it. Drag **In** and **Out** at the top for level.

**Click Mono at the bottom right for stereo.** Each side then goes through a pedal of its own, and one set of knobs, switches and trims moves both. With a pedal that has two outputs, the left side plays its first and the right side its second.

- The sides never mix. Each one is what the pedal gives in mono with that side's signal.
- Chorus, phaser and tremolo swing in step on both sides, so they do not widen a mono signal.
- It takes about 1.4 times the processor load of mono, 1.9 times at most. The heaviest in stereo, in % of one core as they start and with every knob full: the Mark IIC+ (42 and 58), the 5150 (42 and 47), the BE-100 (15 and 64), the Deluxe Reverb (25 and 52), the Twin Reverb (24 and 49), the Rockerverb 50 (32 and 49, and 19 as it starts without its springs), the JC-120 (34 and 40), the DR103 (20 and 40), the SLO-100 (32 and 38), the JCM800 (17 and 39), the ODS (17 and 38), the Express (25 and 31), the Princeton Reverb (23 and 30), the Uni-Vibe (30 and 30), the Dual Rectifier (24 and 26), the AC30 (20 and 27), the Model T (15 and 26), Muff-TS R4 (17 and 21) and the Desolate Fuzz (17 and 20). The Marshall 1959, 2204 and 1962 take 14 to 20 as they start, and up to 34 with every knob full and different playing on each side.
- **Muff-TS R4 and a whole amp fit on one track in stereo**, though REAPER runs a track's effects on one core. At 48 kHz with blocks of 128 samples, one after the other:

  | Muff-TS R4 into | Average, one core | Slowest block |
  |---|---|---|
  | JCM800 | 61 % | 83 % |
  | AC30 | 51 % | 66 % |
  | ODS | 43 % | 52 % |
  | 5E3 | 41 % | 56 % |

  An amp works harder behind a fuzz than with a clean guitar, so these are more than the two loads added up. They were measured before the engine last got faster, so they may be a little lower now. REAPER itself rendered 40 s of the first two in 68 % and 56 % of real time, loading included.
- Switching starts the pedal afresh with a 20 ms fade, which cuts off echo and reverb tails. The setting cannot be automated.
- The project remembers it, and it stays when you change pedal. Projects from before it open in mono.

**Click 2x at the bottom right for cleaner highs.** A pedal then works at twice its internal rate: 384 kHz instead of 192 in a 48 kHz project. Hard distortion makes overtones too high for any rate, and what does not fit folds back as harsh tones that are not in tune with the note. It is off at first, and works with every pedal.

- With 2x the folded tones are 3 to 7 dB lower in the Express played hard, 5 to 7 dB in the JCM800, and 7 to 21 dB in the Silicon Bender (notes of 662 and 1249 Hz). On a clean sound there is next to nothing to hear.
- It takes about twice the processor load; the Express only about 1.3 times. In stereo the JC-120 takes about 61 % of a core with it and the Rockerverb 50 about 57 %. With every knob full they have single blocks that take longer than they last, so they may crackle with small blocks. The 5150 takes about 76 %, the Mark IIC+ about 73 % and the SLO-100 about 54 %. The Deluxe, Twin and Princeton Reverb take 43 to 47 %. The Uni-Vibe takes about 54 % and the Model T about 29 %.
- Switching starts the pedal afresh with a 20 ms fade. It cannot be automated.
- The project remembers it, and it stays when you change pedal. Projects from before it open with it off.
- The delay stays 31 samples. Only at 176.4 kHz and above it goes from none to 31, and the plugin asks the host to restart it for that.

**Set In once for your interface.** A fuzz reacts to real volts, and the plugin takes digital full scale as 5 V peak. If your interface's instrument input clips at another peak voltage V at the gain you use, set In to 20 × log10(V / 5) dB. For example, an input that clips at 2.5 V peak needs −6 dB.

**Show the guitar to load it as the real pedal would.** Open the menu at the top left and choose Advanced > Show the guitar. A line with Pickup, Volume and Tone appears at the bottom, in every Pedal Box window, until you hide it again. An interface input of 1 megohm hardly loads the pickups, but a fuzz with a low input impedance takes much of their treble. With Pickup off, the plugin sounds like the pedal with a buffer in front, which is also how the Quad Cortex capture and the breadboard recordings were made.

- Choose the pickup nearest to yours. What matters most is its inductance, which sets where the treble starts to go. A P90 lies between Humbucker and Hot humbucker.

  | Choice | Inductance | Resistance | Winding and cable | Volume and tone pots together |
  |---|---|---|---|---|
  | Single coil | 2.4 H | 6 k | 610 pF | 125 k |
  | Humbucker | 4.4 H | 8 k | 630 pF | 250 k |
  | Hot humbucker | 8 H | 16 k | 650 pF | 250 k |

- **Use it only on the first pedal after the guitar.** Turn it off when something else comes first, also in the plugin chain.
- **Leave your real guitar's volume and tone fully up and turn the ones in the plugin.** They load the pickup and the pedal like the guitar's own, so a fuzz cleans up when you turn Volume down. They do nothing while Pickup is off.
- It assumes an interface input of 1 megohm and about 5 m of cable.
- Expect a lot on fuzzes and little elsewhere. With a humbucker and the starting knobs the Silicon Bender loses 21 dB at 2 kHz and the Kewpie Fuzz 9 dB. Pedals with a high input impedance, such as the Klon, the Blues Breaker and the JCM800, change by less than 1 dB.
- Like stereo, Pickup starts the pedal afresh with a 20 ms fade and cannot be automated. Volume and Tone turn without a break and can be automated.
- All three are saved with the project and stay when you change pedal. Older projects open with Pickup off and the other two fully up.
- Hiding the line changes nothing in the sound. If a project has Pickup on while the line is hidden, the bottom of the window says so.

**Or play through your own guitar's knobs.** The [impedance program](impedance/README.md) measures your guitar while you play and tells every open Pedal Box about it, when started with `--link`. A fuzz then reacts to the guitar's real volume and tone. This needs a small box with one resistor. It has been tried on simulated guitars only: nobody has built the box yet.

- Set Pickup to any choice but Off, on the first pedal only. The button then says Measured, and Volume and Tone show the real knobs in orange. The pickup, volume and tone chosen in the plugin come back when the program closes.
- A filter in front of the pedal removes the measuring tones: everything above 14 kHz, and two narrow gaps at 22 and 34 Hz. They end up below −100 dB.
- What you hear of a turned knob is immediate, as it is in the signal. The load on the pedal follows about 1/3 s later.
- Pedal Box is silent while the program calibrates, also when bypassed, and comes back half a second later.
- Turning the volume very fast can let a short low thump through. It is meant for guitars: a bass's low notes get thinner when the filter has to work hard.
- Offline renders leave it out and use the chosen pickup, as the guitar is not there to be measured. A project does not save the measurement.
- Only simulated pedals can use it. A capture, or a real pedal after the box, gets the tones too.

**Click Gate at the bottom to silence hiss between notes.** The simulated parts make no noise of their own. The hiss you hear is your guitar's and interface's, and a pedal with a lot of gain makes it much louder. The gate silences the input in front of the pedal while it stays below the level you choose, from −80 to −40 dB.

- Start at −80 dB and raise it until the hiss stops between notes. Too high a setting cuts off notes as they fade.
- It reads the peak level of the input as it comes from the interface, before In. It opens within 1 ms and fades out over 0.1 s once the input is 6 dB below the chosen level.
- It does nothing about hiss while a note sounds.
- Echoes and reverb ring out after it closes. In stereo each side has a gate of its own.
- It can be automated and switches while you play. It is saved with the project and stays when you change pedal. Older projects open with it off, and off leaves the sound exactly as it was.

## Add a pedal

For a step-by-step walkthrough from an LTspice schematic (including converter and validation scripts and a copy-paste parts library), see **[BUILDING_PEDALS.md](BUILDING_PEDALS.md)**. For CPU optimization tips on large circuits, see [OPTIMIZATION.md](OPTIMIZATION.md).

1. Make a folder with the pedal's name in one of the categories in `pedals/`.
2. Write `pedal.txt` in it (below). Copy the parts from the ngspice netlist; most lines are the same.
3. Optional: put a FaceplateMaker spec in `faceplate/faceplate.json` with the same knob positions, then run `python build.py face "Name"`. It writes `face.png`. Without a picture the plugin draws a plain face with the knob names.
4. Pick it from the menu. A mistake in the file is shown with its line number.
5. Compare it with ngspice before trusting it. `check.py` has examples.

**Or use a robine-spice circuit file as it is.** Put the `.cir` file in a folder of its own in a category: the plugin draws a plain face with its knobs. All 64 files in robine-spice load. For a face, a name or better knob names, add a `pedal.txt` with a `.circuit` line, as in [Orange Squeezer](pedals/Compressors%20and%20filters/Orange%20Squeezer/pedal.txt).

A project saves the pedal's name, the knobs, mono or stereo, 2x, the guitar's pickup, volume and tone, the gate, and a copy of `pedal.txt`. If you later edit the file, old projects keep the old sound until you click the notice at the bottom of the window. A window that is already open shows no notice and plays on with its copy: click the name at the top, then **Read this pedal's file again**. Both ways keep the knobs. Choosing the pedal from the list again also loads the new file, but puts the knobs back to their starting positions.

## The curve of the log pots

**Since 2026-12-27 the A and C pots of every `pedal.txt` follow the 15 % curve**, 15A and 15C. The source for it speaks of C pots. For A pots it is our choice, because schematics rarely give more than the letter. The starting positions were moved, so each pedal starts with the same sound as before.

A project saved earlier plays on with its own copy of the file. If you let it read the new one, the knobs stay where they are and the sound changes. For the old sound, turn them like this:

| | 0.1 | 0.2 | 0.3 | 0.4 | 0.5 | 0.6 | 0.7 | 0.8 | 0.9 |
|---|---|---|---|---|---|---|---|---|---|
| A pot, such as most volumes | 0.10 | 0.18 | 0.24 | 0.30 | 0.39 | 0.53 | 0.66 | 0.73 | 0.81 |
| C pot | 0.20 | 0.27 | 0.34 | 0.47 | 0.61 | 0.70 | 0.76 | 0.82 | 0.90 |

Pedals that play a robine-spice file keep that file's own curve.

## Our own pedals and their versions

`designs.py` writes these from the part lists of the designs in the PCBstuff repository, so a changed board can be carried over with one command. They live in `pedals/Personal`, which git ignores: they are not in this repository or in the packages, and `git clean -fdx` deletes them.

| Pedal | Made from | Worst error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|---|
| Argus R1 | `Argus-v1` | 0.007 % | 0.06 dB | 8 / 12 % |
| Arkaim R1 (Megalith) | `Arkaim-Megalith-v1` | 0.03 % | 0.15 dB | 8 / 12 % |
| Percolator R1 | `Percolator-v1` | 0.001 % | 0.02 dB | 13 / 15 % |
| Hyper Fuzz R1 (FZ-2) | `Hyper-Fuzz-v1` | 0.006 % | 0.12 dB | 11 / 15 % |
| Muff-TS R4 | `muff-ts-r1` | 0.001 % | 0.04 dB | 16 / 22 % |
| Clean Boost R2 | `clean-boost-r2` | 0.008 % | 4.2 dB | 3 / 3 % |

The figures of Argus, Arkaim, Percolator and Muff-TS are from before their log pots changed curve. Their boards have changed since in PCBstuff, so `designs.py check` now compares them with a newer circuit.

The version is in the pedal's name and at the bottom of its window: revision, date and PCBstuff commit of the design file. `pedal.txt` also has a check sum of the circuit.

| Command | What it does |
|---|---|
| `designs.py status` | lists each pedal as up to date or behind its design, and tells if there is a newer revision |
| `designs.py build "Argus"` | writes `pedal.txt` and the face spec again |
| `designs.py face "Argus"` | draws the face again |
| `designs.py check "Argus"` | compares it with ngspice running the design's own simulation, about 40 s for all six |

For a new revision, change `rev` and `source` in `DESIGNS` in `designs.py`, then build, face and check. It gets a folder of its own, so the old revision stays for projects that use it. A new design goes in Personal unless `DESIGNS` gives it another `category`; after that its folder can be moved freely.

- Trimmers on the board are knobs marked INSIDE. Solder jumpers are as they come from the factory, except the Muff-TS gate, which is a switch.
- The Muff-TS has the jumper of its gate mod (JP2) as the Gate mod switch, starting on, and the trimmer (RV8) as the Gate knob, starting at 0. Off is the board without the mod, and the Gate knob then does nothing. On with Gate at 0 is close to that but not the same, because the trimmer's 100k stays across R14: 0.4 to 0.7 dB quieter on normal notes and about 2 dB on the quietest. The gate is useful up to about 0.5; near 1 the pedal is silent.
- The Clean Boost's 4 dB is above 12 kHz, 48 dB under the note, and only when it clips at full Level: its simulation clips the op-amp with a sharp corner, the plugin with a softer one. With the same corner in both the difference is 0.13 dB. Which one is nearer to a real TL072 has not been measured.
- Loads in this table and the next ones are the quickest of three runs in the plugin at 48 kHz, playing a guitar chord with the knobs at their starting positions. With other programs using most of the processor they can double.
- None of these has been compared with a built pedal.

## TS9 and SD-1

Until 2026-12-26 these played robine-spice's files, which left out both buffers and the supply and had an ideal op-amp. They are now whole circuits from drawings, with a JRC4558 on 9 V.

| Pedal | Drawn from | Worst error against ngspice | Worst 1/3-octave band |
|---|---|---|---|
| TS9 | [ElectroSmash's TS808](https://www.electrosmash.com/posts/tube-screamer-analysis/) with the TS9's two output resistors | under 0.0001 % | 0.23 dB |
| SD-1 | [Boss's own drawing](https://electricdruid.net/images/overdrive/BossSD-1SuperOverdrive.gif) | under 0.0001 % | 0.21 dB |

- **The TS9's Drive is now logarithmic**, as in the real one. In the middle it has less gain than the old linear one, and the ends are the same.
- The real Tone pots have special tapers, steep at both ends and flat in the middle. Here they are linear, so only the ends and the middle agree.
- With a 4.5 V peak at the input, where the op-amp and the buffers run out of supply, the error is 0.001 %.
- The transistor, diode and op-amp models are typical ones, not measured from these pedals. The bypass switches are left out.
- The load has only been measured with other programs using the whole processor: 13 % for the TS9 and 18 % for the SD-1, when the Rat, 4 % in the table below, took 11 %.
- Neither has been compared with a real pedal.

## Op-amp pedals from robine-spice

These play robine-spice's circuit files and op-amp models unchanged ([licence](pedals/robine-spice%20licence.txt)).

| Pedal | Op-amp model | Worst error against ngspice | Worst 1/3-octave band | Load, mono / stereo | Compared with a real one by robine-spice |
|---|---|---|---|---|---|
| Blues Breaker | ideal | under 0.0001 % | 0.14 dB | 4 / 5 % | no |
| Distortion+ | 741 | under 0.0001 % | 0.01 dB | 2 / 3 % | bronze: 2 of 3 settings close |
| Orange Squeezer | ideal | under 0.0001 % | 0.004 dB | 4 / 4 % | no |
| Rat | LM308 | 0.0001 % | 0.14 dB | 4 / 4 % | tin: 0 of 1 settings close |
| Phase 90 | ideal, oscillator with supply limits | 0.0002 % | 0.005 dB | 8 / 11 % | no |
| Centaur | TL072 | under 0.0001 % | 0.14 dB | 3 / 5 % | silver: 6 of 8 comparisons close |

- **A small error against ngspice does not mean it sounds like the pedal.** It means the plugin solves the file correctly. We have not compared any of these with a real pedal.
- An ideal op-amp never clips. The Blues Breaker clips in its diodes instead, but where a real op-amp would run out of supply voltage, it does not.
- Knobs turn as their files say, which may differ from the real pots.
- The Phase 90's **Trimmer** starts at 0.54 instead of the file's 0.56, where the bottom of the sweep just reaches the JFETs' pinch-off (−2.02 V) and the two notches span 4.3 octaves (58–1169 Hz and 341–6814 Hz) instead of 2.1.
- The Klon could need a full core with extreme input (10 V noise, or 5 V at 15 kHz), and 24 % with the guitar 20 times louder. That was before the engine got faster; its normal load has since dropped by about a third.

**An op-amp in your own pedal** is a `.subckt` copied from one of these files and an `X` line for each amplifier. [TS9](pedals/Boosts%20and%20overdrives/TS9/pedal.txt) is an example.

## Tube, MOSFET and coil pedals and amps from robine-spice

These also play robine-spice's files and models unchanged, except the JCM800 Preamp and the 6V6 of the 5E3. robine-spice's passes nearly twice the current of the data sheet and gave the amp 23 W at 10 % distortion. Ours is fitted to [Tung-Sol's data sheet](https://tubedata.jp/sheets/127/6/6V6GTA.pdf) and gives 15 W, which is what the real amp is rated at.

| Pedal | Parts | Worst error against ngspice | Worst 1/3-octave band | Load, mono / stereo | Compared with a real one by robine-spice |
|---|---|---|---|---|---|
| Cry Baby | transistors and a coil | 0.0001 % | 0.02 dB | 4 / 6 % | not compared |
| OCD | MOSFETs, op-amps | under 0.0001 % | 0.12 dB | 3 / 5 % | 0 of 7 settings close |
| MOSFET Overdrive | MOSFETs (BS170) | under 0.0001 % | 0.02 dB | 8 / 13 % | not a copy of a pedal |
| Bassman Preamp | 12AY7, 12AX7 | 0.0001 % | 0.03 dB | 6 / 6 % | not compared |
| JCM800 Preamp | 12AX7 | 0.001 % | 0.04 dB | 5 / 7 % | not compared |
| JCM2000 Preamp | 12AX7 | 0.01 % | 0.05 dB | 5 / 7 % | not compared |
| Rockerverb Preamp | 12AX7 | 0.01 % | 0.02 dB | 5 / 8 % | 0 of 12 settings close |
| 5E3 | whole amp, 6V6, 15 W | 0.0007 % | 0.16 dB | 8 / 10 % | 0 of 9 settings close, with the old 6V6 |
| ODS | whole amp, EL34, 50 W | 0.02 % | 0.32 dB | 15 / 19 % | not compared |
| AC30 | whole amp, EL84, 30 W | 0.0003 % | 0.03 dB | 20 / 25 % | 0 of 11 settings close |
| JCM800 | whole amp (2203), EL34, 100 W | 0.04 % | 0.08 dB | 12 / 17 % | 0 of 7 settings close |

- **The JCM800 Preamp is corrected after Marshall's drawings** since 2026-12-26. robine-spice's file had two resistors that are not in the amp (47k and 68k), a linear Master and two smaller supply capacitors. Its [circuit file](pedals/Amps%20and%20preamps/JCM800%20Preamp/marshall-jcm800-2203-preamp.cir) lists the changes. The load is from before them.
- **None of these is shown to sound like the real thing.** robine-spice's own comparisons with captures of the real devices mostly found them different, and we have made none.
- **The preamps, amps and bass amps need a cabinet after them**, as an impulse response in the next plugin. A preamp can go through the [100W Power Amp](#100w-power-amp), the [Dual Rectifier Power Amp](#dual-rectifier-power-amp), the [Twin Reverb Power Amp](#twin-reverb-power-amp) or the [VH4 Power Amp](#vh4-power-amp) first. The whole amps have a **Load** switch, see [Speaker or resistor](#speaker-or-resistor).
- **Volts out differ.** Each of these files says how many volts are digital full scale, chosen so that every amp starts about 6 dB louder than the dry guitar. An amp's own volume knobs start where they sound right, so turning them up still gets loud. Resting the mouse on **Out** shows the volts.
- **The pedals start at a similar level**, between 3 dB quieter and 8 dB louder than the guitar, through their own volume knobs. At 5 V to full scale both ways they keep their real volts, so one can follow another.
- **Extreme input costs more.** With 5 V noise or a 5 V tone at 15 kHz the whole amps can need more than a core. With the guitar 20 times louder they do not.
- ngspice itself stops on some of the whole amps' settings unless each node gets 0.1 pF to ground. Those were compared that way.

## Speaker or resistor

The whole amps have a **Load** switch. **Speaker**, where they start, gives the output transformer the impedance of a 12 inch guitar speaker in its cabinet. **Resistor** gives it a plain resistor, as before. Four more positions are real speakers, and with those the **Cabinet** switch sets an open or a closed back. All of it changes what the amp puts out, not the sound of a cabinet, so an impulse response still has to follow.

**The seven bass amps have only Speaker and Resistor**, and their Speaker is a bass speaker: see [B-15N](#b-15n), [SVT](#svt), [1992 Super Bass](#1992-super-bass), [DR201](#dr201), [360-361](#360-361), [Bass 400](#bass-400) and [800RB](#800rb). The rest of this section is about the guitar amps.

A speaker's impedance rises at its resonance and in the treble, and a tube amp gives more voltage where it does. With the knobs as they start and a chord, against Resistor:

| | 80–125 Hz | 250–1000 Hz | 2–4 kHz | 4–10 kHz |
|---|---|---|---|---|
| Without feedback: 5E3, 5E3 Iron, both AC30s, Dual Rectifier | +5 to +7 dB | -1 dB | +2 to +3 dB | +6 to +7 dB |
| Rockerverb, BE-100, Super Lead, JCM800s, Trainwreck, Dumble, SLO-100, Mark IIC+, OR120, 5150, the five Fenders from Deluxe Reverb to Champ 5F1 | +2.5 to +7 dB | -0.5 dB | +1 to +3 dB | +1.5 to +5 dB |
| Bluesbreaker, Sunn, DR103 | +1 to +1.5 dB | 0 dB | +0.5 to +1 dB | +0.5 to +2 dB |

- **Pick Resistor if the impulse response was recorded through a tube amp.** Such a recording holds the same lift already, and it would count twice. One made with a solid-state amp does not. Neither holds what the amp's clipping does with it.
- **Estimated:** the impedance itself: 6.7 ohm of voice coil, 0.6 mH with losses, and a resonance at 95 Hz that reaches five times the nominal value. The coil's resistance is that of an [8 ohm Celestion G12M](https://celestion.com/), the height of the peak that of [Aiken's reactive load](https://aikenamps.com/index.php/designing-a-reactive-speaker-load-emulator). No speaker was measured.
- **The peaks get higher.** When an output tube cuts off, the coil answers with a spike of up to about 2.5 times the resistor's peak, as a real one does.
- **CPU:** 1 to 13 % less than with Resistor in the 5E3, AC30 and Super Lead. Resistor takes what the amps took before. The four real speakers take 1 to 5 % more than Speaker, and 9 % more at worst, in the AC30. A load that is not picked takes nothing.
- Resistor sounds exactly as the amps did before the switch. The errors and powers in the amps' own sections were measured with it.
- **Against ngspice with Speaker**, 40 settings of eleven amps differ by 0.14 % at most, and by 0.6 dB at most in any band, both with the knobs at full. Not compared yet: the Rockerverb with its springs on, two settings of the Trainwreck and one of the Super Lead.
- The JC-120 has no such switch. A speaker changes it by 0.25 dB at most, because its output barely gives way.

**A more detailed speaker was tried and left out.** What each step changes, with the same chord, in the Super Lead, Trainwreck, 5E3, JCM800 and AC30. Difference is the share of the signal that changes. Going from Resistor to Speaker changes 28 to 44 %.

| Step | Difference | Largest band | CPU |
|---|---|---|---|
| Voice coil whose losses rise with frequency, as [Leach](https://leachlegacy.ece.gatech.edu/papers/vcinduc.html) measured | 7 to 13 % | 1.3 dB | +3 to 12 % |
| Two resonances, 70 and 125 Hz, as in a closed cabinet | 7 to 30 % | 4.3 dB | +1 to 5 % |
| Suspension that stiffens, twice as stiff at 2 mm, in a 4x12 | 0.4 to 5 % | 0.7 dB | +3 to 18 % |
| The same in a 1x12 | 1.5 to 19 % | 3.5 dB | +3 to 18 % |
| Voice coil 100 °C hotter | 10 to 20 % | 1.8 dB | none |
| All but the heat | 8 to 29 % | 4.1 dB | +15 to 21 % |
| For comparison: another speaker, 120 Hz and 0.34 mH | 12 to 33 % | 3.0 dB | none |

So the details matter about as much as which speaker it is, and mostly less. That is why there is a choice of speakers instead.

### The four speakers and the cabinet

| Load | Resonance in free air | Voice coil | Stands for |
|---|---|---|---|
| Green Beret | 125 Hz | 8.05 ohm, 0.34 mH | [WGS Green Beret](https://wgsusa.com/products/12-green-beret-25-watts), in the manner of a Celestion Greenback |
| Veteran 30 | 95 Hz | 7.99 ohm, 0.35 mH | [WGS Veteran 30](https://wgsusa.com/products/12-veteran-30-60-watts), in the manner of a Celestion Vintage 30 |
| Jensen P12R | 80 Hz | 6.05 ohm, 0.50 mH | [Jensen P12R](https://cdn.shopify.com/s/files/1/0543/2003/8061/files/Specification_Sheet_-_P12R___Jensen_Loudspeakers.pdf), an alnico speaker as in tweed amps |
| Jensen C12N | 113 Hz | 6.05 ohm, 0.90 mH | [Jensen C12N](https://cdn.shopify.com/s/files/1/0543/2003/8061/files/Specification_Sheet_-_C12N___Jensen_Loudspeakers.pdf), a ceramic speaker as in blackface amps |

- **The speakers come from their makers' data sheets**, not from a measurement. The WGS ones are there because Celestion does not publish the numbers that this takes.
- **The cabinet is calculated**, from an estimated size: two speakers with 38 litres each, or one with 45 litres in the 5E3s. A closed back stiffens the cone and raises its resonance. An open one adds a second, lower resonance, where the air in the opening moves. A 4x12 with the same air for each speaker loads the amp the same way.
- **Cabinet does nothing with Speaker and Resistor.** It starts as the amp's usual cabinet has it.
- **How much it changes**, on average over five amps, in the share of the signal: another speaker 26 %, up to 5 dB between 4 and 10 kHz. A cabinet 12 %, up to 4.4 dB between 80 and 125 Hz. Both 28 %. Closed cabinets of different sizes differ by only 4 %.
- **Match them to the impulse response**, for example Veteran 30 and Closed back for a closed 4x12 with Vintage 30s. The response holds how the speaker sounds, not how it loads this amp, unless a tube amp drove it.
- **Against ngspice**, nine settings of the new loads, in the 5E3, both JCM800s, both AC30s, SLO-100, Mark IIC+ and 100W Power Amp, differ by 0.002 % at most, and by 0.2 dB at most in any band. The other combinations were only checked to play.
- **Opening a pedal takes a little longer and more memory**, because every switch position is built then: 0.25 seconds and 80 MB at most, for the Rockerverb, SLO-100 and Dual Rectifier. The BE-100 now has more than 128 circuits, like the Mark IIC+, so it builds each one when you flip to it.

## Figment Preamp

[PedalPCB's Figment](https://docs.pedalpcb.com/project/Figment-PedalPCB.pdf) (2022) has three 2N5457 JFET stages, a tube amp's tone stack before the third, and an emitter follower. It is the whole circuit of the build guide's schematic.

| | |
|---|---|
| Worst error against ngspice, three settings | 0.0001 % |
| Worst 1/3-octave band | 0.05 dB |
| Load, mono / stereo | about 9 / 13 %, measured in turns with three of the pedals above on a busy computer and scaled to their figures |

- **Bias 1 to 3 are the trimmers inside.** They start where each JFET's drain rests at half of the doubled supply, about 8 V. The guide gives no voltages, so that is the usual advice, not PedalPCB's.
- **Estimated, because the guide does not say:** the doubled supply, 16.2 V. The noise of the chip that makes it is left out.
- **The drawing contradicts itself.** The tester readings beside Q1 to Q3 do not fit a 2N5457, which its symbols and the parts list name. The 2N5457 is what plays.
- It needs a cabinet after it, and has not been compared with a built one.

## Mofeta

[PedalPCB's Mofeta](https://docs.pedalpcb.com/project/Mofeta-PedalPCB.pdf) (2021) is a Model T style preamp with JFETs in place of the tubes: two channels, a gain stage and a follower with 2N5457s, the tone controls, a phase inverter with two 2N5088s, and a TL072 around the Master. It is the whole audio circuit of the document's schematic. The guitar goes into both channels at once. Turn Brite or Normal down to play the other alone.

| | |
|---|---|
| Worst error against ngspice, four settings | 0.0002 % |
| Worst 1/3-octave band | 0.22 dB |
| Load, mono / stereo | about 9 / 12 % |

- **Bias 1 to 3 are the trimmers inside.** The document gives no voltages. They start where the drains of Q1 to Q3 rest at 4.5 V, a figure builders mention.
- **Estimated, because the document does not say:** the supplies, 16.7 V for the "+18V", 8.75 V and −8.5 V, after the losses in the diodes and the charge pump. The charge pump's noise is left out.
- **The JFETs are typical ones.** Real 2N5457s differ a lot from one to the next, and the trimmers are there to even that out.
- **It can get loud.** With every knob but the trimmers up, the peaks reach 7.8 V, 4 dB over digital full scale. Turn Out down there.
- It needs a cabinet after it, and has not been compared with a built one.

## IVP

[Aion FX's IVP Preamp](https://aionfx.com/app/files/docs/ivp_documentation.pdf) (document of October 2025) is a pedal version of the solid state preamp of 1978: Bass and Treble, four movable EQ bands, then a Clean or a Tube channel. "Tube" is an op-amp, a pair of 2N5088s and a small transformer. The **Channel** switch is the pedal's right footswitch.

| | |
|---|---|
| Worst error against ngspice, six settings of both channels | 0.0003 % |
| Worst 1/3-octave band | 0.03 dB |
| Load, mono / stereo | Tube about 16 / 25 %, Clean about 9 / 15 %, measured in turns with three of the pedals above on a busy computer and scaled to their figures |

- **The Tube channel's bass rests on one uncertain number**, the transformer's 2.6 H, which comes from builders' forums. It agrees with the 300 Hz at which the part's rating ends. With it the channel is 6.7 dB down at 82 Hz; 1.8 H would give 9.3 dB and 3.4 H 5 dB. Its winding resistances are from distributors' listings, and its core never saturates here.
- **The bands reach further than the document says:** 16 to 24 dB each way as drawn, not 15. Their frequencies agree with it.
- **Clean is Aion's louder one.** The original's two resistor values are in the file.
- **Left out:** the overload lamp, the effects loops, and the −10 dB output, for which there is Out. The three transistor buffers count as part of their op-amps.
- **Set Input to High for loud signals.** Low is for guitars.
- It needs a cabinet after it, and has not been compared with a built one.

## Model T

[This whole amp](pedals/Amps%20and%20preamps/Model%20T/sunn-model-t.cir) is read from [Sunn's own drawing](https://schematicheaven.net/newamps/sunn_model_t.pdf) of 1973, the first generation: two channels, 12AX7s, four 6550s, 150 W into 4 ohm. The guitar goes into both channels at once. Turn Brite or Normal down to play the other alone.

| | |
|---|---|
| Worst error against ngspice, three settings | 0.002 % |
| Worst 1/3-octave band | 0.04 dB |
| Load, mono / stereo | about 11 / 15 % |

The drawing lists the voltages it should have at idle and at 150 W, and the model is within about 5 % of nearly all of them:

| Volts | Drawing, idle | Model, idle | Drawing, 150 W | Model, 150 W |
|---|---|---|---|---|
| Supply A, output tubes | 519 | 519 | 481 | 481 |
| Supply B, phase inverter | 419 | 426 | 390 | 399 |
| Supply C, first tubes | 351 | 364 | 330 | 344 |
| Plates of the first tube | 227 and 232 | 239 | 218–219 | 226 |
| Plates of the phase inverter | 271 and 251 | 281 and 263 | 271 and 251 | 263 and 246 |
| Cathodes of the phase inverter | 38 | 37.6 | 30 | 35 |
| Plates of the 6550s | 507–508 | 509 | 472 | 470 |

- **Two do not fit.** The phase inverter's cathodes are 17 % high at 150 W. Its grids are 35 V in the model and 22–25 V in the drawing, which a meter of about 2 megohm across the 1 megohm resistors there would explain.
- **Supply A is no test.** The supply was set to give those two voltages.
- **Estimated, because the drawing does not say:** the output transformer (2.2k from a maker of replacements, the rest typical values), and which way the Presence knob turns.
- **One value is a reading of handwriting:** the capacitor across R13, 22 µF. If it is 2.2 µF, the amp is 3 dB quieter at 30 and 60 Hz.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Rockerverb 50

[This whole amp](pedals/Amps%20and%20preamps/Rockerverb%2050/pedal.txt) is read from [Orange's own drawings](https://www.scribd.com/document/353017945/Orange-Rockerverb-Guitar-Amplifier-Schematic) of 2004 ([a sharper copy](https://el34world.com/charts/Schematics/files/Orange/Orange_rockreverb_50w.pdf)): the clean and the dirty channel, the spring reverb with its own two tube stages, the phase inverter and four 6V6s, 50 W into 8 ohm. The Rockerverb Preamp above is only the dirty channel, from robine-spice.

**Channel** picks the channel, **Springs** turns the reverb off and saves its load, and **Feedback** picks how much of the output goes back into the phase inverter. The channel that does not play is left out of the work.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| Dirty, springs on (as it starts) | 0.0005 % | 0.05 dB | about 21 / 32 % |
| Clean, springs on | 0.0001 % | 0.05 dB | about 18 / 29 % |
| Dirty, springs off | 0.0005 % | 0.08 dB | about 16 / 19 % |
| Clean, springs off (compared with Clean volume at 0.9 and less feedback) | 0.0004 % | 0.05 dB | about 13 / 16 % |
| Dirty, springs off, Gain and Volume full (compared with Treble at 0.8) | 0.02 % | 0.08 dB | about 26 / 38 % |

- **In stereo with the springs on, single blocks take about 50 % of a core, and up to 64 % with every knob full.** Turn the springs off, or use a larger block, if it crackles.
- **Estimated, because the drawings do not say:** the supply voltage (400 V), the bias, the output transformer, the reverb transformer and the tank. All the test voltages on the drawings are printed "???V", so there is nothing to check the idle voltages against.
- **The output tubes' supply does not sag.** A fully squared tone gives 75 W, more than the real amp could. At 44 W a 1 kHz tone has 10 % distortion. The 6V6s are fitted to [Tung-Sol's data sheet](https://tubedata.jp/sheets/127/6/6V6GTA.pdf).
- **The springs are a model of a tank, not a measured one:** two springs, 33 and 41 ms long, with about 2.2 s of decay.
- The effects loop is wired straight through.
- **The springs themselves are not compared**, because ngspice has no such part. With the springs on, both play with a silent tank, so the table covers its driver and everything after it.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## BE-100

[This whole amp](pedals/Amps%20and%20preamps/BE-100/pedal.txt) is read from [a drawing of the second version](https://elektrotanya.com/freidman_be100_-v2_rev1.5_amplifier_sch.pdf/download.html), REV 1.5 of May 2014. It was redrawn from an amp by others and is not Friedman's own. 12AX7s, four EL34s, 100 W into 8 ohm.

**Channel** picks Clean, BE or HBE, which is BE with one more tube stage in front. The two gain channels share Gain, Treble, Middle, Bass and Master; Clean has its own three knobs and Bright. The tubes that do not play are left out of the work, and their supply current is kept, so the voltages stay the same.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| BE (as it starts) | 0.0002 % | 0.10 dB | about 14 / 17 % |
| HBE | 0.0003 % | 0.09 dB | about 16 / 23 % |
| Clean | under 0.0001 % | 0.02 dB | about 10 / 13 % |
| Clean, Clean volume and Presence full, Clean treble 0.9, Bright 220p | 0.001 % | 0.10 dB | not measured |
| HBE, Gain full, Sat on, Voice 470u, Treble 0.8 | 0.02 % | 0.05 dB | about 27 / 45 % |
| BE, Gain full, Fat and C45 on, Master 0.8 | 0.01 % | 0.42 dB | about 29 / 37 % |

- **The 0.42 dB is not explained.** It is the band at 16 kHz; up to 8 kHz no band is off by more than 0.1 dB. It sits in the steep edges of the squared wave. Finer time steps do not change it, and it builds up from stage to stage as a delay of under 1 µs.
- **In stereo with every knob full it takes about 73 %, and single blocks of 128 samples can take longer than they last.** Use a larger block if it crackles.
- **Estimated, because the drawing does not say:** the output transformer (1.7k, as for four EL34s in a Marshall), the supply (468 V at idle, as measured in a JCM800), the bias (37 mA in each EL34), the clean volume pot (1M log), the taper of Gain, the voltage at which Sat clips (8 V), and which way Presence and C45 turn. There are no test voltages to check against.
- With these estimates Clean gives 117 W at 1 kHz up to 5 % distortion. A fully squared tone gives 165 W, and 210 W in the JCM800 here.
- **Voice at 500p changes nothing you can hear.** The drawing puts that capacitor on a cathode follower, which hardly notices it.
- Sat is a clipper, so it only acts on loud signals.
- The effects loop is bypassed and the line output is left out. In HBE the clean controls load the first tube, as in the amp, but the clean tube's grid and Bright do not.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Express

[This whole amp](pedals/Amps%20and%20preamps/Express/pedal.txt) is version A1a, page 3 of [a collection of Express schematics](https://www.scribd.com/document/597539829/Trainwreck-express), dated 29 September 2000. It was drawn from what someone reported seeing in an amp by Ken Fischer. It is not his own drawing, and nobody is known to have confirmed it. 12AX7s and two output tubes into 8 ohm.

**Tubes** picks EL34 or 6V6. The bias stays the same, because the amp is made to take either without adjusting.

**There is one channel.** Turn Volume down for clean, or leave it up and turn the guitar's volume down. With a 20 mV tone, Volume at 0.39 and a humbucker chosen under Pickup, going from full to 0.3 on the guitar's Volume takes the distortion from 50 to 0.6 % (EL34) and from 49 to 0.6 % (6V6).

| | EL34 | 6V6 |
|---|---|---|
| Power at 1 kHz up to 5 % distortion | 35 W | 26 W |
| Fully squared | 56 W | 39 W |
| Idle current in each tube | 39 mA | 26 mA |

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| EL34 (as it starts) | 0.02 % | 0.05 dB | about 21 / 24 % |
| 6V6 | 0.01 % | 0.05 dB | about 22 / 25 % |
| EL34, Volume 0.15 | 0.002 % | 0.08 dB | about 15 / 17 % |
| EL34, Volume and Presence full, Treble 0.8 | 0.05 % | 0.18 dB | about 26 / 31 % |
| 6V6, Volume full, Bright 500p | 0.03 % | 0.07 dB | about 25 / 29 % |

- The error is that of the solver. It says nothing about how well the drawing or the tube models match a real Express.
- The stereo loads were measured next to the JCM800 and scaled to its figure.
- [Builders report](https://ampgarage.com/forum/viewtopic.php?p=383972) about 36 W with EL34 and 22 W with 6V6 before it distorts.
- **The 6V6 is fitted to [Tung-Sol's data sheet](https://tubedata.jp/sheets/127/6/6V6GTA.pdf).** The 5E3 and the Rockerverb 50 use the same one.
- **Another bias would not make it less harsh.** From -44 to -30 V the highs of a hard chord change by 0.3 dB, and the tones folded back by the sample rate by at most 1.5 dB with EL34 and 3.5 dB with 6V6 (2x off). At -44 V a clean tone distorts over 5 times as much with EL34 as at -36 V, and at -30 V both kinds of tube run hotter than their limit (28 W of 25, 18 W of 14).
- **Estimated, because the drawing does not say:** the bias (-36 V; the two published figures are -30 and -40 V), the output transformer beyond its 6.6k, how much the supply sags, the taper of Treble, which way Presence turns, and the Off position of Bright.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## 1959 Super Lead

[This whole amp](pedals/Amps%20and%20preamps/1959%20Super%20Lead/pedal.txt) is the 100 W JMP head of [a drawing by Unicord](https://www.drtube.com/schematics/marshall/1959u.gif), Marshall's American importer, dated July 1970. 12AX7s and four EL34s into 8 ohm.

**Input** picks the jack: I is the bright channel, II the normal one, and Linked plays both, as with a cable between the channels. There is no master volume, so the power tubes distort along with the rest.

With the knobs as they start it gives 115 W at 1 kHz up to 5 % distortion, and 162 W fully squared.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| I (as it starts) | 0.04 % | 0.78 dB | about 19 / 25 % |
| I, Volume and Presence full, Treble 0.8 | 0.04 % | 0.87 dB | about 24 / 31 % |
| Linked, both volumes 0.7 | 0.04 % | 0.87 dB | about 19 / 24 % |
| I, Volume 0.2 | 0.03 % | 0.51 dB | about 17 / 22 % |

- The error is that of the solver. It says nothing about how well the drawing or the tube models match a real amp. That goes for the next two amps as well.
- The largest band differences, here and in the JCM800 2204 with its knobs full, are at 16 kHz; up to 8 kHz none is over 0.2 dB. It is the same small delay as in the BE-100, and not explained either.
- The stereo loads of these three amps are with the same signal on both sides. Different playing on each side takes up to 1.4 times as much.
- **Estimated, because the drawing does not say:** the output transformer (1.7k, as in the 2203), the supply (468 V at idle, as measured in a JCM800) and how much it sags, the bias (-44 V, about 37 mA in each EL34) and the tapers of the knobs.
- It is one version of many. A drawing of 1988 has less feedback.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## JCM800 2204

[This whole amp](pedals/Amps%20and%20preamps/JCM800%202204/pedal.txt) is the 50 W master volume amp of Marshall's drawings of 1988 and 1989, [preamp](https://www.drtube.com/schematics/marshall/2204prem.gif) and [power amp](https://www.drtube.com/schematics/marshall/2204pwrm.gif). 12AX7s and two EL34s into 8 ohm. **JCM800** in the same menu is the 100 W model, the 2203.

**Input** picks the jack. High goes through the whole preamp, Low skips the first tube. Gain is what Marshall calls Preamp Volume.

| Input needed, every knob full, 1 kHz | High | Low | Low / High |
|---|---|---|---|
| Here, for 50 W | 0.20 mV | 12.2 mV | 62 |
| [Marshall's sheet for the 2203](https://www.drtube.com/schematics/marshall/2203specs.gif) | 0.15 mV | 10 mV | 67 |
| [Marshall's sheet for the 2204](https://www.drtube.com/schematics/marshall/2204specs.gif) | 0.1 mV | 17 mV | 170 |

- **Marshall's two figures for the 2204 do not fit its own circuit.** High has one tube more than Low, so Low / High is the gain of that tube. A 12AX7 cannot reach 170: its amplification factor is about 100. The 2203 has the same [preamp](https://www.drtube.com/schematics/marshall/2203prem.gif), and its sheet agrees with the amp here. The sheets do not say at which power they measured; 50 W is an assumption.
- **Power:** 76 W at 10 % distortion, with 20 mV into Low. Marshall says 90 W at 10 %, so this one is weaker than its sheet. How much the supply sags and the output transformer are estimates.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| High (as it starts) | 0.0005 % | 0.05 dB | about 16 / 21 % |
| High, Gain, Master and Presence full | 0.03 % | 0.53 dB | about 27 / 34 % |
| High, Master 0.2 | 0.0002 % | 0.01 dB | about 16 / 21 % |
| Low, Master full | 0.0001 % | 0.03 dB | about 14 / 19 % |

- **Estimated, because the drawings do not say:** the output transformer (3.4k), the supply (468 V at idle, as measured in an amp of May 1983) and how much it sags, the bias (-44 V, about 37 mA in each EL34) and the tapers of the knobs.
- That amp has one resistor more in the supply than the drawings. Its first tubes run on about 40 V less than here.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## 100W Power Amp

[This power amp](pedals/Amps%20and%20preamps/100W%20Power%20Amp/pedal.txt) is everything behind the Master of the JCM800 2203, from [Marshall's drawing of 1988](https://www.drtube.com/schematics/marshall/2203pwrm.gif): a 12AX7, four EL34s and the output transformer, into 4 ohm. It turns a preamp into a whole amp: preamp, power amp, cabinet, each in its own Pedal Box or plugin.

**Set Preamp to the preamp in front, and leave that one's Out and this one's In at 0 dB.** Each preamp puts out other volts at digital full scale, and this tells the power amp how many. **The preamp's own volume knob is then the amp's Master.** Volume here is one more, for when you would rather not touch the preamp's; at full, where it starts, it does nothing.

| Preamp in front, as it starts | Its peak | Loudness against the dry guitar |
|---|---|---|
| JCM800 | 6 V | +6 dB |
| JCM2000 | 26 V | +8 dB |
| Rockerverb | 5 V | +5 dB |
| Bassman | 53 V | +5 dB |
| Figment | 4 V | +4 dB |
| Mofeta | 1 V | -8 dB |
| IVP | 0.9 V | -13 dB |
| TTTSNB | 0.1 V | -24 dB |

- **The last three are too weak for it**, as they would be for the real one, which needs 3 V for full power. Turn up their volume, or set Preamp to JCM800, which plays them as if they had more volts: they then come out 3 to 4 dB louder than the guitar.
- **Pedal** takes digital full scale as 5 V, for a guitar or a pedal straight in.
- **Power:** 122 W at 4.6 % distortion and 139 W at 10 %, at 1 kHz into the resistor. [Marshall's sheet](https://www.drtube.com/schematics/marshall/2203specs.gif) says 115 W at 4 % and 170 W at 10 %.
- **JCM800 Preamp and this against the whole JCM800:** no 1/3-octave band differs by more than 2 dB, and it is about 1 dB quieter, 1.6 dB at most. Nearly all of that is the supply: here it sags, there it does not. On the same stiff supply 0.02 % of the energy differs as they start, and 0.7 % with Gain and Master full.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| As it starts | under 0.0001 % | 0.01 dB | about 7 / 8 % |
| JCM2000, Presence full | 0.001 % | 0.12 dB | about 10 / 11 % |
| Volume 0.3 | under 0.0001 % | 0.01 dB | about 6 / 7 % |
| Pedal, Presence 0 | under 0.0001 % | 0.01 dB | about 8 / 8 % |

- The test chord went straight in, without a preamp. The loads were measured in turns with four of the pedals above on a busy computer and scaled to their figures.
- **Estimated, because the drawing does not say:** the output transformer (1.7k), the supply (468 V at idle, as measured in a JCM800) and how much it sags, and the bias (-44 V, about 37 mA in each EL34).
- The tone controls and the Master in front stand as 100k. They weaken when the first tube's grid draws current, and the preamps' files do not say how much.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Dual Rectifier Power Amp

[This power amp](pedals/Amps%20and%20preamps/Dual%20Rectifier%20Power%20Amp/pedal.txt) is everything behind the Masters of the [whole Dual Rectifier](pedals/Amps%20and%20preamps/Dual%20Rectifier/pedal.txt), with the same parts and from [the same drawing of 1993](https://el34world.com/charts/Schematics/files/Mesa_boogie/Boogie_dualrectifier.pdf): a 12AX7, four 6L6GCs and the output transformer, into 8 ohm. It goes between a preamp and a cabinet, and **Preamp** and **Volume** work as in the [100W Power Amp](#100w-power-amp).

**Mode is the feedback around the power amp.** The real amp switches it with its channels. Less feedback is louder and lets the speaker's resonance and treble through.

| Mode | Feedback | The amp has it in | Loudness with the JCM800 Preamp |
|---|---|---|---|
| Modern, as it starts | none | Red Normal, Orange Modern | +6 dB |
| Vintage | through 47k | Red Vintage, Orange Normal | +2 dB |
| Clean | twice as much | Orange Clean | -2 dB |

- **Presence hardly does anything in Modern**, because it works on the feedback. That is so in the real amp, whose Red Presence is a part of the preamp.
- **Rectifier** goes from silicon diodes to the two 5U4 tubes: 2 dB quieter, with more sag.
- **Other preamps, as they start:** JCM2000 +8 dB, Rockerverb +5, Bassman +6, Figment +4. The Mofeta (-5 dB), IVP (-11) and TTTSNB (-23) are too weak for it. Turn them up, or set Preamp to JCM800, where they come out 3 to 5 dB louder than the guitar.
- **Power:** 99 W at 7 % distortion and 106 W at 10 %, at 1 kHz into the resistor. With the tubes 61 W at 10 %, which hangs on the estimate of their sag.
- **Against the whole amp**, with its own preamp taken out and put in front: 0.1 % of the energy differs as it starts. With Gain and Master full it is 5 to 7 %, and up to 1.8 dB in one 1/3-octave band. There the power amp's grid draws current and loads the tone controls, for which 100k stands here.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| As it starts | under 0.0001 % | 0.01 dB | about 8 / 9 % |
| JCM2000, Vintage, Presence full | under 0.0001 % | 0.05 dB | about 8 / 9 % |
| Rectifier on Tubes | under 0.0001 % | 0.01 dB | about 8 / 9 % |
| Pedal, Clean, Presence 0 | under 0.0001 % | 0.01 dB | about 8 / 9 % |

- The test chord went straight in, without a preamp, with Load on Resistor.
- **Estimated, because the drawing does not say:** the output transformer (2.2k), and how much the supply sags with either rectifier.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Twin Reverb Power Amp

[This power amp](pedals/Amps%20and%20preamps/Twin%20Reverb%20Power%20Amp/pedal.txt) is the back half of the [Twin Reverb](#twin-reverb), from [Fender's drawing AB763](https://el34world.com/charts/Schematics/files/Fender/Fender_twin_reverb_ab763.pdf): a 12AT7, four 6L6GCs and the output transformer, into 4 ohm. It goes between a preamp and a cabinet, and **Preamp** and **Volume** work as in the [100W Power Amp](#100w-power-amp). The amp has no Presence and no Master.

- **It clips later than the Marshall and the Mesa.** It takes about 6 V at the phase inverter to reach full power, where the Marshall takes 3 V and the Mesa in Modern 2 to 3 V. With the JCM800 Preamp, as both start, it is 6 dB louder than the guitar.
- **Other preamps, as they start:** JCM2000 +12 dB, Rockerverb +5, Bassman +10, Figment +4. The Mofeta (-10 dB), IVP (-15) and TTTSNB (-27) are too weak for it. Turn them up, or set Preamp to JCM800, where they come out about 4 dB louder than the guitar.
- **Power:** 106 W at 5 % distortion and 114 W at 8 %, at 1 kHz into the resistor. Fender rated the amp at 85 W.
- **At idle** the voltages are within 4 % of the ones on the drawing, which allows 20 %.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| As it starts | under 0.0001 % | 0.01 dB | about 8 / 9 % |
| JCM2000 | under 0.0001 % | 0.03 dB | about 8 / 9 % |
| Volume 30 % | under 0.0001 % | 0.01 dB | about 8 / 9 % |
| Pedal | under 0.0001 % | 0.01 dB | about 8 / 9 % |

- The test chord went straight in, without a preamp, with Load on Resistor. With two of the speaker loads the worst band is 0.03 dB.
- **Not on the drawing:** the output transformer (2k and its leakage as the Hammond that replaces it, the rest estimated), and how much the supply sags, which is calculated from the windings of a Hammond power transformer of the same rating.
- The Twin is an open-backed amp with two 12 inch speakers, so **Cabinet** starts at Open back. It matters only with one of the measured speakers in **Load**, see [Speaker or resistor](#speaker-or-resistor).
- It needs a cabinet after it and has not been compared with a real one.

## VH4 Power Amp

[This power amp](pedals/Amps%20and%20preamps/VH4%20Power%20Amp/pedal.txt) is the back half of the VH4, from [a drawing on a forum](https://music-electronics-forum.com/forum/schematic-requests/49843-), made in 2012 and not Diezel's own: a 12AX7, four output tubes and the output transformer, into 8 ohm. It goes between a preamp and a cabinet, and **Preamp** works as in the [100W Power Amp](#100w-power-amp). **Master** is the amp's own.

**Tubes** picks EL34, KT77 or 6L6. The amp has a trimmer for the bias, so each has its own here, for the same 39 mA per tube at idle:

| Tubes | Bias | Power at 2 % distortion | Power at 9 % | Level against EL34 |
|---|---|---|---|---|
| EL34 | -42.5 V | 107 W | 133 W | 0 dB |
| KT77 | -47.7 V | 125 W | 149 W | +0.3 dB |
| 6L6 | -48.8 V | 89 W | 108 W | -0.7 dB |

- **It takes the most drive of the four:** about 8 V at its input for full power. With the JCM800 Preamp, as both start, it is 6 dB louder than the guitar.
- **Depth** boosts the lows and low mids, by up to 14 dB at 200 Hz. **Presence** lifts everything from about 200 Hz up, by up to 9 dB. Most of both happens in the last fifth of the knob; at noon they add 1 dB.
- **They may not be like the amp's.** Diezel's manual puts Depth at 80 to 90 Hz and Presence at 4 kHz, so the drawing may have a wrong part there. I kept it as drawn.
- **Other preamps, as they start:** JCM2000 +15 dB, Rockerverb +5, Bassman +12, Figment +5. The Mofeta (-9 dB), IVP (-14) and TTTSNB (-26) are too weak for it. Turn them up, or set Preamp to JCM800, where they come out 3 to 6 dB louder than the guitar.
- **The power** is at 1 kHz into the resistor. Diezel rates the amp at 100 W.
- **At idle** the four supply voltages are within 1.5 % of the ones on the drawing.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| As it starts | under 0.0001 % | 0.01 dB | about 8 / 9 % |
| JCM2000, Presence and Depth full | under 0.0001 % | 0.03 dB | about 9 / 10 % |
| Master 30 % | under 0.0001 % | 0.01 dB | about 8 / 9 % |
| Pedal, Presence and Depth at zero | under 0.0001 % | 0.01 dB | about 8 / 9 % |
| Tubes on KT77 | under 0.0001 % | 0.01 dB | as EL34 |
| Tubes on 6L6 | under 0.0001 % | 0.02 dB | as EL34 |

- The test chord went straight in, without a preamp, with Load on Resistor. With two of the speaker loads the worst band is 0.07 dB.
- **Estimated, because the drawing does not say:** the bias (39 mA for each tube), the output transformer (1.7k, as the Marshall's, whichever tubes are in) and how much the supply sags.
- **The tubes:** the EL34 is the Marshall's and the 6L6 the Fender's. The KT77 is fitted to [JJ's data sheet](https://www.drtube.com/datasheets/kt77-jj2005.pdf): within 2 mA of its curve for 450 V, and 11 mA on average over the plate curves for 250 V, whose bend at low plate voltages is sharper than the model's. JJ does not show what the screens take, so that is the share in [M-O Valve's sheet of 1963](https://frank.yueksel.org/sheets/084/k/KT77_GEC.pdf), whose own tube passes less current than JJ's.
- It needs a cabinet after it and has not been compared with a real one.

## 1962 Bluesbreaker

[This whole amp](pedals/Amps%20and%20preamps/1962%20Bluesbreaker/pedal.txt) is the JTM45 combo with tremolo, from [Marshall's hand-drawn schematic](https://www.drtube.com/schematics/marshall/jtm45tr.gif) for the types 1961, 1962 and 1987/T. 12AX7s and two KT66s into 8 ohm.

**Input** picks the jack: I is the channel with the tremolo, II the brighter one, and Linked plays both. **Tremolo acts on I only.** Speed goes from 4 to 10 swings a second, and at full Intensity the volume falls by about 12 dB in each.

With the knobs as they start it gives 41 W at 1 kHz up to 5 % distortion, and about 57 W fully squared.

| Setting | Error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| I (as it starts) | under 0.0001 % | 0.04 dB | about 13 / 18 % |
| I, Volume and Presence full, Treble 0.8 | 0.002 % | 0.13 dB | about 18 / 29 % |
| II, Volume 0.8 | 0.0002 % | 0.01 dB | about 15 / 23 % |
| I with Tremolo | 0.009 % | 0.13 dB | about 18 / 26 % |
| Linked, Volume I 0.8, Tremolo with Speed and Intensity full | 0.003 % | 0.03 dB | about 21 / 28 % |

- **The voltages fit the chart on Marshall's drawing.** All the plates and supplies compared are within 5 % of it.
- The KT66 is fitted to GEC's data sheet of April 1977, its screen current included.
- **Estimated, because the drawing does not say:** the output transformer (6.6k), how much the supply sags, the tapers of the knobs, and the small capacitor across the second channel's mixing resistor, which is hard to read (56 pF). No data sheet was found for the tremolo's transistor, a 2G374, so the Fuzz Face's germanium one stands in for it. It only works as a switch.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## AC30-6 Top Boost

[This whole amp](pedals/Amps%20and%20preamps/AC30-6%20Top%20Boost/pedal.txt) is the all-tube AC30/6 of the 1960s, from Jennings' drawings [OS/065](https://www.voxac30.org.uk/images/schematics/closeups/large_os_065.jpg) of 1964 and [OS/013](https://www.voxac30.org.uk/images/schematics/closeups/vsl_os013.jpg), the Top Boost unit. ECC83s and four EL84s into 8 ohm. **AC30** in the same menu is another circuit, the AC30C2 of 2009.

**Input** picks the channel: Normal, Brilliant (with Treble and Bass), or Linked, as with a cable between the two. **Cut takes highs away** as it is turned up.

With the knobs as they start it gives 25 W at 1 kHz up to 5 % distortion, and 49 to 53 W driven hard. The processor load is about 12 / 16 % (mono / stereo), and 13 / 17 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Brilliant (as it starts) | under 0.0001 % | 0.04 dB |
| Brilliant, Volume full, Treble 0.8, Cut 0 | 0.002 % | 0.02 dB |
| Linked, both volumes 0.8 | 0.0002 % | 0.02 dB |
| Normal, Volume full, Cut full | under 0.0001 % | 0.01 dB |

- The error is that of the solver. It says nothing about how well the drawing or the tube models match a real amp. That goes for the next three amps as well.
- The processor loads of these four amps were counted in processor cycles, in turns with three of the older amps on a busy computer, and scaled to their figures. They are with the same signal on both sides.
- The errors and powers of these four amps are with Load on Resistor.
- **Left out:** the Vib/Trem channel. Its current is kept.
- **Estimated, because the drawings do not say:** the output transformer (4k, with the resistance and leakage of a Hammond replacement), the supply (320 V at idle, as drawn) and how much it sags, and the tapers of the knobs.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## SLO-100

[This whole amp](pedals/Amps%20and%20preamps/SLO-100/pedal.txt) is the Super Lead Overdrive of [a drawing of March 1996](https://el34world.com/charts/Schematics/files/Soldano/Soldano_slo100.pdf), compared with [Rob Robinette's](https://robrobinette.com/How_the_Saldano_SLO-100_Works.htm). 12AX7s and four 6L6GCs into 8 ohm.

**Channel** picks Overdrive or Normal, each with its own gain and master. Crunch and Bright act on Normal only. The effects loop has nothing in it.

Normal with its master full gives 144 W at 1 kHz up to 5 % distortion, and about 220 W fully squared. The processor load is about 23 / 32 % as it starts, 13 / 20 % in Normal and 29 / 38 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Overdrive (as it starts) | 0.0006 % | 0.07 dB |
| Overdrive, gain, master and Presence full | 0.01 % | 0.13 dB |
| Normal, gain 0.6, master 0.8 | 0.0005 % | 0.05 dB |
| Normal, Crunch and Bright, gain full | 0.0006 % | 0.05 dB |

- The voltages at idle are within 4 % of those on the drawing.
- **The wiring's capacitance is in it, 10 to 60 pF at eleven points, estimated.** Without it the stages from V3 on rang for a few samples when every knob was full, with spikes of over 500 V at the output. With it the peaks stay near 150 V.
- **Estimated, because the drawing does not say:** the output transformer (2.2k, as Robinette has it), how much the supply sags, the bias (-52 V, about 42 mA in each 6L6GC) and the tapers of the knobs.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Dual Rectifier

[This whole amp](pedals/Amps%20and%20preamps/Dual%20Rectifier/pedal.txt) is the two-channel Solo Head from [Mesa's drawings](https://el34world.com/charts/Schematics/files/Mesa_boogie/Boogie_dualrectifier.pdf) of May 1993. 12AX7s and four 6L6GCs into 8 ohm.

- **Mode** picks the channel and its voice: Orange Clean, Normal or Modern, Red Vintage or Normal. Each channel has its own six knobs, and the other channel's do nothing. Only "Orange presence" also acts in Red, as in the amp.
- **Orange Modern and Red Normal have no feedback around the power amp**, so they are louder and looser. Orange Clean has the most.
- **Rectifier** picks silicon diodes, or the two 5U4s, which give less voltage that sags more.

Orange Clean gives 29 W at 1 kHz up to 5 % distortion with its master as it starts, and 89 W driven hard. The processor load is about 18 / 23 % as it starts, 14 / 20 % in Orange Clean and 18 / 26 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Red Normal (as it starts) | 0.0005 % | 0.10 dB |
| Orange Clean, gain and master 0.8 | 0.001 % | 0.20 dB |
| Orange Normal | 0.0004 % | 0.03 dB |
| Orange Modern, gain full, master 0.8 | 0.003 % | 0.33 dB |
| Red Vintage, tube rectifier, gain full, master 0.8 | 0.002 % | 0.35 dB |

- The voltages at idle are within 6 % of those on the drawing, except at the cathode of the third stage: 4 V here, 6 V there.
- **Left out:** the effects loop, which is bypassed, and the 1M resistor between the channels that keeps the switch from popping.
- **Estimated, because the drawings do not say:** the output transformer (2.2k), how much the supply sags with each rectifier (the 5U4's drop is from RCA's data sheet) and the tapers of the knobs.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Mark IIC+

[This whole amp](pedals/Amps%20and%20preamps/Mark%20IIC%2B/pedal.txt) is the Simul-Class one with the graphic EQ, from [Mesa's own drawing](https://el34world.com/charts/Schematics/files/Mesa_boogie/Boogie_mkiic_plus.pdf). 12AX7s and four 6L6GCs into 8 ohm. The [TTTSNB](#tttsnb-whole-and-in-two-halves) is an op-amp version of its lead channel.

- **Channel:** in Lead, Volume sets how hard the lead tubes are fed. Then come Lead drive and Lead master, and Master as in Rhythm.
- **Treble, Bass and Middle come before the distortion**, the five EQ sliders after it. Players keep Bass low and add the lows with the EQ. The switches Treble shift, Bass shift, Deep and Lead bright are the pull knobs.
- **Power:** Class A leaves only the two 6L6GCs wired as triodes. Simul-Class adds the two pentodes.

Rhythm with Master full gives 71 W at 1 kHz up to 5 % distortion, where Mesa rates it at 75, and about 115 W fully squared. Class A gives 26 and about 44 W. **Its processor load is the highest of the amps here:** about 27 / 42 % as it starts, 21 / 30 % in Rhythm and 37 / 58 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Lead (as it starts) | 0.003 % | 0.07 dB |
| Lead, Volume, Lead drive and both masters full | 0.05 % | 0.09 dB |
| Rhythm, Volume 0.7, Master 0.8 | 0.01 % | 0.06 dB |
| Lead, Class A, EQ out | 0.002 % | 0.10 dB |
| Lead, all pull switches changed, 60 Hz full, 750 Hz at 0 | 0.007 % | 0.07 dB |

- **Several values on the drawing are hard to read.** They come from [Mesa's clearer drawing of the Mark III](https://el34world.com/charts/Schematics/files/Mesa_boogie/Boogie_mkiii.pdf) and from [Bancika's preamp after the IIC+](https://diy-fever.com/amps/mesa-mark-iic-preamp/). The file lists which.
- **The EQ bands are not where their names say.** The parts as drawn put them at 77, 372, 980, 1576 and 4823 Hz.
- **Left out:** the reverb. The effects loop has nothing in it.
- **Estimated, because the drawing does not say:** the output transformer (4k), how much the supply sags, two resistors that feed the bias (220k, chosen for the voltages on the drawing), the coupling out of the EQ, the wiring's capacitance and the tapers of the knobs.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## DR103

[This whole amp](pedals/Amps%20and%20preamps/DR103/pedal.txt) is the Custom 100, from [Hiwatt's own drawings](https://el34world.com/charts/Schematics/files/Hiwatt/Hiwatt_100w_dr103.pdf): the preamp of July 1979, the output stage and supply of 1994 and 1995. ECC83s and four EL34s into 8 ohm.

**Input** picks the channel: Normal, Brilliant, or Linked, as with a cable between the two. Both volumes always work, as in the amp. **Master volume** comes after the tone controls.

It gives 119 W at 1 kHz up to 5 % distortion, and 161 to 187 W driven hard. The processor load is about 15 / 20 % (mono / stereo) as it starts, and 30 / 40 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Brilliant (as it starts) | under 0.0001 % | 0.06 dB |
| Linked, both volumes 0.8, Master and Presence full | 0.03 % | 0.05 dB |
| Normal, volume and Bass full, Middle at 0 | 0.0003 % | 0.02 dB |

- The errors and powers of this amp and the next two are with Load on Resistor. The error is that of the solver. It says nothing about how well the drawing or the tube models match a real amp.
- **It hardly minds the speaker**, because of its strong feedback: with the knobs as they start, Speaker changes no band by more than 1 dB.
- **V1 and V2 idle at about 230 and 170 V, where the drawing says 160 and 140.** Its own resistors do not allow that, so it is taken as read with a meter that loads the circuit.
- **Estimated, because the drawings do not say:** the output transformer (1.75k, as [hiwatt.org](https://www.hiwatt.org/tech.html) has it) and how much the supply sags. The bias is -43.4 V, for 35 mA in each EL34. At the -38 V drawn, this model of an EL34 idles above what the tube may take.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## OR120

[This whole amp](pedals/Amps%20and%20preamps/OR120/pedal.txt) is the Graphic MkII, from [the American importer's drawing](https://el34world.com/charts/Schematics/files/Orange/Orange_mkii1974.pdf) of January 1974, compared with [Orange's own of 1973](https://el34world.com/charts/Schematics/files/Orange/Orange_mkii1973.pdf). ECC83s and four EL34s into 8 ohm.

- **FAC** cuts the bass in six steps: 1 is full, 6 is thin.
- **Boost** lifts the treble after Volume. Some panels call it HF Drive.
- **Input** Low is the jack that takes half of the guitar's voltage.

With Volume full it gives 108 W at 1 kHz up to 5 % distortion, and about 150 W driven hard. The processor load is about 9 / 11 % as it starts, and 14 / 20 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| High input, FAC 1 (as it starts) | under 0.0001 % | 0.01 dB |
| Volume and Boost full, Treble 0.8 | 0.001 % | 0.10 dB |
| FAC 4, Volume 0.8 | 0.0001 % | 0.04 dB |
| Low input, Volume 0.7, Bass 0.9 | 0.0002 % | 0.01 dB |

- **Estimated, because the drawings do not say:** the output transformer and how much the supply sags. No figure for the transformer turned up, so 2k was chosen, which gives the most power before it clips. The bias is -45.5 V, for 37 mA in each EL34. At the -37 V drawn, this model idles above what the tube may take.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## 5150

[This whole amp](pedals/Amps%20and%20preamps/5150/pedal.txt) is the 120 W head of 1992, from [Peavey's own drawing](https://el34world.com/charts/Schematics/files/Peavey/Peavey_van_halen_120_preamp.pdf) of the preamp and [that of the output stage](https://el34world.com/charts/Schematics/files/Peavey/Peavey_evh5150.pdf). 12AX7s and four 6L6GCs into 8 ohm.

- **Channel** picks Lead or Rhythm. Each has its own pre and post, and they share the rest.
- **Crunch** acts on Rhythm only. At 1 kHz Rhythm has 45 dB of gain, 68 with Crunch, and Lead 90.
- **Resonance** lifts the bass in the power amp, as Presence does the treble.

The power amp gives 130 W at 1 kHz at 8 % distortion, and 165 to 188 W driven hard. **It passes 5 % at only 13 W**, because its tubes idle so cold that they distort where one pair hands over to the other. The real amp is known for idling cold. The processor load is about 33 / 42 % as it starts, 27 / 36 % in Rhythm and 35 / 47 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Lead (as it starts) | 0.002 % | 0.03 dB |
| Lead, pre, Presence and Resonance full, post 0.8 | 0.009 % | 0.53 dB |
| Rhythm, pre 0.6, post 0.8 | 0.001 % | 0.12 dB |
| Rhythm, Crunch, pre full, post 0.8 | 0.004 % | 0.52 dB |

- **Estimated, because the drawings do not say:** the output transformer (2.1k, as in [Tube Amp Doctor's replacement](https://www.tubeampdoctor.com/en/output-transformer-for-peavey-5150-5150-ii-6505-6505-6534)), the supply (480 V at idle, from repairers' reports) and how much it sags, the bias (-62 V, for 16 mA in each 6L6GC) and the wiring's capacitance, 10 to 60 pF at twelve points.
- Later 5150s have other values here and there, and a Bright switch. The effects loop has nothing in it.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Deluxe Reverb

[This whole amp](pedals/Amps%20and%20preamps/Deluxe%20Reverb/pedal.txt) is the blackface one, from [Fender's drawing AB763](https://el34world.com/charts/Schematics/files/Fender/Fender_deluxe_reverb_ab763.pdf): both channels, the spring reverb, the tremolo and two 6V6GTs into 8 ohm.

- **Channel** picks Vibrato or Normal. Reverb and tremolo only work on Vibrato, as in the amp. On Normal, switch both off to save load.
- **Springs** and **Tremolo** are the two footswitches. The tremolo goes from 3.7 to 11 Hz.
- **Vibrato is much brighter than Normal**, because of a 47 pF capacitor across its volume that no switch takes out. Turning Volume up lessens that.

It gives 25 W at 1 kHz up to 5 % distortion, and 35 to 38 W driven hard. The processor load is about 18 / 25 % (mono / stereo) as it starts, 12 / 13 % on Normal without the springs, and 40 / 52 % with the tremolo on and every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Vibrato, with springs (as it starts) | under 0.0001 % | 0.03 dB |
| No springs, Volume and Treble 0.8 | 0.003 % | 0.10 dB |
| Normal, no springs, volume 0.8 | under 0.0001 % | 0.03 dB |
| No springs, tremolo with Speed and Intensity full | 0.007 % | 0.07 dB |

- The errors and powers of this amp and the next four are with Load on Resistor. The error is that of the solver. It says nothing about how well the drawing or the tube models match a real amp. The settings with springs are compared with the tank silent, as in the Rockerverb 50.
- **How deep the tremolo goes is a guess**, about 13 dB when slow and 7 dB when fast: Fender's photocell has no data sheet. It has the curve of a VTL5C3 at half its resistance, and the neon bulb a plain 60 V.
- **Not on the drawing either:** the output transformer (6.6k, resistance and leakage from the data sheet of [the Hammond that replaces it](https://www.hammfg.com/product/1750)), how much the supply sags, which is calculated from the rectifier's data sheet and the windings of a Hammond power transformer of the same rating, and the reverb transformer and tank, which are those of the [Rockerverb 50](#rockerverb-50).
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Twin Reverb

[This whole amp](pedals/Amps%20and%20preamps/Twin%20Reverb/pedal.txt) is the blackface one, from [Fender's drawing AB763](https://el34world.com/charts/Schematics/files/Fender/Fender_twin_reverb_ab763.pdf). It is the Deluxe Reverb's circuit with a Middle knob and a Bright switch on each channel, and four 6L6GCs into 4 ohm. The output stage is that of the [Twin Reverb Power Amp](#twin-reverb-power-amp).

It gives 104 W at 1 kHz up to 5 % distortion, where Fender rated the amp at 85 W, and 126 to 157 W driven hard, so it stays clean the longest of the five. The processor load is about 17 / 24 % as it starts, 11 / 12 % on Normal without the springs, and 37 / 49 % with the tremolo on and every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Vibrato, with springs (as it starts) | under 0.0001 % | 0.04 dB |
| No springs, Volume full, Bright, Treble 0.8 | 0.002 % | 0.07 dB |
| Normal, no springs, volume 0.7, Bright, Middle at 0 | under 0.0001 % | 0.05 dB |
| No springs, tremolo, Volume 0.7 | 0.008 % | 0.16 dB |

- **The cathode of the tube that lights the tremolo's bulb** idles at 23 V, where the drawing says 5.6 V. The Deluxe Reverb's drawing has the same circuit and says 17 V.
- **Estimated:** the same things as in the Deluxe Reverb. The output transformer is 2k with the leakage of the Hammond that replaces it; its resistance is a guess.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Princeton Reverb

[This whole amp](pedals/Amps%20and%20preamps/Princeton%20Reverb/pedal.txt) is the small blackface one, from [Fender's drawing AA1164](https://el34world.com/charts/Schematics/files/Fender/Fender_princeton_reverb_aa1164.pdf): one channel, the spring reverb, and two 6V6GTs into 8 ohm. Its tremolo moves the bias of the output tubes, which sounds different from the Deluxe's: about 20 dB deep when slow and 12 dB when fast, from 3.8 to 10 Hz.

It gives 23 W at 1 kHz up to 5 % distortion, and 28 to 33 W driven hard. **That is about twice the 12 to 15 W usually given for the real one**, so expect it to stay clean longer. Transformer and sag values from data sheets did not change that, so the cause is still open. The processor load is about 20 / 23 % as it starts, 11 / 14 % without the springs, and 26 / 30 % with the tremolo on and every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| With springs (as it starts) | under 0.0001 % | 0.03 dB |
| No springs, Volume full | under 0.0001 % | 0.01 dB |
| No springs, tremolo with Speed and Intensity full | 0.0004 % | 0.04 dB |

- **Estimated, because the drawing does not say:** the output transformer (8k, with the resistance of the Hammond that replaces it), how much the supply sags (calculated as in the Deluxe Reverb), and the reverb transformer and tank.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Bassman 5F6-A

[This whole amp](pedals/Amps%20and%20preamps/Bassman%205F6-A/pedal.txt) is the tweed 4 x 10 of the late fifties that Marshall's first amps copied, from [Fender's drawing 5F6-A](https://el34world.com/charts/Schematics/files/Fender/Fender_bassman_5f6a.pdf). A 12AY7, two 12AX7s and two 5881s into 2 ohm.

**Input** picks the channel: Bright, Normal, or Linked, as with a cable between the two. Both volumes always load the mixer, as in the amp.

It gives 42 W at 1 kHz up to 5 % distortion, and 58 to 62 W driven hard. The processor load is about 13 / 17 % as it starts, and 17 / 22 % with every knob full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Bright (as it starts) | under 0.0001 % | 0.04 dB |
| Bright, volume and Treble 0.8, Presence full | 0.0001 % | 0.01 dB |
| Normal, volume full, Middle at 0 | under 0.0001 % | 0.01 dB |
| Linked, both volumes 0.7 | 0.0001 % | 0.02 dB |

- **The cathodes of the phase inverter** idle at 43 V, where the drawing says 34 V. The drawing's own plate voltages need about 48 V there.
- **The 5881s are 6L6GCs here.** The speakers under Load are 12 inch types brought to 2 ohm, not the amp's four 10 inch ones.
- **Estimated, because the drawing does not say:** the output transformer (4k, with the resistance and leakage of the Hammond that replaces it) and how much the supply sags (calculated as in the Deluxe Reverb).
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## Champ 5F1

[This whole amp](pedals/Amps%20and%20preamps/Champ%205F1/pedal.txt) is the smallest tweed one, from [Fender's drawing 5F1](https://el34world.com/charts/Schematics/files/Fender/Fender_champ_5f1_schem.pdf): one 12AX7, one 6V6GT into 4 ohm, and a single knob.

It gives 3.1 W at 1 kHz at 5 % distortion, and 5 W at 28 %. The processor load is about 8 / 8 % as it starts, and 8 / 8 % with Volume full.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Volume 0.5 (as it starts) | under 0.0001 % | 0.03 dB |
| Volume full | under 0.0001 % | 0.03 dB |
| Volume 0.2 | under 0.0001 % | 0.01 dB |

- **The output transformer's iron never saturates here.** In a real Champ it is small and carries the tube's idle current, so low notes probably distort sooner there.
- The speakers under Load are 12 inch types brought to 4 ohm, not the amp's 8 inch one.
- **Estimated, because the drawing does not say:** the output transformer (7k; the replacements are 5k to 8k), how much the supply sags (calculated as in the Deluxe Reverb), and the log taper of Volume.
- It needs a cabinet after it and has not been compared with a real one. **Load** is under [Speaker or resistor](#speaker-or-resistor).

## JC-120

[This whole Jazz Chorus](pedals/Amps%20and%20preamps/JC-120/pedal.txt) is channel 2 and both 60 W power amps of [Roland's service notes](https://archive.org/details/Roland_JC-120_Service_Notes_5_1983), 5th edition, 20 January 1983. It has the distortion, the spring reverb, and the chorus and vibrato with their MN3007 bucket brigade.

**Put it on a stereo track and leave the plugin on Mono.** The amp's chorus happens in the air between its two speakers: speaker 1 (left) always plays dry, speaker 2 (right) only the delayed sound at Chorus and Vibrato. Mono already plays both speakers. A mono track may hear speaker 1 alone. The plugin's Stereo is only for a guitar track that differs left and right.

**On headphones the chorus is mostly width.** Each ear hears one speaker, so the two never mix in the air as they do in a room. To hear them beat, narrow the track's stereo width or listen in mono. Keep both sides through everything after the plugin: a mono cabinet may take only the left one, which is always dry.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Effect off, speaker 1 / speaker 2 | 0.0001 / 0.0001 % | 0.02 / 0.02 dB |
| Chorus (as it starts), speaker 2 | 0.0002 % | 0.01 dB |
| Distortion full, Volume 0.5 | 0.0003 % | 0.02 dB |
| Volume full, Bright on | 0.0001 % | 0.01 dB |
| Reverb full, Volume 0.6, Treble 0.8 | 0.0005 % | 0.01 dB |
| Reverb off, Volume full, Low input | under 0.0001 % | 0.02 dB |

| Setting | Load, mono / stereo |
|---|---|
| Effect off | about 19 / 28 % |
| Chorus (as it starts) | about 24 / 34 % |
| Chorus and distortion | about 34 / 48 % |
| Chorus, with Distortion, Volume and Reverb full | about 39 / 53 % |

- With 2x it takes about 42 % in mono as it starts, and about 61 % in stereo, which may crackle with small blocks.
- For the comparison with ngspice, a fixed delay of 4 ms stood in for the bucket brigade. `check.py chips` checks that part against its data sheet.
- **The slow oscillator agrees with ngspice** to 0.02 %. Against the waveforms on Roland's sheet: Vibrato takes 112 ms at full Speed (Roland 120) and 490 ms at the lowest (500), Chorus 1.5 s (1.2).
- **Most of the levels on Roland's sheet are met within about half a decibel.** The delayed sound is 2.4 dB weaker (1.66 V, Roland 2.2 V). That is within the spread of the MN3007's data sheet.
- Each speaker gets 66 W with 0.2 % distortion from a 1 kHz tone.
- **Simplified:** each power amp is an amplifier with the real parts around it, within 0.3 % of all its 12 transistors in ngspice. The clock of the bucket brigade is a formula, within 2 % of a calculation of the real one. `pedal.txt` lists the rest.
- **Estimated:** the springs, because no data for Roland's Z-3F tank has been found, and the FETs' spread. The reverb is as loud as with the Accutronics 8AB2D1A, which Roland fitted in the later JC-120UT.
- **Left out:** channel 1, the detector that stops the vibrato when nobody plays, and the sag of the supply.
- It plays into fixed resistors, which a speaker would change by 0.25 dB at most, needs a cabinet on each side after it, and has not been compared with a real one.

## B-15N

[This whole bass amp](pedals/Bass%20amps/B-15N/pedal.txt) is the 30 W Portaflex, from [Ampeg's own drawing 591722](https://el34world.com/charts/Schematics/files/Ampeg/) of December 1968, revised in 1974. Two 6L6GCs into 8 ohm.

The amp has two equal channels, and this is one of them. **Input** picks its Normal or Bright jack. **Ultra low** cuts everything above the bass by up to 14 dB, so turn Volume up with it. **Ultra high** lifts the treble by up to 7 dB.

With the knobs as they start it gives 42 W up to 5 % distortion, at 100 Hz and at 1 kHz, and about 60 W fully squared.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| As it starts | 0.0001 % | 0.06 dB |
| Volume full, Ultra high on, Treble 0.8 | 0.0002 % | 0.04 dB |
| Bright, Ultra low on, Volume 0.7, Bass 0.9 | under 0.0001 % | 0.01 dB |
| Volume 0.15 | under 0.0001 % | 0.02 dB |

The processor load is about 10 / 14 % (mono / stereo).

- The error is that of the solver, with Load on Resistor. It says nothing about how well the drawing or the tube models match a real amp.
- **Why this drawing:** it is the one whose values and voltages can all be read and fit together. Joe Piazza's redraw of the 1968 amp has two resistors that belong to the B-15NF, and the B-15NC of 1964 is another circuit, with cathode bias.
- **The voltages at idle** are within 16 % of the ones on the drawing.
- **Estimated, because the drawing does not say:** the output transformer (6.5k), how much the supply sags, and the tapers of the tone knobs.
- **Speaker** in **Load** is not the guitar speaker of the other amps, but a Jensen C15N in a vented cabinet, calculated from its data sheet. It gives 4 dB more at 120 Hz and 4 to 5 dB more from 3 kHz up. See [Speaker or resistor](#speaker-or-resistor).
- It needs a cabinet after it and has not been compared with a real one.

## SVT

[This whole bass amp](pedals/Bass%20amps/SVT/pedal.txt) is the 300 W head with both channels, from [Ampeg's own drawings](https://el34world.com/charts/Schematics/files/Ampeg/) 05804 (preamp, June 1969) and 05800 (power amp, October 1970). Six 6550s into 4 ohm.

**Input** picks the channel: I, II, or Linked, as with a cable between the two. Midrange, **Range** (its frequency: about 220 Hz, 800 Hz or 3 kHz) and **Bass select** act on I only. **Jack** is the Normal or Bright one.

With the knobs as they start it gives 303 W at 100 Hz up to 5 % distortion and 357 W at 1 kHz, and about 500 W fully squared. There is no master volume.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| I (as it starts) | under 0.0001 % | 0.01 dB |
| I, Bass select on Ultra low, Volume I 0.6, Range and Midrange at 0 | 0.0002 % | 0.03 dB |
| II, Bright, Ultra low II on, Volume II 0.7 | under 0.0001 % | 0.02 dB |
| Linked, Bass select on Bass cut, Ultra high II on | 0.0003 % | 0.04 dB |
| I, Ultra high I on, Volume I 0.7, Treble I 0.8, Range on 3, Midrange full | 0.01 % | 0.1 dB |

The processor load is about 28 / 46 % (mono / stereo) as it starts and 40 / 62 % with Input on Linked.

- **Not compared:** Volume I full, where ngspice stops with every setting tried.
- The error is that of the solver, with Load on Resistor. It says nothing about how well the drawing or the tube models match a real amp.
- **6550, not 6146:** the first SVTs had 6146B output tubes in nearly the same circuit, for the same 300 W. They were unreliable, and Ampeg changed to the 6550 in 1970.
- **Why these drawings:** those of 1974 and later have other tubes in the preamp but still show the old ones' voltages, which no longer add up.
- **The voltages at idle** are within 18 % of the ones on the drawings, except at one tube: V3A has 145 V on its plate, where the drawing has 200 V.
- **Estimated, because the drawings do not say:** the output transformer (1850 ohm, from the voltages that a later drawing gives at full power), the screens' supply (350 V, from the same one), how much the supplies sag, the midrange coil (100, 300 and 800 mH, as people measured it) and the tapers of the tone knobs.
- Three output tubes on each side play as one, so there is no difference between them.
- **Speaker** in **Load** is not the guitar speaker of the other amps, but an estimate of a closed 8x10 cabinet. It gives 4 dB more at 60 to 80 Hz and 3 dB more from 5 kHz up. See [Speaker or resistor](#speaker-or-resistor).
- It needs a cabinet after it and has not been compared with a real one.

## 1992 Super Bass

[This whole bass amp](pedals/Bass%20amps/1992%20Super%20Bass/pedal.txt) is the 100 W JMP head, from the [drawing of Marshall's American importer](https://www.drtube.com/schematics/marshall/1992u.gif) of July 1970. Four EL34s into 8 ohm. It is a [Super Lead](#1959-super-lead) with other values, so that more bass gets through.

**Input** picks channel I, II, or Linked, as with a cable between the two. Both volumes always work, as in the amp. I is the brighter one.

It gives 115 W at 220 Hz up to 5 % distortion and 161 W fully squared.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| I (as it starts) | under 0.0001 % | 0.02 dB |
| II, volume and Treble 0.8, Middle full | 0.001 % | 0.26 dB |
| Linked, Volume I, Bass and Presence full, Volume II 0.6 | 0.02 % | 0.75 dB |
| I, volume 0.15 | under 0.0001 % | 0.04 dB |

The processor load is about 12 / 21 % (mono / stereo) as it starts and 18 / 30 % on Linked with Volume I, Bass and Presence full.

- The error is that of the solver, with Load on Resistor. It says nothing about how well the drawing or the tube models match a real amp.
- **Estimated, because the drawing does not say:** the output transformer, the supply and its sag, the bias and the tapers, all as in the Super Lead.
- **Corrected:** the drawing has 820K at V2's cathode. It is read as 820 ohm, as in every other Marshall.
- **Speaker** in **Load** is an estimate of four 12 inch bass speakers in a closed cabinet. It gives 2.5 dB more at 80 Hz and 3 dB more at 8 kHz.
- It needs a cabinet after it and has not been compared with a real one.

## DR201

[This whole bass amp](pedals/Bass%20amps/DR201/pedal.txt) is the Custom 200, from [Hiwatt's own drawings](https://el34world.com/charts/Schematics/files/Hiwatt/Hiwatt_200w_dr201.pdf) of July 1979. Six EL34s into 8 ohm. Its preamp is that of the [DR103](#dr103).

**Input** picks the channel: Normal, Brilliant, or Linked, as with a cable between the two. Both volumes always work, as in the amp. **Master volume** comes after the tone controls.

It gives 160 W with less than 1 % distortion, and 212 to 233 W at 7 to 11 %.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Normal (as it starts) | under 0.0001 % | 0.08 dB |
| Brilliant, volume and Treble 0.8, Master 0.7 | 0.001 % | 0.02 dB |
| Linked, both volumes, Master and Presence full | 0.04 % | 0.20 dB |

The processor load is about 14 / 21 % (mono / stereo) as it starts. On Linked with both volumes, Master and Presence full it is about 35 % in mono and 80 to 110 % in stereo, so **it can crackle in stereo with everything full**. Presence at the middle brings that down to about 60 %, and Master or the volumes at 0.5 to 0.7 to about 35 %.

- The error is that of the solver, with Load on Resistor. It says nothing about how well the drawing or the tube models match a real amp.
- **Estimated, because the drawings do not say:** the output transformer (2.8k, which gives the 200 W of the name) and how much the supply sags. The bias is -40 V, for 27 mA in each EL34. At the -46 V drawn, this model of an EL34 idles too low for the drawing's own supply voltage.
- **One version of several:** some DR201s have four KT88s.
- **It hardly minds the speaker**, because of its strong feedback: Speaker changes no band by more than 0.7 dB.
- It needs a cabinet after it and has not been compared with a real one.

## 360-361

[This whole bass amp](pedals/Bass%20amps/360-361/pedal.txt) is solid state, from [Acoustic's service manual](http://www.ozvalveamps.org/repairs/circuits/amps/acoustic-service-manual-360-361.pdf) of 1970. **The 360 is the preamp and the 361 the powered cabinet**, 200 W into an 18 inch speaker. They are two halves of one amp, so they are one pedal.

**Variamp range** picks one of five frequencies, and **Variamp effect** cuts it below the middle and boosts it above, by up to 20 to 27 dB down and 10 dB up. **Fuzz** has its own attack and gain. The Low input halves the signal.

It gives about 190 W up to 5 % distortion, at 100 Hz and at 1 kHz, and 250 to 300 W fully squared.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| As it starts | under 0.0001 % | 0.01 dB |
| Bright on, Volume and Treble 0.8 | 0.0001 % | 0.03 dB |
| Variamp range 1, effect full | under 0.0001 % | 0.02 dB |
| Fuzz on | 0.002 % | 0.05 dB |
| Fuzz on, Attack and Gain full | 0.022 % | 0.22 dB |

The processor load is about 13 / 27 % (mono / stereo) as it starts, 19 / 33 % with Fuzz on, and 28 / 59 % with Fuzz and Volume full.

- The error is that of the solver, with Load on Resistor. It says nothing about how well the drawing or the transistor models match a real amp.
- **Against the manual's test voltages:** the preamp, tone controls and Variamp are close, 10 to 20 % off at most places. The fuzz gives 2.55 and 4.1 V where the manual has 2.5 and 5, with the waveforms of its photographs. The file lists the numbers.
- **Simplified:** the 361's six-transistor output stage is a unity buffer with 0.11 ohm, diode rail clamps and a rectified load on the sagging supply (keeping the differential pair, voltage amplifier, Miller cap and bootstrap in full), and the four preamp emitter followers that never clip are a gain and resistance. Against the full 16-transistor circuit that stays within 0.02 to 0.20 % ESR across clean, driven, Variamp, Speaker and Fuzz settings (0.3 to 1.3 dB worst 1/3-octave band when driven; clean THD drops from 0.6–0.9 % to 0.2–0.5 %, leaving one faint high-frequency band 4.3 dB off on Input Low).
- **Estimated:** all the transistors, for which no published models were found, the resistance of the Variamp's coil, how much the supply sags, and the speaker.
- **Left out:** the current limiter, which only matters in a short circuit, and the tuning fork.
- **Speaker** in **Load** is an estimate of the 361's 18 inch speaker. It gives 1.7 dB more at 30 Hz.
- It needs a cabinet after it and has not been compared with a real one.

## Bass 400

[This whole bass amp](pedals/Bass%20amps/Bass%20400/pedal.txt) is Mesa/Boogie's six-tube head, from [Mesa's own drawing](https://el34world.com/charts/Schematics/files/Mesa_boogie/Boogie_bass400.pdf) of 1985. It is not the later Bass 400+ with twelve output tubes. Into 4 ohm.

**Input** picks 1, 2 or Linked, as with a cable between the two; each has its own Volume and Bright. **EQ** puts the six-band graphic EQ in or takes it out, and its knobs boost to the right. **Tubes** changes the output tubes from 6550 to 6L6, which the drawing allows with the same bias.

With 6550s it gives 94 W at 2.7 % distortion and 206 W at 10 %. With 6L6s it gives 114 W at 2.9 %.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| As it starts | under 0.0001 % | 0.01 dB |
| Input 2, Volume 2 0.7, Bright 2 on, Bass shift off, Treble 0.8, Treble shift on, EQ out | 0.0006 % | 0.04 dB |
| Input on Linked, 6L6, both Volumes and Master 0.6, EQ in a V | under 0.0001 % | 0.02 dB |
| Volume 1 and Master full, Bright 1 on | 0.0008 % | 0.04 dB |
| Master 0.7, the EQ's knobs in turn full up and full down | under 0.0001 % | 0.03 dB |

The processor load is about 17 / 22 % (mono / stereo) as it starts, and 24 / 37 % with Input on Linked and everything full.

- The error is that of the solver, with Load on Resistor. It says nothing about how well the drawing or the tube models match a real amp.
- **Estimated, because the drawing does not say or cannot be read there:** the output transformer (1900 ohm, as a replacement for Mesa amps with six 6L6s), how much the supply sags, 1 Meg from the grid of each input tube to ground, the plate resistors of the driver (47k, for the drawing's 276 V), the Treble pot, three resistors around the EQ, and the tapers.
- **It minds the speaker a lot**, because its power amp has no feedback. **Speaker** in **Load** is the SVT's estimate of a closed 8x10 cabinet, and gives 11 dB more at 80 Hz and 7 dB more at 5 kHz.
- Three output tubes on each side play as one, so there is no difference between them.
- Left out: the effects loop, and the headphone and slave outputs.
- It needs a cabinet after it and has not been compared with a real one.

## 800RB

[This whole bass amp](pedals/Bass%20amps/800RB/pedal.txt) is Gallien-Krueger's solid state head, from [their service manual](https://el34world.com/charts/Schematics/files/Gallien_krueger/Gallien_krueger_800rb_sm1.pdf), with the drawings of November 1982. It has a four-band EQ, a crossover and **two power amps, 300 W into 4 ohm and 100 W into 8 ohm**, each with its own Master.

**Output** picks which power amp you hear: 300 W, 100 W or Both. **Biamp** sends the lows to the 300 W amp and the highs to the 100 W one, split at **Crossover**, from about 95 to 700 Hz. For the biamped sound set Output to Both; with one of the others you hear only the lows or only the highs. Boost level only acts with **Boost** on.

The 300 W amp gives 337 W at 8 % distortion and 495 W fully squared, the 100 W one 150 W at 5 % and 195 W squared.

| Setting | Error against ngspice | Worst 1/3-octave band |
|---|---|---|
| As it starts | under 0.0001 % | 0.01 dB |
| Boost, Contour and Hi-boost on, Boost level, Treble and Bass 0.8 | 0.0006 % | 0.02 dB |
| Output on 100 W, Volume 0.8, Lo-cut on, Lo-mid at 0, Hi-mid full | under 0.0001 % | 0.08 dB |
| Output on Both, Biamp on, Volume 0.7, Crossover 0.8 | under 0.0001 % | 0.1 dB |
| Output on Both, Volume, Boost and Bass full, -10 dB on | under 0.0001 % | 0.07 dB |

The processor load is about 15 / 23 % (mono / stereo) as it starts, 28 / 40 % with Output on Both and Biamp on, and 37 / 53 % with Volume and Boost full on top.

- The error is that of the solver, with Load on Resistor. It says nothing about how well the drawing or the transistor models match a real amp.
- **Against the manual's test procedures:** the levels through the preamp are within 2 dB, and all sixteen of its scope photographs have the right shape. They are about half as high at the same knob positions, because Volume's taper is a guess. The 300 W amp clips slightly at 36 V, as in the manual, and the 100 W one at 34 V instead of 28 to 32 V.
- **Simplified:** the output transistors and their drivers are a gain of 1 with a small resistance, clamps at the supplies and a rectified load on them. Against the full circuit that is an error of 0.001 to 0.05 % as it starts and up to 1.3 % clipping hard, with no 1/3-octave band more than 1.9 dB off. It leaves out some crossover distortion: 0.5 instead of 1.1 % at 3 W.
- **Estimated:** the transistors and op-amps, the tapers, how much the supplies sag, and the speakers. The resistors that feed the voltage amplifiers are 3.1k and 3k instead of 2.7k, which gives the resting voltages of the drawing.
- **Both** adds the voltages of the two amps, like two equal microphones in front of two equal cabinets.
- **It hardly minds the speaker:** Speaker changes no band by more than 0.5 dB.
- Left out: the current limiters, which made no difference with these loads, the effects loop and the direct outputs.
- It needs a cabinet after it and has not been compared with a real one.

## TTTSNB, whole and in two halves

N.E. Williams's TTTSNB (2021) is a Mark IIC+ lead channel with op-amps in place of tubes. **TTTSNB is both of its boards in one pedal**, the preamp into the EQ. TTTSNB Preamp and TTTSNB EQ are the same boards apart, to use one alone or put something between them. The preamp needs a cabinet after it.

| Pedal | Built from | Worst error against ngspice, three settings | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|---|
| TTTSNB | both guides below | 0.0012 % | 0.41 dB | about 17 / 25 % |
| TTTSNB Preamp | [Main PCB guide](https://kurtballou.com/docs/N.E.W.%20TTTSNB%20Main%20PCB%20Build%20guide.pdf) | 0.0002 % | 0.33 dB | about 6 / 10 % |
| TTTSNB EQ | [EQ PCB guide](https://kurtballou.com/docs/N.E.W.%20TTTSNB%20EQ%20PCB%20Build%20guide.pdf) | under 0.0001 % | 0.02 dB | about 8 / 12 % |

- **The EQ has two halves, each with its own switch.** EQF-1 has a low boost, a mid cut and a high boost whose frequencies move. Graphic has five fixed bands. In TTTSNB EQ both start flat, within 1 dB up to 15 kHz.
- **TTTSNB starts with the scooped curve a Mark is known for:** about 5 dB up in the bass and treble and 3 dB down around 700 Hz to 1 kHz. EQF-1 is on but does nothing until you turn it up.
- **Clockwise on Mid cuts.** Low and High only boost, Mid only cuts. In TTTSNB they are called Low boost, Mid cut and High boost.
- **The preamp starts hot since 2026-12-27:** T-Shift, B-Shift and C-Bright on, Volume 1 and Lead Drive at 0.7. A 30 mV note then comes out with 35 % distortion, before with 0.1 %. For the old sound turn those switches off, both knobs to 0.53 and Lead Volume to 0.24.
- **Lead Volume starts low**, 3 to 7 dB louder than the dry guitar. At full it gives over 4 V. Into one of the power amps here, turn it up; its Preamp switch at TTTSNB fits the whole pedal too.
- **The graphic bands are not where their names say.** The guide's part values put them near 100, 370, 700, 1500 and 4400 Hz, not 80, 240, 750, 2200 and 6600. Every resistor and capacitor was checked against the guide's parts list.
- **The A and C pots follow the 15 % curve**, as in [all pedals since 2026-12-27](#the-curve-of-the-log-pots). The guides give only the letter.
- **Estimated, because the guide does not say:** the colour of the preamp's clipping LEDs (red), and the voltage lost in the chip that makes the negative supply (0.4 V).
- The preamp's 0.33 dB and TTTSNB's 0.41 dB are at 16 kHz. Below 8 kHz both are under 0.1 dB.
- The loads were measured on a busy computer, in turns with some of the pedals above, and scaled to their figures.
- None has been compared with a built one.

## Kewpie Fuzz

[This Big Muff with three toggles](pedals/Fuzzes/Kewpie%20Fuzz/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/KewpieFuzz-PedalPCB.pdf), revised 12/29/23. Knobs, toggles and lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, all eight toggle positions and three knob settings | 0.0009 % |
| Worst 1/3-octave band | 0.06 dB |
| Load, mono / stereo | about 8 / 13 %, measured in turns with Muff-TS R4 and Percolator R1 on a busy computer and scaled to their figures |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not.

| Toggle | On, against Off with the knobs at their starting positions |
|---|---|
| Mode | the bass is clipped as hard as the treble: a chord comes out 3 dB quieter, and quiet notes are unchanged |
| Doping | fills in the dip in the mids: 5 dB more at 1 kHz, 1 dB less below 200 Hz |
| 1979 | more treble and bass into the clipping: on quiet notes 10 dB more at 2.5 kHz and 4 dB more at 60 Hz |

- **On and Off are our names.** The drawing only numbers the positions: Off is position 1, as drawn, and On is position 3. Which way up they sit on a built pedal is not known.
- **The transistors and diodes are typical models**, not measured parts. The 2N5088 is the one in Argus R1.
- It has not been compared with a built pedal.

## Desolate Fuzz

[This gated fuzz after Fairfield Circuitry's Unpleasant Surprise](pedals/Fuzzes/Desolate%20Fuzz/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/DesolateFuzz.pdf), revision 08.11.22. Knobs, toggles and lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, all eight toggle positions and three knob settings | 0.12 % |
| Worst 1/3-octave band | 0.30 dB |
| Load, mono / stereo | about 13 / 19 % as it starts, 16 / 21 % with Crush on, Gain open and Onset full |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not. The error is larger than the other fuzzes' because the second op-amp switches between its limits, and those edges fall between the engine's steps: at one setting with 0.07 %, half the step gave 0.01 %.

| Control | What it does, with the others at their starting positions |
|---|---|
| Onset | how far a note fades before it is cut off. A 200 Hz tone stops at 13 mV with it at 0.18, at 1 mV where it starts and at 0.3 mV fully up |
| Volume | as loud as the guitar at about 0.24 to 0.34 |
| Crush | On cuts notes off far sooner, at 28 mV instead of 1 mV. A chord is 2 dB quieter, and one a tenth as strong 15 dB quieter |
| Gain | Open is 5 dB quieter on a chord and cuts notes off at 4 mV instead of 1 mV |
| Treble | Cut takes off 4 dB at 1 kHz, 8 dB at 2 kHz and 19 dB at 8 kHz |

- **The names of the toggle positions are ours.** The drawing only numbers them: Off, Saturated and Cut are position 1, as drawn, and On, Open and Full are position 3. That Crush is the left toggle and Gain the middle one is read from the picture of the board.
- **The J201s decide where notes are cut off.** These are in the middle of the data sheet's range, -0.67 V and 0.45 mA. With one of -0.8 V and 0.77 mA instead, a riff with Crush on and Onset at 0.39 comes out 42 dB quieter, and a strong chord 12 dB, so built pedals will differ a lot.
- **Not modelled:** the current limit of the TL072's outputs, and what a real one does when its inputs come close to ground, as they do with Crush on. The zener is a fixed 5.1 V. With a zener model in ngspice instead, the difference was 0.2 % at most in the two settings tried.
- It has not been compared with a built pedal.

## Muffin Factory

[This Big Muff with a choice of transistors and clipping diodes and 20 DIP switches](pedals/Fuzzes/Muffin%20Factory/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/PedalPCB-MuffinFactory.pdf), revision 12.29.20. Knobs, toggles, levers and lamp are where its drill template has them. Which one is which, and which way is up, is from [PedalPCB's own faceplate](https://www.pedalpcb.com/product/muffin-factory/).

| | |
|---|---|
| Worst error against ngspice, ten settings, six of them with the toggles and levers thrown at random | 0.0001 % |
| Worst 1/3-octave band | 0.08 dB |
| Load, mono / stereo | about 11 / 16 % as it starts and with every lever on and Sustain full, 10 / 13 % with every toggle at Silicon |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not.

The toggles start as drawn: germanium transistors, LEDs in the first clipping stage, germanium diodes in the second, tone section on. All levers start at Off.

| Toggle | What it does, with the others as they start |
|---|---|
| Stage 1 Transistor | Silicon is 5 dB quieter on quiet notes and 3 dB on a chord, see below |
| Stage 2 Transistor | hardly any difference: Silicon has 1 dB more at 60 Hz |
| Stage 1 Clipping | hardly any difference at this Sustain: a chord is 0.5 dB quieter with Silicon |
| Stage 2 Clipping | a chord is 1.5 dB quieter with Silicon and 7 dB louder with Off |
| Tone Section | Bypass fills in the dip in the mids: 2 dB more at 1 kHz |

Each lever puts a second part beside the one on the board, so On is always the lower resistance or the larger capacitance. On quiet notes, with the rest as it starts:

| Lever | Input | Clip 1 | Clip 2 |
|---|---|---|---|
| Input | 3 dB more at 60 Hz, 9 dB at 1 kHz | 1 dB more at 60 Hz, 3 dB at 1 kHz | 2 dB more at 1 kHz, 5 dB at 8 kHz |
| Depth | 2 dB more at 60 Hz | 3 dB more at 60 Hz | 7 dB more at 60 Hz |
| Comp | 1 dB less | 3 dB less at 60 Hz, 1.5 dB at 1 kHz | 3 dB less at 60 Hz, 1 dB at 1 kHz |
| Range | 4 dB more at 60 Hz | nothing | nothing, but 6 dB less at 60 Hz on a chord with every lever on and Sustain full |
| Gain | 0.5 dB more | 5 dB more | 3 to 5 dB more |

| Tone lever | With Tone halfway |
|---|---|
| High R | 3 dB less at 60 Hz, 1.4 dB at 1 kHz |
| High C | 0.4 dB more at 60 Hz |
| Depth | 2 dB more at 60 Hz |
| Low R | 1.4 dB more up to 500 Hz |
| Low C | 7 dB less at 60 Hz, 2 dB at 500 Hz |

- **Turn on Clip 1 Comp with a silicon transistor in stage 1.** Without it the 1.3 megohm of R12 brings the base only to half a volt and the transistor gets about 9 microamps. With it, quiet notes are 4.5 dB louder. The germanium transistor's leakage does that job by itself, so there the same lever makes them quieter.
- **The names of the transistor positions are ours.** The maker's faceplate says Hi for the MPSA18, here Silicon, and Lo for the 106NU70, here Germanium.
- **The germanium transistors have the gain and leakage that the drawing asks for**: hFE 66 with 0.26 mA, and 54 with 0.39 mA. The rest of their model is estimated, and so is at what current and voltage those were measured. The drawing calls the germanium diodes only GE, and these are the 1N34A of Percolator R1. The other parts are typical models.
- **The first loud note settles the red LEDs.** They leak so little that the voltage beside them at rest depends on leaks that nobody knows, and ngspice was given the same as the engine. With a leak twenty times as large in ngspice, the difference was 0.04 %. With one a fifth as large it was 0.006 %, all of it before the LEDs had first conducted.
- It has not been compared with a built pedal.

## Flock

[This harmonizing fuzz](pedals/Fuzzes/Flock/pedal.txt) is read from PedalPCB's schematic. It turns the guitar into a square wave, and a phase-locked loop (CD4046) runs an oscillator at an exact multiple of its pitch. It follows one note at a time, so it is meant for single notes, not chords.

**Track's range, the glide and the drop are estimates.** No CD4046 has been measured with these parts. The oscillator is fitted to the curves in TI's data sheet, which cover its 100 nF capacitor but only an R1 from 10 k up. Here R1 is 1 to 11 k, so that part is carried on from the curves, and TI allows one chip to differ from another by 30 % at 10 V. A built pedal may need Track somewhere else and glide or drop faster or slower. The intervals are not estimates: once the loop has caught a note they are exact.

| | |
|---|---|
| The part without logic against ngspice, four settings | 0.05 to 0.17 % error, worst 1/3-octave band 0.09 dB |
| The loop with ideal supplies, against one solved from edge to edge | the pitch is right to 0.0002 %, the edges are 10 µs late |
| The oscillator against TI's curve, 10 k and 100 nF, at 15 / 10 / 5 V | 830 / 644 / 258 Hz, TI has 848 / 659 / 246 |
| Load, mono / stereo | about 8 / 13 % |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not.

| Harmony | Oct1 | Oct2 |
|---|---|---|
| 1 | an octave down | two octaves down |
| 2 | the guitar's note | an octave down |
| 3 | a fifth up | a fourth down |
| 4 | an octave up | the guitar's note |
| 5 | an octave and a major third up | a major third up |
| 6 | an octave and a fifth up | a fifth up |
| 7 | an octave and a flat minor seventh up | a flat minor seventh up |
| 8 | two octaves up | an octave up |
| 9 | two octaves and a second up | an octave and a second up |

| Knob | What it does |
|---|---|
| Base, Oct1, Oct2 | how much of the square wave and of the two harmonies |
| Track (estimate) | the highest note the loop can reach. Turning it up lowers it: with Harmony at 3 it is about 2600 Hz at 0, 1200 Hz at 0.3, where it starts, 900 Hz at 0.5 and 550 Hz fully up, once the loop has had a few seconds to get there. With Harmony at 9 it is a third of that, at 1 three times as much. Above it the harmony stays at its highest pitch, out of tune. Turned up, the drop is slower |
| Mod (estimate) | how the loop goes to a new note, and how it falls when you stop. Up to 0.05 it never settles and warbles around the note. Where it starts, 0.145, it glides for 0.1 to 0.3 s after a fifth. Turned up, it jumps instead of gliding, and above about 0.27 it gets a buzz at the guitar's pitch, strongest on low notes with Track low |
| Master | as loud as the guitar at about 0.15 |

- **To hear the drop**, play a note, let the harmony settle and mute the strings. With Track and Mod where they start, a harmony on E4 slides down for 0.8 s before it is below 40 Hz, on A3 for 0.6 s and on A2 for 0.3 s. Higher notes, a higher Harmony and Track further up make it longer. With Mod further up the pitch first falls at once, by an octave and more, and above about 0.35 a low note just stops. Base has no drop and goes silent with the guitar.
- **Off pitch on low notes comes from the string, not from Track.** The square wave rises once for every time the guitar's wave crosses the middle, and overtones make it cross two or three times in a cycle. The harmony then follows the octave, or the octave and a fifth. In our recordings a high note gave one rise in a cycle 74 % of the time and an open low E 15 %. The neck pickup and a clean, single note help most.
- **Turn Pickup on for this pedal.** Its input is only about 5 k, which takes much of the treble, and so of the overtones, from a guitar plugged straight in. An interface does not. With Pickup at Humbucker the high note above went from 74 to 93 %, and a riff kept to one steady octave 73 % of the time instead of 17 %.
- **What decides the estimates:** `VTO` and `KP`, the threshold and the gain of the transistor before R1, `SWING`, how far the capacitor charges in a period, and `RPIN`, 1 k, the resistance left with Track at 0, which is a guess. [cd4046/](cd4046/README.md) says how to measure them on a breadboard with a multimeter and the audio interface. To fit a built pedal instead, measure the highest pitch of Oct1 at a few settings of Track and change `RPIN` and `SWING` in `pedal.txt`.
- **The places of the controls are ours**, because we have no build document for it. So are the names of Harmony's positions, which the drawing calls A1 to A9.
- It has not been compared with a built pedal.

## Beatle Juice Fuzz

[This two-stage fuzz](pedals/Fuzzes/Beatle%20Juice%20Fuzz/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/BeatleJuiceFuzz-PedalPCB.pdf), revised 12/30/23. Knobs and lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, six knob settings | 0.0005 % |
| Worst 1/3-octave band | 0.15 dB, at 16 kHz. Below 8 kHz it is under 0.05 dB |
| Load, mono / stereo | about 7 / 11 %, measured in turns with Muff-TS R4 and Percolator R1 on a busy computer and scaled to their figures |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not.

| Knob | What it does |
|---|---|
| Bias | fully down it chokes the second stage: quiet notes nearly vanish and a chord comes out 4 dB quieter. From about 0.15 up it is subtle, under 1 dB on a chord |
| Tone | treble cut: fully down takes off 9 dB at 5 kHz and 2 dB at 1 kHz, and nothing below 200 Hz |

- **The transistors are typical BC547As.** The model is NXP's for the BC847A, the same gain grade in a smaller case. Across the gains that grade may have, 110 to 220, a chord comes out up to 0.6 dB quieter or 0.15 dB louder.
- **The OA200 diodes are fitted to three typical points from a 1965 data book.** With 1N4148s instead, a chord is 0.7 dB quieter.
- It has not been compared with a built pedal.

## Nein Fuzz

[This fuzz with three JFETs](pedals/Fuzzes/Nein%20Fuzz/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/NeinFuzz-PedalPCB.pdf), revised 11/15/26. Knobs and lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, six knob settings | 0.0002 % |
| Worst 1/3-octave band | 0.04 dB |
| Load, mono / stereo | about 10 / 13 % as it starts, measured in turns with Muff-TS R4 and Percolator R1 on a busy computer and scaled to their figures |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not.

| Knob | What it does |
|---|---|
| Input | how much of the guitar reaches the first stage. Fully down the pedal is nearly clean |
| Fuzz | how hard the last JFET is driven. It does not go down to silence |
| Bias | the voltage at the last JFET's drain, 7.7 V fully down and 0.2 V fully up. A chord is loudest from about 0.15 to 0.3. Fully down it is 10 dB quieter, and fully up 29 dB |
| Volume | as loud as the guitar at about 0.24, 4 dB louder where it starts, 0.28, and 9 dB louder at 0.39 |

- **The J201s are fitted to the readings printed on the schematic**, a model for each: the gate voltage at 5 µA and at 1.2 mA, and the current with gate and source joined. The models agree with them to 0.01 V and 0.01 mA. Their capacitances are estimates.
- **Another J201 in the last stage needs another Bias.** At the strong end of the data sheet, -1.5 V and 1 mA, a chord is 21 dB quieter where Bias starts, and 4 dB quieter with Bias at 0.15.
- It has not been compared with a built pedal.

## Protolith

[This CMOS distortion](pedals/Distortions/Protolith/pedal.txt) is read from [Aion FX's build document](https://aionfx.com/app/files/docs/protolith_documentation.pdf), version 1.0.1. It is their version of the Mad Professor Stone Grey Distortion: an op-amp with clipping diodes, then two inverters of a logic chip (CD4069UB) used as amplifiers. Knobs and lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, six knob settings | 0.0001 % |
| Worst 1/3-octave band | 0.16 dB, at 16 kHz with Drive and Volume full and Tone down. Below 8 kHz it is under 0.05 dB |
| Load, mono / stereo | about 9 / 14 % as it starts, measured in turns with Muff-TS R4 and Percolator R1 on a busy computer and scaled to their figures |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not. The models of the parts are the same in both, so this says nothing about them.

| Knob | What it does |
|---|---|
| Volume | as loud as the guitar at about 0.34, a little lower with Drive up |
| Drive | how much it distorts. At 0 a quiet note stays clean, and a loud one gets 12 % of harmonics. Fully up they get 17 and 26 % |
| Tone | the highs. Fully down takes off 6 dB at 4 kHz and 11 dB at 8 kHz, fully up adds 5 dB at 2 kHz and 6 dB from 4 kHz |

- **The inverters are an estimate.** Each is two transistors fitted to the typical curves in [TI's data sheet](https://www.ti.com/lit/ds/symlink/cd4069ub.pdf) for 5 and 10 V. The fit follows the supply current and the switching curve, but gives about a third less output current than the sheet's typical figure. It matters little here: transistors 1.5 times stronger or weaker change an octave band by 0.8 dB at most, and thresholds 0.3 V higher by 1.1 dB, most of it loudness.
- **The clippers are the two diodes of the parts list.** The drawing also has a place for two 2N5457 JFETs instead of them. Those are not included.
- **Left out:** the inverters' input capacitance and protection diodes, and how fast the op-amp's output can move. The protection diodes would not conduct with a guitar of 1.5 V peak, the most that was tried for them.
- It has not been compared with a built pedal.

## Bass Driver

[Tech 21's SansAmp Bass Driver DI](pedals/Boosts%20and%20overdrives/Bass%20Driver/pedal.txt), a bass preamp with a built-in cabinet filter, is read from [madbeanpedals' SludgeHammer document](https://madbeanpedals.com/projects/_folders/BassSeries/pdf/SludgeHammer24.pdf), 2024 edition. It needs no cabinet after it.

| | |
|---|---|
| Worst error against ngspice, five settings | 0.0005 % |
| Worst 1/3-octave band | 0.45 dB |
| Load, mono / stereo | about 8 / 11 %, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

ngspice read the same `pedal.txt`, so that does not check the typing. The parts and connections were compared with the drawing by eye.

| Control | What it does |
|---|---|
| Blend | from the clean bass to the amp sound, which has a deep dip at 800 Hz and little above 6 kHz |
| Presence | highs into the drive: up to 18 dB more at 3.2 kHz than at the middle |
| Drive | gain before the op-amps clip. Most of it is in the last fifth of the knob, as the document says of its board too. A 0.4 V bass note stays clean up to about 0.7 |
| Level | the volume. With the other knobs in the middle it is as loud as what goes in at about 0.9 |
| Bass, Treble | tone controls after the blend, so they also work on the clean bass |

- **R41 is 10 Ω**, as the document's notes advise, not the 47 Ω of its drawing. In the model that makes no difference, because the op-amps there draw no supply current.
- **The balanced output is left out.** It carries the same signal.
- It has not been compared with a built pedal or an original.

## B3K

[The Darkglass Microtubes B3K](pedals/Distortions/B3K/pedal.txt), a bass overdrive with a clean blend, is read from [Aion FX's Maelstrom document](https://aionfx.com/app/files/docs/maelstrom_documentation.pdf), version 1.1.0, with the B3K's values from its parts list. The board's extra Era knob is left out: turned down it is a plain wire, as in the B3K.

| | |
|---|---|
| Worst error against ngspice, five settings | 0.0005 % |
| Worst 1/3-octave band | 0.31 dB |
| Load, mono / stereo | about 16 / 18 %, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

ngspice read the same `pedal.txt`, so that does not check the typing. The parts and connections were compared with the drawing by eye.

| Control | What it does |
|---|---|
| Level | the volume of the overdriven side only. With Blend fully up it is as loud as what goes in at about 0.7 |
| Drive | how hard the CMOS inverter is driven |
| Blend | from the clean bass to the overdrive |
| Attack | treble into the overdrive: at 6.4 kHz Boost has 7 dB more than Flat, Cut 6 dB less |
| Grunt | bass into the overdrive: at 100 Hz Raw has 15 dB more than Thin, Fat 26 dB more. With much Drive it all clips and the differences shrink |

- **The J201s are in the middle of their data sheet's range**, which is wide. Ones near its ends change the start setting's overdrive by up to 1.7 dB in any 1/3 octave.
- The inverter is the CD4049UB of the [Insurgent](#insurgent), fitted to the curves in TI's data sheet.
- **The places of the controls are ours**, on the Maelstrom's rows of holes. The names of Grunt's positions are PedalPCB's, for its copy of the pedal.
- It has not been compared with a built pedal or an original.

## Blender

[This octave fuzz of the Fender Blender kind](pedals/Fuzzes/Blender/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/Blender.pdf), revision 12.25.17. Knobs, footswitches and the main lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, both Boost positions and five knob settings | 0.003 % |
| Worst 1/3-octave band | 0.13 dB |
| Load, mono / stereo | about 17 / 26 %, measured in turns with Muff-TS R4 and Percolator R1 on a busy computer and scaled to their figures |

ngspice read the same `pedal.txt`, so that does not check the typing. The part values were compared with the document's parts list by a script, and the connections with a second reading of the drawing, net by net.

| Control | What it does |
|---|---|
| Sustain | how hard the octave and the fuzz are driven. It does not go down to silence |
| Tone | bass to treble around a deep dip in the mids |
| Blend | clean on the left, fuzz on the right. It starts at full fuzz |
| Boost | fills in the dip by letting sound past Tone: up to 19 dB more around 400 to 500 Hz, half a dB more at 10 kHz. Level sets both |

- **Boost is a toggle here.** On the pedal it is a second footswitch with a lamp of its own.
- **Which way Boost works is an inference.** The drawing only numbers the switch's three pads. That the lamp means sound past Tone comes from the wiring diagram and the picture of the board, where one of the three traces can be followed.
- **The transistors and diodes are typical models**, not measured parts. The 2N5088 is the one in Argus R1, and the germanium 1N34A the one in Percolator R1. Real 1N34As vary a lot, and both the octave and the clipping depend on them.
- It has not been compared with a built pedal.

## Brassmaster

[The Bass Brassmaster](pedals/Fuzzes/Brassmaster/pedal.txt), a fuzz for bass with an octave and a clean blend, is read from [Madbean's BoomBoom24 document](https://madbeanpedals.com/projects/_folders/BassSeries/pdf/BoomBoom24.pdf) of November 20, 2024. Knobs, toggles and lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, four settings | 0.0001 % |
| Worst 1/3-octave band | 0.26 dB |
| Resting voltages against those in the document, at 9.42 V | within 7 % |
| Load, mono / stereo | about 20 / 26 %, measured in turns with Muff-TS R4 and Percolator R1 on a busy computer and scaled to their figures |

ngspice read the same `pedal.txt`, so that does not check the typing. The parts and connections were compared with the drawing one by one.

| Control | What it does |
|---|---|
| Volume | as loud as what goes in at about 0.6 |
| Brass | how much of the fuzz is mixed in |
| Bass | how much of the clean bass is mixed in |
| Sense | how hard the fuzz is driven |
| Harmonic | 1 lets the fuzz past the notch filter too, so more of the played note is left. 2 sends it through the filter alone |
| Brass EQ | 1 brings out the mids around 500 to 700 Hz, 2 scoops them. With Harmonic at 2 the scoop is also 9 dB quieter |

- **The transformer's inductance is an estimate**, and it decides how much low end the fuzz has. The [data sheet of the 42TM018](https://static.chipdip.ru/lib/561/DOC012561984.pdf) gives turns, winding resistances and 3 dB of loss at 300 Hz, so the model has the least inductance that keeps that promise. With twice as much, the start setting has up to 5 dB more at 50 Hz. With half, it has up to 5 dB less around 300 Hz.
- **The transistor gains are fitted** to the voltages in the document. No model of the 2N3392 or the 2N5308 was found. A gain of 100 instead of 150 takes up to 6 dB off at 50 Hz; the 2N5308's gain hardly matters.
- The document does not say where its toggles stood when the voltages were measured. They fit Harmonic 1 and Brass EQ 2.
- The transformer's core does not saturate in the model.
- It has not been compared with a built pedal or an original.

## Woolly Mammoth

[Z.Vex's bass fuzz](pedals/Fuzzes/Woolly%20Mammoth/pedal.txt), two silicon transistors in a loop, is read from [PCB Guitar Mania's Hairy Elephant document](https://pcbguitarmania.com/wp-content/uploads/2020/12/Hairy-Elephant-Building-docs.pdf) of 2021 and compared with [Aion FX's Penumbra](https://aionfx.com/app/files/docs/penumbra_documentation.pdf), the same circuit with slightly different values. Both are clones: no drawing by Z.Vex was found.

| | |
|---|---|
| Worst error against ngspice, four settings | 0.003 % |
| Worst 1/3-octave band | 0.11 dB |
| Load, mono / stereo | about 7 / 7 %, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

ngspice read the same `pedal.txt`, so that does not check the typing. The parts and connections were compared with the drawing by eye.

| Knob | What it does |
|---|---|
| Output | the volume. Where it starts, a bass comes out 4 dB louder than it went in, fully up about 22 dB louder |
| EQ | from dark to bright: 26 dB at 6 kHz against 2 dB at 100 Hz |
| Pinch | how narrow the pulses of the square wave are. Up it gets thinner and more nasal, lets go of notes sooner and gates between them |
| Wool | how much fuzz. Nearly all of it comes in the last third of the turn, as the drawing's log pot is wired |

- **Which way Pinch turns differs between drawings.** Here it is as in the Hairy Elephant, which fits [Z.Vex's manual for the Woolly Mammoth 7](https://www.zikinf.com/manuels/zvex-woolly-mammoth-7-manuel-utilisateur-en-56200.pdf): clockwise is more clipped, more nasal and gates more. Aion has it the other way round.
- **Against a built one:** [Tagboard Effects gives voltages](https://tagboardeffects.blogspot.com/2011/02/zvex-woolly-mammoth-vero.html) at 9.33 V with every knob up, on a layout whose builders found Pinch reversed. With Pinch down here, the second transistor's collector has 2.4 V (2.3 measured) and its emitter 0.77 V (0.88), the first one's base 0.62 V (0.58) and its collector 1.4 V (1.2).
- **Put it first after the guitar, and turn on Pickup** under Show the guitar. Its input loads a pickup heavily: with Humbucker chosen it loses 15 dB at 1 kHz and 30 dB from 2.5 to 4 kHz.
- **When Pinch starts to gate depends on the transistors.** Their gain is that of the usual 2N3904 model, about 400. With 200 the sound changes by 2 dB at most where it starts, but with Pinch at half the notes die away much sooner.
- It has not been compared with a recording of an original.

## FZ-2

[The Hyper Fuzz of 1993](pedals/Fuzzes/FZ-2/pedal.txt) as Boss built it, read from [Aion FX's Hypercube document](https://aionfx.com/app/files/docs/hypercube_documentation.pdf), version 1.0.0. People also use this circuit for the Behringer SF300, whose own schematic is not to be found.

| | |
|---|---|
| Worst error against ngspice, all three modes, six knob settings | 0.003 % |
| Worst 1/3-octave band | 0.16 dB |
| Load, mono / stereo | about 18 / 26 % in the fuzz modes, 8 / 10 % in Boost, on a busy computer |

ngspice read the same `pedal.txt`, so that does not check the typing. In both fuzz modes the parts and connections were compared by a script with a netlist typed separately for `Hyper-Fuzz-v1` in PCBstuff. That one has no Boost, so Boost's wiring was only read once.

| Control | What it does |
|---|---|
| Mode | Fuzz I is flat, Fuzz II has scooped mids, Boost leaves the octave and the clipping out |
| Gain | how hard the fuzz is driven. In Boost it is the only volume: 8 dB at the bottom, 16 where it starts, 30 at the top |
| Bass, Treble | up to 10 dB either way at 100 Hz, and 11 dB from 6 kHz up |
| Level | the volume in the fuzz modes. It does nothing in Boost, as on the original |
| Balance | not on the pedal. It moves one resistor by 10 % either way, for the tolerance of the parts around the octave. It is heard on quiet notes and as notes die away: how much of the played note is left beside the octave |

**Against a real SF300.** [heartfx.net measured one](https://heartfx.net/sf300.html) with a 640 Hz tone, read here from its tables:

| | Difference |
|---|---|
| Boost, Gain at 0, 0.39 and 1, four levels | 1.4 dB at most, distortion 32 % where 31 was measured, and 45 % for 44 |
| Fuzz I / II, played note, Balance in the middle | 5.1 / 5.3 dB on average |
| the same, Balance at 0.55, which is 1 % more on that resistor | 2.0 / 2.8 dB on average |
| Fuzz I / II, tone at small signals | 1.2 dB on average |

- **So the two are close, but this does not prove them the same.** It is one unit with its knobs set by eye, and the page does not say where Level stood. The fuzz figures leave out one overall level for each mode, 16 to 17 dB. That is about what Level takes off when it stands near the middle.
- **[A checklist and a test file](recordings/SF300/README.md) for recording an SF300** are ready, for a comparison that can tell more.
- **How Level is taken out in Boost is a guess.** The document says that it is, not how. Here the output is then taken from the top of the knob.
- **The transistors are typical models** of the types Boss used, not measured parts. The document gives the gain of one FZ-2's octave pair, 289 and 231, but not which is which.
- **Left out:** the buffered bypass, and in each fuzz mode the op-amp that only the other mode uses. That changes nothing that can be measured in the mode that is playing.

## Fuzz Face

[The Fuzz Face of the sixties](pedals/Fuzzes/Fuzz%20Face/pedal.txt), with two germanium transistors, from [Fuzz Central's schematic](https://fuzzcentral.ssguitar.com/fuzzface.php).

| | |
|---|---|
| Worst error against ngspice, three knob settings | 0.0005 % |
| Worst 1/3-octave band | 0.02 dB |
| Load, mono / stereo | about 5 / 6 %, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

| Knob | What it does |
|---|---|
| Volume | as loud as the guitar at about 0.7, and 9 dB louder fully up |
| Fuzz | made to be played fully up. Fully down a chord is 7 dB quieter and still distorted |

- **Choose your pickup under Pickup, or play it through a buffer on purpose.** The pedal loads the guitar so much that without the setting a third of an octave can be 8 dB off.
- **The transistors are estimates.** The schematic names NKT275, AC128 or SFT363E but not how much they amplify or leak, and that differs from one to the next. These amplify 70 and 120 times and leak 60 and 100 µA, a pair a builder would pick.
- ngspice read the same `pedal.txt`, so a slip in typing it would not have shown. The same goes for the Big Muffs, the Fuzz Factory, the BF-2, the Uni-Vibe and the Mu-Tron III.
- It has not been compared with a built pedal.

## Big Muffs

Three versions, each from Kit Rae's drawings: the [Triangle](pedals/Fuzzes/Big%20Muff%20Triangle/pedal.txt) of about 1971 ([drawing](https://www.bigmuffpage.com/images/schematics/Kits_V1_Big_Muff_67_No_1_schematic.jpg)), the violet [Ram's Head](pedals/Fuzzes/Big%20Muff%20Ram's%20Head/pedal.txt) of 1973 ([drawing](https://www.bigmuffpage.com/images/schematics/KR_1973_V2_Violet_Schematic_1st_version.jpg)) and the [Green Russian](pedals/Fuzzes/Big%20Muff%20Green%20Russian/pedal.txt) of the nineties ([drawing](https://www.bigmuffpage.com/images/schematics/V7BMP_Schematic_GreenCivilWar_TallFontRussian.jpg)).

| Pedal | Worst error against ngspice, three knob settings | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| Triangle | 0.0001 % | 0.05 dB | about 7 / 10 % |
| Ram's Head | 0.0001 % | 0.05 dB | about 7 / 11 % |
| Green Russian | 0.0001 % | 0.05 dB | about 6 / 10 % |

- **The Triangle and the Ram's Head sound nearly alike with these parts:** within 0.5 dB in level and treble on a chord at every knob position tried except Sustain fully down. Big Muffs varied from one to the next, so two real ones can differ more.
- **The Green Russian is darker**, with 2.5 dB less above 2 kHz at the starting positions, and has less gain.
- **Sustain** at 0.25 is already close to full distortion. **Tone** fully down is 5 dB louder than in the middle. **Volume** is as loud as the guitar at about 0.2.
- **The transistors are partly estimates.** Those of the Ram's Head amplify as the four in a Big Muff of 1973 measured, 161 to 204 times, and the Triangle's 180 times. The Russian's carry no name; 500 times is typical of the 2N5089 that Kit Rae gives as an equivalent.
- None has been compared with a built pedal.

## Fuzz Factory

[ZVEX's Fuzz Factory](pedals/Fuzzes/Fuzz%20Factory/pedal.txt) from [M. Chittum's drawing](http://solgrind.files.wordpress.com/2008/02/zvex-fuzzfactory-rev1-1.gif), squeals included.

| | |
|---|---|
| Worst error against ngspice, four knob settings, two of them squealing | 0.05 % |
| Worst 1/3-octave band | 0.7 dB, on hard picking at the starting positions; 0.15 dB at the others |
| Squealing with nothing played, 12 settings | pitch within 3 Hz, level within 1.2 %, octave bands within 0.2 dB |
| Load, mono / stereo | about 7 / 13 %, squealing 7 / 15 %, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

| Knob | What it does |
|---|---|
| Volume | as loud as the guitar at about 0.05, 6 dB louder at 0.09, where it starts, and already 16 dB louder at 0.3 |
| Gate | right stops squeals and cuts notes off |
| Comp | right takes the attack away. Fully right the sound gets thin and 9 dB quieter |
| Drive | the amount of fuzz. It also sets whether a squeal is a growl or a whistle |
| Stab | right is stable. Turning it down makes it squeal, and moves the pitch |

It squeals by itself at these pitches with Drive fully up, Comp at 0.2 and nothing played:

| Gate | Stab 1 | Stab 0.9 | Stab 0.7 | Stab 0.4 | Stab 0 |
|---|---|---|---|---|---|
| 0 | silent | 75 Hz | 49 Hz | 43 Hz | 42 Hz |
| 0.3 | silent | 103 Hz | 66 Hz | 58 Hz | 57 Hz |
| 0.6 | silent | 170 Hz | 114 Hz | 102 Hz | 104 Hz |
| 0.8 | silent | 274 Hz | 207 Hz | 202 Hz | 223 Hz |
| 1 | silent | silent | silent | silent | silent |

With Drive at 0.5 and Gate at 0 it whistles instead, from 2 kHz at Stab 0.7 down to 630 Hz at 0.

- **A real one squeals at other settings and pitches.** The drawing does not say how much the germanium transistors amplify and leak, or their capacitances, and all three decide it. Here they amplify 90 and 120 times and leak 100 µA. What the knobs do agrees with [ZVEX's manual](https://www.zvex.com/s/FuzzFactory2020Instructions.pdf).
- **Two runs of a squeal drift apart**, as they would with two real pedals. So pitch, level and spectrum were compared there, not sample by sample over a long time.
- **Not modelled:** noise, which in a real one can set off a squeal, drift with temperature, and a weak battery.
- **Choose your pickup under Pickup.** Without it a third of an octave can be 7 dB off, and the guitar's Volume does not change the squeal.
- It has not been compared with a built pedal.

## Special Porpoise

[This fuzz that oscillates by itself](pedals/Fuzzes/Special%20Porpoise/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/SpecialPorpoise-PedalPCB.pdf), revised 4/14/24. Knobs and lamp are where its drill template has them. A germanium and a silicon transistor share an emitter, and their loop pulses, growls or whistles at most settings.

| | |
|---|---|
| Worst error against ngspice where it is silent, five knob settings | 0.0001 % |
| Worst 1/3-octave band there | 0.02 dB |
| Oscillating, seven settings | pulses within 1 %, whistles 0.2 to 1.1 % sharp and within 0.2 % with 2x, level within 2.5 %, octave bands within 0.8 dB |
| Load, mono / stereo | about 8 / 10 % as it starts, about 20 / 30 % when it whistles, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

ngspice read a netlist typed separately from the drawing at the silent settings, so a slip in typing would have shown. A misread drawing would not. For the oscillation it read `pedal.txt`.

| Knob | What it does |
|---|---|
| Gravity | from pulses to a whistle, and lower in pitch the further it is up |
| Time | lets lows through to the loop. Up, it pulses faster, and with Gravity up the whistle breaks into a growl |
| Space | the silicon transistor's bias. Up, the pulses are slower |
| Volume | as loud as the guitar at about 0.66, 3 dB louder where it starts, 0.73, and 11 dB louder fully up |

With nothing played and Space at 0.5 it does this:

| Gravity | Time 0 | Time 0.39 | Time 0.61 | Time 1 |
|---|---|---|---|---|
| 0 | silent | 8 pulses a second | 10 pulses a second | 19 pulses a second |
| 0.15 | a 6.2 kHz whistle, 2.5 pulses a second | 6 kHz, 3 pulses | 6 kHz, 3.7 pulses | growl, 23 Hz |
| 0.5 | whistle, 4.9 kHz | 4.4 kHz, 2.6 pulses | 3.9 kHz, 13 pulses | growl, 123 Hz |
| 1 | whistle, 3.2 kHz | growl, 25 Hz | growl, 148 Hz | growl, 90 Hz |

- **For tremolo play softly, with Gravity at 0 and Time from 0.39 to 0.61.** A held note of 10 mV is chopped by 14 dB. One of 30 mV nearly or fully stops the pulses, and they come back as it dies away. With Gravity at 0.15 it takes about 100 mV to stop them. The guitar's volume knob therefore works as a tremolo control.
- **A real one does the same things at other settings and pitches.** The document does not say how much the germanium transistor amplifies and leaks, its capacitances, or which germanium diode is used. Here it amplifies 50 times. Between 25 and 120 times the slow pulses at Gravity 0 and Time 0.61 go from 11 to 9.7 a second, the growl with both fully up from 79 to 97 Hz, and the whistle with Gravity alone up from 2.5 to 3.8 kHz.
- **Choose your pickup under Pickup.** With one the whistles drop to about 1 to 1.4 kHz.
- **Some growls are irregular**, as at Gravity 0.75 and Time 0.61. There it growls at 73 Hz against ngspice's 79, and each gives between 73 and 85 Hz as its time step changes.
- **On the edge of whistling the error is larger**: 3 % at Gravity 0.05 with Time and Space down. It is silent there by itself, but the attack of a note sets off a short whistle, and that is where the two differ.
- **Two runs drift apart**, as with the Fuzz Factory, so the oscillation was not compared sample by sample.
- **Not modelled:** noise, drift with temperature, and a weak battery.
- It has not been compared with a built pedal.

## Pyrocumulus Fuzz

[This Big Muff with a bass and a treble knob in place of the tone control](pedals/Fuzzes/Pyrocumulus%20Fuzz/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/Pyrocumulus-PedalPCB.pdf), revised 1/16/22. Knobs and lamp are where its drill template has them.

| | |
|---|---|
| Worst error against ngspice, five knob settings | 0.00006 % |
| Worst 1/3-octave band | 0.11 dB |
| Load, mono / stereo | about 8 / 13 %, measured in turns with Muff-TS R4 and Percolator R1 |

ngspice read a netlist typed separately from the drawing, not `pedal.txt`, so a slip in typing would have shown. A misread drawing would not.

| Knob | What it does |
|---|---|
| Sustain | how hard the clipping is driven. A chord changes by only 8 dB from one end to the other, because it is clipped nearly everywhere |
| Treble | on quiet notes 7 dB up or 10 dB down at 5 kHz, and 1 dB at most from 700 Hz to 1 kHz |
| Bass | on quiet notes 9 dB up or 12 dB down at 100 Hz, and hardly anything above 1 kHz. Fully up, a chord is 9 dB louder |
| Volume | as loud as the guitar at a little over 0.5, 1.4 dB louder where it starts, 0.6, and 14.5 dB louder fully up |

- **The second transistor rests nearly fully on**, with 1.2 V at its collector where the first and third have 4.4 V. The schematic gives it no resistor from base to ground, unlike those two, and it is modelled as drawn.
- **The transistors and diodes are typical models**, not measured parts. The BC549C is the BC847C of our own designs, the same type in another case. With one that amplifies 420 or 800 times in place of 600, the level changes by 0.2 dB and no 1/3-octave band by more than 0.6 dB.
- It has not been compared with a built pedal.

## War Scythe, Squidward, Scythe and Ungula

[The War Scythe](pedals/Fuzzes/War%20Scythe/pedal.txt) is three pedals in one box, read from [PedalPCB's build document](https://docs.pedalpcb.com/project/WarScythe.pdf), revised 06.07.19. The guitar goes through [Scythe](pedals/Fuzzes/Scythe/pedal.txt), a fuzz with a silicon and a germanium transistor, then [Squidward](pedals/Fuzzes/Squidward/pedal.txt), an octave up, then [Ungula](pedals/Fuzzes/Ungula/pedal.txt), a Big Muff with two germanium transistors. Each has its own switch, and only Ungula is on at the start. Each is also a pedal of its own.

The War Scythe's knobs, switches and lamp are where its drill template has them. Its three footswitches are drawn as toggles, and the footswitch in the middle at the top turns the whole pedal on and off. The faces of the other three are laid out here.

| | Worst error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|
| Squidward | below 0.000001 % | 0.02 dB | about 5 / 8 % |
| Scythe, four knob settings | 0.0009 % | 0.06 dB | about 6 / 7 % |
| Ungula, four knob settings | 0.001 % | 0.10 dB | about 8 / 11 % |
| War Scythe, six settings | 0.02 %, and 0.3 % with all three on nearly full up | 0.07 dB | about 8 / 12 % as it starts, 31 / 51 % with all three on, 51 / 92 % with those fully up |

The loads were measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures. ngspice also read netlists typed separately from the drawing, so a slip in typing would have shown. A misread drawing would not.

| Knob | What it does |
|---|---|
| Scythe Fuzz | hardly changes a chord: 3 dB from one end to the other, with less treble at 0. Notes a hundred times quieter gain 20 dB |
| Scythe Tone | thinner at 0, with 6 dB less at 60 Hz, and fuller at 1, with 5 dB more |
| Scythe Level | as loud as the guitar at about 0.27, 6 dB louder where it starts, 0.38, and 24 dB louder fully up |
| Ungula Fuzz | the same: 2.5 dB on a chord, 22 dB on notes a hundred times quieter |
| Ungula Tone | at 0 up to 5 dB more below 1 kHz and 9 dB less at 8 kHz, at 1 up to 10 dB less bass and 4 dB more at 2 kHz |
| Ungula Shift | the mids: up to 3 dB more from 1 to 2 kHz at 0, 11 dB less at 2 kHz and 12 dB less at 4 kHz fully up |
| Ungula Level | as loud as the guitar at 0.25, 5 dB louder where it starts, 0.35, and 26 dB louder fully up |

- **Each circuit has its own supply here, unlike in the drawing**, where all three share one diode and one 100 µF capacitor. With those shared, what Ungula draws gets back into the first circuit, and Scythe into Ungula whistles by itself with both Fuzz knobs and Scythe Level near full. With a diode and capacitor each, all four combinations of two or three circuits are silent between notes, at each of 240 settings tried. ngspice agrees on both.
- **A real one can whistle**, then, and how soon depends on its germanium transistors.
- **Squidward has no knobs.** The octave of a plain 220 Hz tone comes out over 20 times as strong as the note itself. A chord comes out 4 dB louder than it went in, and notes a hundred times quieter are 17 dB weaker, so they die away sooner.
- **The order is that of the real pedal as the owner of this project knows it.** The document does not say it. Its board picture seems to show Scythe feeding Ungula directly.
- **The germanium transistors are estimates.** Scythe's AC176 is biased by nothing but its own leakage, so that is set to put its collector near half the supply, as a picked one would. A gain of 60 to 220 or a leakage of 0.7 to 10 µA changes the level by up to 0.7 dB and a 1/3-octave band by up to 3.6 dB. Ungula's 2N1308s amplify 100 times and leak 0.6 µA, which puts their collectors at 2.5 V. Builders of the similar Hoof aim for 2.5 to 3.5 V. A gain of 70 to 250 changes its level by up to 3 dB, and single 1/3-octave bands by up to 12 dB.
- **A circuit that is off is left out**, its supply with it. The real one grounds its input and leaves it powered.
- They have not been compared with a built pedal.

## Insurgent

[This octave fuzz made of logic chips](pedals/Fuzzes/Insurgent/pedal.txt) is read from [PedalPCB's build document](https://docs.pedalpcb.com/project/Insurgent-PedalPCB.pdf), revised 12/18/23. Knobs, toggle and lamp are where its drill template has them. Three CMOS inverters turn the guitar into a square wave. That switches an oscillator on and off, and the oscillator is what you hear.

| | |
|---|---|
| Error against ngspice, a chord and one a tenth as loud, five settings of Flux | 1.3 to 3 %, 9 % at Flux 0.95: edges that differ by microseconds |
| Level | within 0.7 % |
| Worst 1/3-octave band | 0.9 dB |
| Load, mono / stereo | about 22 / 32 % as it starts, about 34 / 67 % with Flux fully up, measured in turns with Muff-TS R4 and Percolator R1 on a busy computer and scaled to their figures |

ngspice read `pedal.txt`, so a misread drawing or a slip in typing would not have shown.

| Control | What it does |
|---|---|
| Flux | the oscillator's pitch: 245 Hz at 0, 490 Hz at 0.5, 970 Hz at 0.75, 2.4 kHz at 0.9, 4.5 kHz at 0.95, 10 kHz at 0.98 and above hearing fully up |
| Octave | Down halves the number of pulses |
| Volume | as loud as the guitar at a little over 0.18, 2 dB louder where it starts, 0.2, and 33 dB louder fully up, with peaks of 9 V. Turn Out down there |

- **Each cycle of the guitar starts the oscillator afresh**, so its pitch follows the note in steps, along the overtones. An open A string gives 1 pulse a cycle with Flux at 0, 2 at 0.5, 5 at 0.75 and 11 at 0.9. Where the oscillator is slower than the note there is 1 pulse a cycle, a plain square wave.
- **Down is an octave below the guitar only with an odd number of pulses a cycle.** With an even number the pattern repeats at the guitar's own pitch.
- **It is on or off.** The inverters amplify so much that 1 mV at 440 Hz sets it off, 3 mV at 220 Hz and 22 mV at 82 Hz. It is as loud with a soft note as with a hard one, and falls silent when the note has died away.
- **Not modelled: noise.** With so much gain, hiss and hum may well set off a real one between notes.
- **A real one is tuned differently.** The pitch depends on two thresholds of the CD4093, and chips differ a lot in them. Taken at 55 and 43 % of the supply instead of 59 and 39, the pitch at Flux 0 is 410 Hz, and 150 Hz at 65 and 33 %.
- **The inverters and the gate's output are fitted to the typical curves in TI's data sheets.** The inverters' switching voltages agree to 0.13 V, their currents mostly to 25 %.
- **One capacitor was added at the output.** The pedal has none, and up to 8.7 V of direct voltage stand there. The added one stands for the input of the next pedal or amp.
- **With Flux above 0.98 the oscillator is too fast for the engine's steps.** Its pitch is off there, but above hearing. In Down the tones above 8 kHz are then up to 6 dB off.
- It has not been compared with a built pedal.

## BF-2

[The BF-2 flanger of 1980](pedals/Modulation/BF-2/pedal.txt), from the schematic of [madbean's Fraudhacker](https://www.madbeanpedals.com/projects/_folders/FilterMod/pdf/Fraudhacker24.pdf), a copy of it. That one switches with a relay, so the Boss's electronic switch and the buffer behind it are missing.

| | |
|---|---|
| Sound path round a fixed delay, worst error against ngspice, three settings of Res | 0.0001 % |
| Worst 1/3-octave band | 0.06 dB |
| Sweep, the current that drives the clock, three settings | same lowest, highest and time per sweep within 0.1 % |
| Load, mono / stereo | about 15 / 22 % |

| Knob | What it does |
|---|---|
| Manual | the delay when Depth is down: 10.2 ms at 0, 2.1 ms in the middle, 1 ms fully up |
| Depth | how far the sweep moves it. Fully up Manual does nothing, and a slow sweep goes from 0.9 to 10.3 ms |
| Rate | one sweep in about 13 s fully down, 1.6 s at 0.61, 0.09 s fully up. Fast sweeps move the delay less |
| Res | feedback. Fully up it rings but does not whistle by itself |

- **The clock is simplified.** The chip's delay follows the current that drives its MN3102 clock, without the oscillator itself. The longest delay is set as madbean's instructions set the trimmer, a 50 kHz clock with all knobs down.
- **The shortest delay, 1 ms, is set to a [published figure](https://www.effectsdatabase.com/model/boss/compact/bf2)**, which gives 1 to 13 ms. The 13 ms is not reached: the trimmer's setting gives 10.2 ms.
- **The trimmer for Res is set just short of whistling**, at 9k of its 22k.
- **The MN3207's own distortion and treble loss** come from the data sheets of its copies, the [V3207](https://studylib.net/doc/18495714/v3207-1024-stage-low-noise-bbd-analog-delay-line) and V3208, because Panasonic's was not found. Below 2.6 ms it runs above the clock they allow.
- **Not modelled:** the chip's noise and clock whine.
- It has not been compared with a built pedal.

## OC-2

[Boss's OC-2 Octave](pedals/Modulation/OC-2/pedal.txt) adds one and two octaves below the note. It is read from [Stellan Lehrberg's drawing](https://thermionic-studios.com/wiki/index.php?title=OC-2), [PedalPCB's Ocelot Octaver](https://docs.pedalpcb.com/project/Ocelot-PedalPCB.pdf), a clone of it, and a third drawing in [this service document](https://www.manualslib.com/manual/2226045/Boss-Oc-2.html), which also lists the parts Boss used. It follows one note at a time, so it is meant for single notes, not chords.

Two comparators find the top and the bottom of each period, and flip-flops halve that. A JFET then turns the polarity of the note itself over on every second period, so the octaves follow how loud you play.

| | |
|---|---|
| Direct alone against ngspice, two settings | 0.001 to 0.003 % error, worst 1/3-octave band 0.16 dB |
| The octaves against ngspice, switched by a fixed pulse in both | 0.004 % error, worst band 0.1 dB |
| The comparators against ngspice, 0.6 s of guitar | the same 68 and 72 pulses, at most 0.17 ms apart |
| Load, mono / stereo | about 24 / 36 %, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

ngspice cannot run the flip-flops. With Direct alone they stand still there, and what they change in the supply is most of that error. It read the same `pedal.txt`, so none of this checks the typing. The parts and connections were compared with the drawings by eye.

| Knob | What it does |
|---|---|
| Oct 2 | two octaves down. Fully up and alone it is about as loud as the guitar |
| Oct 1 | one octave down. Fully up and alone it is 3 dB louder than the guitar |
| Direct | the note itself, without distortion at normal level. Fully up it is 3 dB louder than the guitar |

- **It follows a plucked string.** With calculated strings from 32 to 294 Hz, 95 to 100 % of Oct 1's sound was an octave down. It loses the octave on low notes whose overtones are about as strong as the note or stronger, because the detectors forget a peak within about 10 ms. That is in the drawings.
- **Where the drawings differ:** Lehrberg's has one comparator the wrong way round and a flip-flop held still by its set pin. Both are corrected from the other two and from PedalPCB's note on the CD4027.
- **When the polarity turns is a choice.** Here it is at the bottom of the note, as in the Ocelot, where the germanium diodes hold the note near zero, so there is no jump. The other two drawings have it at the top. That changes single bands of the octaves by up to 5 dB.
- **C7 is 220 pF**, as in the two drawings of the original. The Ocelot has 470 pF, which takes up to 10 dB from Oct 1 around 500 Hz.
- **A trace is left with all knobs at 0**, 26 dB below the guitar. The first diode pulls on the bias, which every knob ends at.
- **Estimates:** the models of the 2SK30A, the TL022 and the germanium diodes. Other plausible values change the octaves by up to 1 dB. The 1 mV by which the comparators are off is a guess too, and decides how quiet a note can get before the octaves stop.
- It has not been compared with a built pedal or an original.

## Uni-Vibe

[The Shin-ei Uni-Vibe of the late sixties](pedals/Modulation/Uni-Vibe/pedal.txt): a lamp that glows brighter and darker, and four photocells round it that move a four-stage phase shifter. The sound path is that of [PedalPCB's ElectroVibe](https://docs.pedalpcb.com/project/ElectroVibe-Schematic.pdf), the lamp's driver follows [R. G. Keen's notes on the original](http://www.geofex.com/Article_Folders/univibe/univtech.htm).

| | |
|---|---|
| Worst error against ngspice, three knob settings, sweep and lamp included | 0.02 % |
| Worst 1/3-octave band | 0.05 dB |
| Load, mono / stereo | about 20 / 31 % |

| Knob | What it does |
|---|---|
| Volume | 1 dB louder than the guitar fully up, where it starts, and 8 dB quieter at 0.66 |
| Intensity | how far the lamp swings. Fully down it glows steadily |
| Speed | one sweep in 1.2 s fully down, 0.5 s at 0.61, 0.21 s fully up. Slow sweeps also swing the lamp less |
| Mode | Chorus mixes the shifted sound with the dry one. Vibrato is the shifted sound alone, 4 dB louder |

The lamp and its cells are fitted to [resistances measured in an original](https://ccrma.stanford.edu/~champ/files/DAFx2019_paper_31.pdf), read off a graph. The first photocell over one sweep at 4 Hz with Intensity fully up, in kilohms:

| Part of the sweep | 0 | 1/8 | 3/16 | 5/16 | 7/16 | 9/16 | 11/16 | 13/16 | 29/32 | Intensity at 0 |
|---|---|---|---|---|---|---|---|---|---|---|
| Measured | 1170 | 150 | 85 | 50 | 55 | 120 | 270 | 600 | 900 | 270 |
| Pedal Box | 1300 | 204 | 79 | 41 | 53 | 115 | 278 | 611 | 983 | 288 |

- **These numbers set the model**, so they show a good fit, not a test on new data. Only 4 Hz was compared. The other three cells are the first one times a factor, from their average resistances.
- **Originals differ a lot**, in lamp, photocells, and the parts and trimmer of the driver. This one has the 47k of the factory schematic across the driver. Many units have 100k there, and their lamp rests dimmer.
- **The coupling capacitors of the driver are the ElectroVibe's**, 10 µF, because the original's value was not certain. With 1 µF the lamp hardly moved, far less than was measured.
- **It gets no faster than 4.7 Hz.** The measured original went up to 7.6 Hz. The schematic's parts do not get there here, and they were left as they are.
- **Not modelled:** the Cancel switch, which turns the lamp off, hum from the supply, and how the lamp lights the four cells unevenly beyond a fixed factor for each.
- It has not been compared with a built pedal by ear or recording.

## Bass Balls

[Electro-Harmonix's envelope filter for bass](pedals/Compressors%20and%20filters/Bass%20Balls/pedal.txt) is read from [their own drawing](https://www.synthxl.com/wp-content/uploads/2020/11/Electro-Harmonix-Bass-Balls-Schematic.pdf), D. Cockerell's of April 1978, and compared with [FuzzDog's copy](http://pedalparts.co.uk/docs/BassBalls-V2.pdf). Two filters that peak at different pitches move up together when you play, which sounds more like a voice than one filter does.

| | |
|---|---|
| Worst error against ngspice, four settings | 0.05 % |
| Worst 1/3-octave band | 0.40 dB |
| Load, mono / stereo | about 10 / 13 %, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

ngspice read the same `pedal.txt`, so that does not check the typing. The parts and connections were compared with the drawing by eye.

| Knob | What it does |
|---|---|
| Sensitivity | how far your playing opens the filters. With Fuzz on it is also how much fuzz, and fully down there is next to no sound |
| Fuzz | feeds the filters from the part that measures the loudness, which distorts. It is 10 to 13 dB louder than without |
| Low, High | the two trimmers inside the pedal: where each filter rests and how far it goes. Up is higher |

| Where the filters peak | Low filter | High filter |
|---|---|---|
| At rest | 110 Hz | 540 Hz |
| Played hard | 1.1 kHz | 4.6 kHz |

These are for where Low and High start.

- **The 1458 op-amp is used outside its range, and that is the fuzz.** One input is at ground, where the chip cannot follow it. No measurements of that were found, so a 741, the same circuit, was simulated transistor by transistor from [its schematic in a textbook](https://www.ece.mcgill.ca/~grober4/SPICE/SPICE_Decks/1st_Edition/chapter10/Chapter%2010%20%20Analog%20Integrated%20Circuits%20web%20version.html). It settles at 1.9 V and cuts off one half of the wave early. The pedal has a simpler block that does the same: with the transistors in its place, no 1/3-octave band changes by more than 0.8 dB. Whether a real 1458 rests just there is not known.
- **Where the trimmers start is a choice.** The originals were set by ear, and they are sensitive: 5 % of a turn changes single bands by up to 12 dB. A different op-amp or transistor moves the sweep about as much, so two real ones will not sound alike with the same trimmers.
- **Not modelled:** noise, and the original's bypass, which went through the first op-amp. Bypass here is the untouched bass.
- It has not been compared with a built pedal or an original.

## Mu-Tron III

[The Musitronics envelope filter of 1972](pedals/Compressors%20and%20filters/Mu-Tron%20III/pedal.txt): the louder you play, the brighter an LED shines on two photocells, and they move a filter. The circuit is that of the Neutron, R. G. Keen's copy of it, from [General Guitar Gadgets' schematic](https://generalguitargadgets.com/pdf/ggg_neutron_sc.pdf) and [building notes](https://generalguitargadgets.com/wp-content/uploads/neutron_filter.pdf).

| | |
|---|---|
| Worst error against ngspice, four settings, sweep and photocells included | 0.1 % |
| Worst 1/3-octave band | 0.65 dB with the LED trimmer fully up, 0.04 dB in the other three |
| Load, mono / stereo | about 8 / 14 %, and 11 / 21 % with every knob full, measured in turns with Muff-TS R4 and Percolator R1 and scaled to their figures |

| Control | What it does |
|---|---|
| Gain | how loud the guitar goes in, and so how far your playing moves the filter. It also sets the volume: a hard chord comes out 1 dB louder than the guitar where it starts, 10 dB quieter fully down and 30 dB louder fully up, where the op-amps clip |
| Peak | how sharp the filter is, from a mild sweep to a strong quack |
| Mode | Low, Band or High pass |
| Range | where the filter sweeps: 185 Hz to 2.3 kHz on Low, 410 Hz to 5 kHz on High |
| Drive | Up opens the filter when you play. Down rests at the top and closes it |
| LED | a trimmer inside the pedal: how far the sweep goes. The top figures under Range are for where it starts. Fully down they are 0.9 and 2 kHz, at 0.8 they are 4.3 and 9.6 kHz |

- **The photocells are an estimate.** The original's LED with two cells in one case is no longer made, and no measurements of it were found. These are two VTL5C3 cells of the typical kind, exactly alike, one of the parts the building notes suggest. They decide how fast and how far the filter moves, so a real Mu-Tron III can sweep differently.
- **The LED's resistor is an estimate too.** The schematic leaves it to the builder. The notes say to start at 560 Ω and go up, below 4.7 kΩ, until the sweep is right. It starts at 4.7 kΩ here, because with less the VTL5C3s sweep past what a guitar has to filter. The trimmer goes from 560 Ω to 10.6 kΩ.
- **The op-amps are the Neutron's TL072s.** What the original had was not found.
- **Not modelled:** noise, and the original's bypass, which went through the first op-amp. Bypass here is the untouched guitar.
- It has not been compared with a built pedal by ear or recording.

## Delay, reverb, tremolo and optical pedals

The first seven play robine-spice's circuit files unchanged. It has delay lines, but they are ideal ones, and it has no delay chip or optical part. Those are ours, made from data sheets, and so are the last three circuits.

| Pedal | Circuit | What makes the effect | Load, mono / stereo |
|---|---|---|---|
| Analog Delay | robine-spice | two MN3005 bucket brigades (ours) | 2 / 2 % |
| Chorus | robine-spice | MN3007 bucket brigade (ours) | 2 / 2 % |
| Tape Echo | robine-spice | swept delay line and tape saturation | 2 / 3 % |
| Tremolo | robine-spice | JFET and oscillator | 3 / 3 % |
| Plate Reverb | robine-spice | delay lines | 4 / 7 % |
| Room Reverb | robine-spice | delay lines | 5 / 9 % |
| Ambient Reverb | robine-spice | delay lines, some swept | 5 / 9 % |
| PT2399 Echo | our own, never built | PT2399 echo chip | 2 / 4 % |
| Optical Tremolo | our own, never built | VTL5C3 photocell | 5 / 7 % |
| Optical Compressor | our own, never built | VTL5C3 photocell | 4 / 6 % |

Two things were checked. First, that the engine solves the circuits as ngspice does (`check.py delays`):

| Circuit | Worst error against ngspice | Worst 1/3-octave band |
|---|---|---|
| Analog delay, chorus, tape echo, plate and room reverb, with ideal lines standing still | under 0.0001 % | 0.03 dB |
| Tremolo | 0.02 % | 0.13 dB |
| A 128-stage bucket brigade, in ngspice built from switches and capacitors | 0.008 % | 0.15 dB |
| Photocell with its lamp | under 0.0001 % | 0.01 dB |
| One lamp (LED) with two photocells | 0.002 % | 0.09 dB |

ngspice cannot sweep a delay line. With the sweep on, those circuits, the ambient reverb among them, were compared with robine-spice instead, and the results are the same to rounding.

Second, that the parts behave as their data sheets say (`check.py chips`):

| Part | Measured in the plugin's engine | Data sheet |
|---|---|---|
| MN3007 at 40 kHz | 12.8 ms; −3.2 dB at 12 kHz; 0.51 % distortion at 0.78 V, 2.4 % at 1.5 V | 12.8 ms; −3 dB; 0.5 %; 2.5 % |
| MN3207 at 40 kHz | 12.8 ms; −3.2 dB at 12 kHz; 0.40 % distortion at 0.25 V, 2.5 % at 0.36 V | 12.8 ms; −3 dB; 0.4 %; 2.5 % |
| PT2399, delay | 31, 151, 228 and 342 ms | 31, 151, 228 and 342 ms |
| PT2399, distortion at those delays | 0.13, 0.45, 0.66 and 0.99 % | 0.13, 0.41, 0.63 and 1 % |
| PT2399 with its usual filters | −3.9 dB at 2.5 kHz, −8 dB at 4.5 kHz, −26 dB at 10 kHz | −3, −10 and −25 dB |
| VTL5C3 at 1, 5, 10 and 35 mA | 30k, 5.1k, 2.7k, 1.0k | 30k, 5k, 2.8k, 1k |
| VTL5C3, 2 and 4 ms after 40 mA comes on | 3.4k, 1.5k | 2.9k, 1.35k |
| VTL5C3, 10, 20, 40 and 100 ms after it goes off | 13k, 79k, 279k, 950k | 14k, 90k, 290k, 900k |
| LM13700 at 500 µA, gain and most current out | 9683 µS, 500 µA | 9600 µS, 500 µA |
| LM13700 on ±15 V, most volts out | +14.2, −14.4 V | +14.2, −14.4 V |
| LM13700, bias pin at 0.1, 1, 10, 100 and 1000 µA | 1.00, 1.12, 1.24, 1.36, 1.48 V | 0.98, 1.10, 1.24, 1.37, 1.49 V |
| LM13700, input current at 100, 500 and 1000 µA | 0.39, 2.0, 3.9 µA | 0.47, 2, 4 µA |
| XR2206 with 1 µF at 0.01, 0.1 and 1 mA | 3.2, 32 and 320 Hz | 3.2, 32 and 320 Hz |
| XR2206 with 50k on pin 3; pin 11 when low | 3.0 V of peak; 0.20 V | 3 V; 0.2 V |

- **None of these has been compared with a real pedal or chip.** The numbers above were also used to set the models, so they show a good fit, not a test on new data.
- Sources: [MN3007 sheet](http://kazojc.com/elementy_czynne/IC/MN3007.pdf), [V3205D sheet](https://cricklewoodelectronics.com/Datasheets/v3205d.pdf), [Raffel and Smith on bucket brigades](https://colinraffel.com/publications/dafx2010practical.pdf), [PT2399 analysis with measurements](https://www.mantech.co.za/datasheets/products/PT2399_Analysis.pdf), [VTL5C3 sheet](https://www.qsl.net/wa1ion/vactrol/vactrol.pdf).
- **The LM13700** follows [Texas Instruments' data sheet](https://www.ti.com/lit/ds/symlink/lm13700.pdf). Built from 16 separate transistors in ngspice, with transistor values of our own, it gives the same output current within 2 % and the same buffer voltage within 0.02 V. No pedal here uses it yet.
- What the LM13700 model leaves out: noise, offset between its inputs, its limit of 2 MHz and 50 V/µs, the range its inputs may have, the 20 mA limit of the buffer, and its output resistance (megohms, far above what it usually drives).
- An oscillator made with LM13700s runs at the same speed as in ngspice within 0.02 %. In stereo with different sound on each side it may switch 5 µs earlier or later than in mono, so the two drift apart slightly.
- **Photocells differ a lot from one to the next**, and [newer ones sold as VTL5C3](https://akizukidenshi.com/goodsaffix/vtl5c3.pdf) have other values: 10k at 1 mA instead of 30k. The model is the old sheet's typical part. Its slow drift after long light or darkness is left out.
- **Chip noise is not modelled**, nor the PT2399's one-bit coding (only its loss of treble and its distortion), nor the compander that many bucket-brigade delays have.
- The Analog Delay's chip values are partly estimates, because they come from the MN3007 and V3205D sheets. The Chorus runs its MN3007 above the rated clock at delays under 5 ms.
- With Repeat near full, the Analog Delay and the PT2399 Echo keep going by themselves, as the real circuits can. They stay at about 1 V.
- Flipping a switch starts the other circuit from rest, so repeats that are still sounding are lost. None of these ten has a switch.
- The Optical Compressor could need a full core with 5 V noise or a 5 V tone at 15 kHz. With the guitar 20 times louder it does not.

## Echo Dream 2

[Death By Audio's modulated echo into a fuzz](pedals/Delays%20and%20reverbs/Echo%20Dream%202/pedal.txt), read from the schematic in Moonn Electronics' build document for its clone, Drömtydning V2. A PT2399 makes the echo and an XR2206 function generator sweeps it. One core has 9 % load, 10 % with everything up.

| Compared with ngspice (`check.py dream`) | |
|---|---|
| Sound, with the echo standing still at 150 ms, four settings | error under 0.0002 %, worst 1/3-octave band 0.04 dB |
| Sweep: current that sets the delay, sine and square | lowest and highest within 0.3 % |
| Sweep: speed | within 0.01 % |

- **Delay Time** goes from 38 ms to 1.2 s without a sweep: 95 ms at a quarter, 240 ms in the middle, 610 ms at three quarters. The PT2399's data sheet ends at 342 ms. Beyond that the delay is drawn on in a straight line.
- **Speed** goes from 0.1 to 28 Hz. Most of that is in the last fifth of the knob, as drawn: the clone has an A1M there.
- **Feedback** past about two thirds keeps going by itself, at up to 0.3 V.
- **Two footswitches are the clone's, not Death By Audio's.** Feed gives full feedback, Fuzz bypass turns the fuzz down. They are drawn as toggles.
- **All switches leave the echoes sounding.** Each is a resistor that changes, so nothing starts from rest.
- **The supply is an estimate.** The clone doubles 9 V, and the chips' data sheets add up to about 33 mA, which leaves 12.5 V here. How far the sine of the sweep clips depends on it.
- **Where the knobs sit** is from a photo of the clone's board, perhaps mirrored. The face is ours.
- **Not modelled:** noise of the PT2399, which grows with the delay, the slew rate of the op-amps, and the whine of the 1044.
- It has not been compared with a real one yet. [The plan for that](recordings/Echo%20Dream%202/README.md).
- Sources: [XR2206 sheet](https://www.electrokit.com/upload/product/12303/12303008/XR2206.pdf), [PT2399 sheet](https://aionfx.com/app/files/datasheets/princeton-pt2399.pdf), [Valve Wizard's notes on the PT2399](https://www.valvewizard.co.uk/PT2399_Data_Notes.pdf), [MC33172 sheet](https://intranet.ee.ucl.ac.uk/dept-facilites/teaching-lab/mc3317x.pdf).

## 6G15

[Fender's standalone tube spring reverb unit of 1961](pedals/Delays%20and%20reverbs/6G15/pedal.txt), read from [Fender's schematic and layout drawing](https://el34world.com/charts/Schematics/files/Fender/Fender_reverb_6g15_schem.pdf) (MODEL 6G15 H-FA): a 12AT7 two-stage pre-driver, a 6K6GT single-ended pentode driving the 125A12A transformer into a long-decay two-spring tank, and a 7025 for recovery and the dry cathode-follower mixer. One core takes about 16 % mono and 18 % stereo.

**Dwell**, **Mixer** and **Tone** are all linear, as marked on Fender's drawing. **Cut off** is the unit's footswitch jack, which shorts the recovery grid to ground while leaving the dry cathode follower and Mixer in the path. **Tube** switches between the schematic's **6K6GT** (fitted to [RCA's](https://tubedata.jp/sheets/049/6/6K6GT.pdf) and [Tung-Sol's](https://tubedata.jp/sheets/127/6/6K6GT.pdf) data sheets) and a **6V6GT** as in later units and the '63 Reissue.

The drawing lists thirteen idle voltages (within ±20 %); the model with the 6K6GT meets all of them within 10 % (most within 4 %):

| Volts | Drawing | Model |
|---|---:|---:|
| Supply before / after choke / preamp rail | 300 / 295 / 250 | 299.5 / 294.1 / 248.2 |
| 12AT7 first stage plate / cathode | 105 / 1.8 | 115.6 / 1.81 |
| 12AT7 second stage plate / cathode | 120 / 2.0 | 121.7 / 1.90 |
| 6K6GT plate / cathode | 285 / 24 | 283.6 / 25.1 |
| 7025 recovery plate / cathode | 160 / 1.2 | 166.6 / 1.23 |
| 7025 dry cathode follower grid / cathode | 120 / 130 | 124.0 / 124.6 |

- **Even with Mixer fully up, some dry signal still passes**, because Fender's passive 250k blend pot has no ground lug and feeds the 250 pF wet coupling capacitor through 250k.
- **Estimated, because the drawing does not say:** the driver transformer TR2-125A12A (7.6k to 8 ohm, 15 H, 490 ohm primary), the supply sag and 5 H / 180 ohm choke, the Accutronics 4AB3C1B long-decay tank (33 and 41 ms springs, 3.2 s decay, 100 interpolated stretched all-pass sections per spring up to 4.3 kHz), and the 1 Meg output load representing the amplifier input.
- It has not been compared with a real unit yet.

## Transformer pedals

robine-spice has no coupled coils and no core that saturates or has hysteresis: its transformers are ideal. Those parts are ours, and it supplies the 5E3 circuit.

| Pedal | Circuit | Transformer | Worst error against ngspice | Worst 1/3-octave band | Load, mono / stereo |
|---|---|---|---|---|---|
| Transformer Octave | the [Octavia schematic at Fuzz Central](http://fuzzcentral.ssguitar.com/octavia.php) | coupled coils with a centre tap | 0.01 % | 0.07 dB | 6 / 9 % |
| [Brassmaster](#brassmaster) | Madbean's BoomBoom24 | coupled coils with a centre tap | 0.0001 % | 0.26 dB | 20 / 26 % |
| Ring Modulator | our own, never built | two, with a ring of four diodes between them | 0.0006 % | 0.04 dB | 5 / 5 % |
| 5E3 Iron | robine-spice's 5E3 with our 6V6 | output transformer that saturates and has hysteresis | 0.0002 % | 0.04 dB | 10 / 13 % |

The **Iron** switch on the 5E3 picks the transformer. The largest change in a 1/3-octave band against Perfect, with a chord of the test guitar; it is always a loss between 50 and 80 Hz:

| Iron | Knee at 15 W | Half volume: saturation alone | with hysteresis | Full volume: saturation alone | with hysteresis |
|---|---|---|---|---|---|
| Perfect | none; the same as the 5E3 | | | | |
| Large | 40 Hz | 0.0 dB | 1.6 dB | 0.1 dB | 1.7 dB |
| Small | 80 Hz | 0.9 dB | 1.6 dB | 1.4 dB | 2.3 dB |

A riff's last notes change by up to 3 dB at 50 Hz with Small at full volume, and there some bands get louder.

- **The transformer values are estimates.** No data sheet found gives the Octavia transformer's inductance and resistance, or the hertz at which a 5E3's core gives up. That real ones distort only at low frequencies, below roughly 100 Hz in a Fender one, was [measured in 2011](https://doi.org/10.1155/2011/347645); we read the abstract only.
- **Hysteresis is 16 springs with dry friction** (the Prandtl-Ishlinskii model), driven by the flux. What it does to the sound: the core loses inductance at low levels, so quiet bass gets thinner, and it adds a little third harmonic at any level.
  - It was chosen over the better-known Jiles-Atherton model, used for transformers [in 2016](https://dafx16.vut.cz/dafxpapers/08-DAFx-16_paper_10-PN.pdf), because it cannot create energy, needs no repairs where the flux turns, and keeps its loops at low levels, where Jiles-Atherton has almost none. That inductance falls with the level and settles below about a thousandth of a tesla was [measured on two steels](https://milbert.com/articles/low_level_details_in_output_transformers).
  - **How much is an estimate.** `HYST=.5` lies in the .24 to .9 that fits [one measured sheet of grain-oriented steel](https://www.netl.doe.gov/sites/default/files/netl-file/Core-Loss-Datasheet---3-percent%5B1%5D.pdf), depending on the frequency and the loss exponent assumed. No audio transformer was measured. A core with an air gap, as in single-ended amps, needs less.
  - Against ngspice, `tests/hysteresis.txt` differs by 0.0001 % at worst. ngspice needs small capacitors to solve it at all, and the difference shrinks with them: 4e-5, 4e-6, 1e-7, 1e-8 of the energy at 40, 10, 2 and 0.5 pF.
  - Eddy currents are not part of it. A resistor across a winding stands in for them.
  - It raises the processor load of the 5E3 Iron by about a twentieth.
- A core set to 1 % distortion at +30 dBu and 50 Hz gives 0.01 % or less at +20 dBu. The [Lundahl LL1540 sheet](https://www.lundahltransformers.com/wp-content/uploads/datasheets/1540.pdf) promises under 1 % and under 0.1 % at those levels.
- ngspice stops on the 5E3 with a saturating core unless each half of the primary gets 1 nF across it. The error above was measured that way and without hysteresis, in `tests/iron.txt`.
- The 5E3 Iron can need more than a core with 5 V noise or a 5 V tone at 15 kHz, like the other whole amps. With the guitar 20 times louder it takes about 30 %.
- None of these has been compared with a real pedal or amp.

## pedal.txt

Lines starting with `*` are comments, and so is anything after `;`. Values take the usual SPICE endings (`k`, `Meg`, `u`, `n`, `p`). Positions are millimetres from the middle of the face, up is positive.

| Line | Meaning |
|---|---|
| `.pedal "Name"` `.version 1` `.about "Text"` | shown in the window |
| `.face face.png 56 111` | picture, width and height |
| `.size 119 94` | width and height without a picture |
| `.knob Name x y start` | start is 0 to 1 |
| `.switch Name x y "start" "pos 1" "pos 2"` | two or more positions |
| `.dip Name x y "Off"` | one lever of a DIP switch, with the positions `"Off"` and `"On"`. Levers 2.54 mm apart make a block |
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
| `.circuit "file.cir"` | a robine-spice circuit file from the same folder, with its own knobs |
| `.rename R13 Volume` | another name for a knob in that file; goes above `.circuit` |
| `.model name TYPE KEY=value` | `D`, `NPN`, `PNP`, `NJF`, `PJF`, `NMOS`, `PMOS` (level 1), `TRIODE` (Koren's formula), and robine-spice's `DZTRIODE`, `CLTRIODE` and `PENTODE` |
| `.model name PENTODE … VS1=8 VS2=14` | our addition: the screen takes over the current that the plate turns away at low voltage. They are the plate volts at which that has faded, `VS1` slowly (EL34, EL84), `VS2` quickly (beam tubes such as the 6V6, KT66, KT77 and 6550). Without them the screen ignores the plate, as in Koren's formula. Below 5 V at the screen the current falls to nothing with it, where the formula has it jump. Only a tube wired as a triode gets there, as in the Mark IIC+ |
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

**Leave out what is not heard.** Load grows with the number of transistors in use. In the Silicon Bender the idle circuits are replaced by the current they draw.

## Why it is built this way

- **Pedals are data, not code.** A bad file can give an error, but it cannot run anything on the computer, and one fix to the engine helps every pedal.
- **The host sees 32 fixed slots**, named after the current pedal's knobs, because hosts do not expect a plugin's list of knobs to change. So automation belongs to a slot, not a name: draw it after picking the pedal.
- **Every switch position is worked out when the pedal loads.** Flipping one while playing takes effect after 30 ms and then fades over 20 ms. In those 30 ms a thread beside the audio gets the new circuit ready and it runs in unheard, so it does not pop and the audio does not wait for it. Combinations that connect the same parts share one circuit, so a switch of the channel that is not playing changes nothing.
- **Knobs glide to where you turn them** in less than 0.1 s, in steps of 1 to 64 samples, as short as the circuit can keep up with. A jump from one end to the other in a single move can still click faintly on a few pedals with many knobs, such as the TTTSNB EQ and the IVP.
- **A pedal with more than 128 different circuits builds each one when you flip to it.** That happens beside the audio too, and it fades in the same way. An offline render builds it on the spot, so a switch changes at the right sample there, if the host tells the plugin that it is rendering.
- **Every circuit is solved with as few unknowns as it has at that moment.** A tube without grid current has one current that answers to its voltages, not two, and a diode that blocks has none. A node that only devices reach would cost the smaller system its digits, so such a circuit is solved whole. Between diodes in a row, 100 megohms of one diode's own leakage are counted as a resistor instead, which avoids that.
- **Circuits with eight or more unknowns keep the inverse of their matrix from one sample to the next.** What it leaves is corrected with the present slopes of the devices, until about a hundred-thousandth of the tolerance is left. A new inverse is worked out only when that takes too many rounds. It takes two fifths off the Uni-Vibe, but nothing off a whole amp with every knob full, where the power tubes change too much between samples.
- **Both sides of a stereo pedal are solved together.** The processor works on four numbers at once, so the second side mostly fills places that mono leaves empty. The sides agree with the mono pedal to a hundred-billionth of the energy or better, not to the bit.
- **The first guess follows the last two changes**, which is close enough that most samples of an amp need one round of solving.
- **When transistors that feed each other flip over within one sample, that sample is solved again in 32 short steps.** One step can land on an answer that no real circuit reaches, or on none. The Fuzz Factory does this at every edge of its squeal. Other pedals hardly ever need it.
- **The plugin adds 31 samples of delay** (0.65 ms at 48 kHz), which the host makes up for. It runs at 4× the sample rate at 44.1 and 48 kHz, 2× at 88.2 and 96. The 2x button doubles that.

## How accurate it is

Against ngspice with the same parts. Error is the energy of the difference divided by the energy of the signal; 1 % is 0.01.

| Circuit | Worst error | Worst 1/3-octave band | Load, one core |
|---|---|---|---|
| Silicon Bender, all modes, 4 knob settings each | 0.03 % | 0.22 dB (Mk I), 0.05 dB (others) | 7 to 11 % |
| Two J201 stages | under 0.0001 % | 0.03 dB | 5 to 6 % |
| Two 12AX7 halves, the second into grid current | under 0.0001 % | 0.10 dB | 8 % |
| PNP booster | under 0.0001 % | 0.04 dB | 4 % |
| Clipping diodes and a 2N3904 | under 0.0001 % | 0.06 dB | 5 % |
| LM13700 as a volume control, clipping at its input and output | under 0.0001 % | 0.01 dB | 5 % |

Loads are on a Ryzen 5 5600X. The Mk I's 0.2 dB is not explained yet. The Silicon Bender is one of our own designs and no longer part of the checks, so its row is the last one measured.

This only shows that the plugin solves the circuit correctly. Whether the circuit matches the real pedal has been measured for the Mk II alone: about 1.2 % error with schematic values, see `Realtime-Model-v1` in PCBstuff. The FZ-2 was compared with somebody else's published measurements of one Behringer SF300, not with a recording of ours, and not with a Boss: see [its section](#fz-2). **No real JFET or tube circuit has been compared.**

## What ngspice leaves out

Agreeing with ngspice says nothing about effects that its models lack too. We looked for gaps that could change the sound of a pedal or an amp, in December 2026.

**Added: the screen current of power tubes.** In Koren's formula the screen's current does not depend on the plate. In a real tube the current that the plate turns away at low voltage goes to the screen, up to all of it at 0 V. That happens at every loud peak, pulls the screen supply down and limits the power. The shape follows [Derk Reefman's work](https://www.dos4ever.com/uTracer3/EM4_Theory.pdf), fitted to each tube's data sheet. The amps with EL34s lost 15 to 30 % of their undistorted power, which brings most of them nearer to their ratings, and are about 1 dB quieter with a chord; the others changed less. The load rises by about 2 %. `check.py` gives ngspice the same formula, so that comparison does not test it.

**Considered and left out.** The figures are from quick trials or estimates:

| Gap | What it would change | Load | Why not |
|---|---|---|---|
| Noise of the parts | hiss 41 to 64 dB below a chord | +30 to 50 % | hiss is unwanted. Only worth it for a pedal that needs it to work as it should |
| Temperature | a Fuzz Face or Fuzz Factory at 15 or 35 °C: up to 2 dB in some bands; hardly anything without germanium | none | perhaps later |
| MOSFETs that conduct a little below their threshold | nothing audible in the OCD; 1 to 3 dB less above 5 kHz in the MOSFET Overdrive from half Gain up | up to +40 % | small, for its load |
| Ceramic capacitors that shrink with voltage | up to 1 dB in the Big Muff's bass and treble | +10 to 55 % | small, and it depends on which capacitors were fitted |
| Op-amps that slew more gently than a hard limit | under 0.3 dB in any band (Rat, Distortion+) | not measured | inaudible |
| Transistor junctions that break down backwards | nothing: none gets past 5.2 V at normal levels | not measured | does not happen |

## Compared with robine-spice

[robine-spice](https://github.com/bailleul-dev/robine-spice) (MIT, commit `81be102`) solves circuits the same way and knows more parts. Both engines played the same 3 s of guitar on 2026-12-24, one solve per sample at 192 kHz, on a Ryzen 5 5600X. Load is the median of three runs, in % of one core. The tables here were made before the solver that takes both sides at once.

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
| TS9, robine-spice's file | 2 | 6 |
| SD-1, robine-spice's file | 4 | 8 |
| Blues Breaker | 6 | 12 |
| Distortion+ | 4 | 8 |
| Orange Squeezer | 5 | 12 |
| Rat | 7 | 16 |
| Centaur | 10 | 21 |
| Phase 90 | 15–16 | 30–34 |

The tube, MOSFET and coil circuits, measured the same way with 1 s of guitar:

| Circuit | Pedal Box | robine-spice, built for AVX2 |
|---|---|---|
| Cry Baby | 7 | 20 |
| OCD | 9 | 26 |
| MOSFET Overdrive | 8 | 23 |
| Bassman Preamp | 7 | 34 |
| JCM800 Preamp, before its corrections | 10 | 52 |
| JCM2000 Preamp | 10 | 57 |
| Rockerverb Preamp | 10 | 51 |
| 5E3 | 27 | 90 |
| ODS | 28 | 122 |
| AC30 | 43 | 171 |
| JCM800 | 56 | 189 |

The delay, reverb and tremolo circuits, measured the same way, with ideal lines in both:

| Circuit | Pedal Box | robine-spice, built for AVX2 |
|---|---|---|
| Analog delay | 1.8 | 4.2 |
| Chorus | 1.2 | 2.4 |
| Tape echo | 2.3 | 5.0 |
| Tremolo | 2.4 | 4.4 |
| Plate reverb | 4.0 | 4.2 |
| Room reverb | 6.1 | 8.3 |
| Ambient reverb | 6.7 | 7.7 |

With the same transformer circuit in both, written for robine-spice as an ideal transformer with its coils around it, Pedal Box takes 4.3 % and robine-spice 10.6 %.

- The op-amp and tube tables were measured while other programs used up to half of the processor, so both columns can be about a third higher than on a quiet computer. The ratio between them is what counts.
- Both are equally close to ngspice (error 0.01 % or less). The JFET circuit differs slightly because robine-spice leaves out `RD` and `RS`.
- Neither failed to solve a sample with 10 V square waves, 5 V noise or 20 V clicks.
- robine-spice keeps solving to 1 µV, Pedal Box to 1 mV. With 1 mV in both, its Big Muff costs 1.2–1.3 times ours, the Silicon Bender 3.2 times, and its accuracy stays the same.

## Checks

They need Python 3.10 or newer and these packages:

```
python -m pip install numpy scipy soundfile sounddevice pillow
python build.py render plugin
```

- `check.py` runs `out/render.exe` (`out/render` on macOS and Linux). `host.py` loads the built plugin and runs on Windows only.
- The comparisons with ngspice take its library from [KiCad](https://www.kicad.org), or from the path in the environment variable `NGSPICE_LIB`. ngspice's answers are kept in `out/reference/`, so the first run takes much longer than the next ones.
- The sound played through the circuits is `tests/guitar.flac`, a clean electric guitar.
- Built files and pictures go to `out/`.
- Only `designs.py` needs the PCBstuff repository beside this one, or its path in the environment variable `PCBSTUFF`: our own boards are designed there.

| Command | What it checks |
|---|---|
| `check.py devices`, `opamps`, `tubes` | against ngspice: one circuit for each kind of part with the Figment Preamp, the Mofeta, the Kewpie Fuzz, the Desolate Fuzz, the Muffin Factory, the Beatle Juice Fuzz, the Nein Fuzz, the Blender, the FZ-2, the Fuzz Face, the Big Muffs, the Fuzz Factory, the Pyrocumulus Fuzz, the Scythe, the Ungula, the War Scythe, the Woolly Mammoth and the Special Porpoise where it is silent, the op-amp pedals with the IVP, the Protolith, the Bass Balls, the B3K, the Bass Driver and the parts of the Flock and the OC-2 without logic, and the tube, MOSFET and coil ones |
| `check.py delays` | against ngspice: delay lines, a bucket brigade, the photocell, two on one LED, the filament lamp |
| `check.py flanger` | the BF-2: sound path and sweep against ngspice, how far the delay goes, that Res does not whistle |
| `check.py vibe` | the Uni-Vibe: the whole pedal against ngspice, and a photocell against resistances measured in an original |
| `check.py mutron` | the Mu-Tron III: the whole pedal against ngspice, and where its filter rests against the formula |
| `check.py porpoise` | the Special Porpoise oscillating by itself against ngspice: how fast it pulses, pitch, level and octave bands |
| `check.py dream` | the Echo Dream 2: its sound path and its sweep against ngspice |
| `check.py insurgent` | the Insurgent against ngspice, and that Octave halves the pulses |
| `check.py jazz` | the JC-120: both speakers and the slow oscillator against ngspice |
| `check.py chips` | the delay chips, the photocell and the LM13700 against their data sheets |
| `check.py logic` | the logic against its formulas, the CD4046's oscillator against its data sheet, a phase-locked loop against one solved from edge to edge, an oscillator made of a Schmitt gate against its formula, a Schmitt trigger against its own thresholds |
| `check.py coils` | against ngspice: coupled coils, cores, hysteresis and the four transformer pedals |
| `check.py knobs`, `rates` | moving knobs, other sample rates |
| `check.py pickup` | the pickup setting against the guitar wired into the pedal, fully up and turned down: in ngspice for four fuzzes, in the engine for every pedal |
| `check.py live` | the same for a guitar that is measured while its own knobs turn: in ngspice for four fuzzes, in the engine for every pedal |
| `check.py loud` | every pedal at three levels: no sample may be left unsolved |
| `host.py sound`, `state`, `hands` | the built plugin: sound, saved projects, mouse |
| `host.py stereo` | each side against the same pedal in mono, and switching while it plays |
| `host.py twice` | the 2x button: against the engine at that rate, switching while it plays, stereo, delay, saved projects |
| `host.py switches` | a pedal with more switch combinations than can be worked out at once: sound, switching while it plays, offline render |
| `host.py pickup` | the pickup setting: sound, switching while it plays, saved projects |
| `host.py guitar` | the guitar's volume and tone: sound, turning while it plays, saved projects |
| `host.py live` | the measured guitar: sound, the filter for the tones, silence while it is calibrated, a program that sends nonsense or dies, the window |
| `host.py gate` | the noise gate: hiss, notes, echoes, saved projects |
| `host.py reaper` | the plugin inside REAPER, in a setup of its own |
| `host.py processor` | that a processor without AVX2 is refused without a crash |
| `host.py window "Name"` | makes a picture of the window |
| `impedance/check.py` | the guitar impedance program on simulated guitars |
| `cd4046/cd4046.py check` | the CD4046 program on simulated chips |

## Make a package to give out

- `python build.py package` builds the CLAP plugin and writes `out/Pedal Box <version> <OS>.zip`: the plugin, the pedals, [the user's readme](package/README.txt) and [the notices for other people's work](Third-party%20notices.txt).
- `python build.py package_vst3` builds CLAP + VST3 via CMake + `clap-wrapper` and writes `out/Pedal Box <version> <OS> VST3.zip`, with the pedals embedded inside `Pedal Box.vst3/Contents/Resources/pedals` and [the VST3 readme](package/README-VST3.txt).
- [`.github/workflows/build.yml`](.github/workflows/build.yml) builds, validates (`clap-validator` + Steinberg VST3 `validator`), and packages both CLAP and VST3 for Windows, macOS (Universal), and Linux on every push/PR, and publishes a GitHub Release on `v*` tags.
- The version is the one in `src/plugin.cpp`.
- Only files that git knows go in, and of each pedal only `pedal.txt`, its `.cir` files and `face.png`.
- `KEEP_BACK` in `build.py` lists the categories that stay out even if git knows them: Personal.
- [The licence](LICENSE) goes in as `Licence.txt`.
- To check an unpacked CLAP package, put the path of its `Pedal Box.clap` in the environment variable `PEDALBOX_CLAP` and run `host.py`.

## Files

| File | What it is |
|---|---|
| `src/engine.h`, `src/vec.h` | reads a pedal file and solves the circuit (AVX2 on x86-64, NEON on ARM64) |
| `src/box.h` | knob smoothing, switch fades, mono and stereo, the pickups with the guitar's volume and tone, the pedal folder |
| `src/plugin.cpp`, `src/clap_entry.cpp` | the CLAP plugin and split entry point for `clap-wrapper` |
| `src/ui.h`, `src/ui_backend.h`, `src/ui_win.h`, `src/ui_mac.mm`, `src/ui_linux.cpp` | shared plugin UI and native Win32, Cocoa and X11 backends |
| `src/guard.cpp` | runs first and refuses a processor without AVX2 on x86-64 |
| `src/live.h` | the measured guitar: what the impedance program tells, and the filter that removes its tones |
| `src/clap.h` | the parts of the [CLAP](https://github.com/free-audio/clap) plugin interface used here, written out by hand |
| `CMakeLists.txt`, `build.py` | CMake (`clap-wrapper` CLAP + VST3) and Python build/packaging scripts |
| `designs.py`, `designs_check.py` | our own pedals: written from the designs, versions, comparison with ngspice |
| `src/render.cpp` | the engine as a command-line program, for the checks |
| `check.py`, `reference.py` | the checks of the engine, and what they compare with: ngspice, the recorded guitar, the error figures |
| `host.py` | the checks of the built plugin |
| [`impedance/`](impedance/README.md) | measures a guitar's impedance live through a box with one resistor, and gives its values for the plugin, or tells the plugin while you play. Tried on simulated guitars only |
| [`cd4046/`](cd4046/README.md) | measures the oscillator of a CD4046 on a breadboard, for the Flock. Tried on simulated chips only |
| [`recordings/SF300/`](recordings/SF300/README.md) | what to record from a Behringer SF300, the test file for it, and a check of the takes. Nothing is recorded yet |
| [`recordings/Echo Dream 2/`](recordings/Echo%20Dream%202/README.md) | the same for an Echo Dream 2 or its clone |

## Names and licence

Names of pedals, amps and their makers belong to their respective owners and are used only to identify which circuit is described. Pedal Box is not made, approved or supported by any of them.

Pedal Box is under the [MIT licence](LICENSE). Other people's work in it is listed in [Third-party notices.txt](Third-party%20notices.txt).
