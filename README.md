# Pedal Box

A plugin that plays guitar pedals and amps from their schematics. Each one is a text file with its circuit, so adding one needs no programming and no rebuild.

It is a 64-bit CLAP and VST3 plugin for Windows, macOS (Apple Silicon and Intel) and Linux (x86-64 and ARM64). It has been used in REAPER on Windows; on macOS and Linux it has only passed automatic plugin tests. On x86-64 it needs a processor with AVX2 (Intel Core since 2013, AMD Ryzen).

## Install

1. Build it with `python build.py plugin` (CLAP) or `python build.py vst3` (CLAP and VST3). This needs Visual Studio C++ on Windows, the Xcode command-line tools on macOS, or `g++` with the X11, Cairo and Pango development libraries on Linux.
2. Add the `plugin` folder to your music program's plugin folders and scan again.
3. Put **Pedal Box** on a track and click the name at the top to choose a pedal.

If you copy the plugin somewhere else, copy the `pedals` folder beside it, or write the path of that folder in a file called `Pedal Box folder.txt` beside the plugin.

## Use

- **Knobs:** drag up or down. Shift moves finely, double click resets, and the wheel works too.
- **In:** set it once for your interface, because fuzzes and amps react to real volts. If the instrument input clips at V volts peak, set In to 20 × log10(V / 5) dB: for 2.5 V that is −6 dB.
- **Mono / stereo** (bottom right): in stereo each side gets a pedal of its own, with the same knobs. A pedal with two outputs plays them left and right.
- **2x** (bottom right): cleaner highs with hard distortion, for about twice the processor load.
- **Gate:** silences hiss between notes. Start at −80 dB and raise it until the hiss stops.
- **Pickup:** loads your guitar as the real pedal would, which matters mostly for fuzzes. Turn it on with menu > Advanced > Show the guitar, and use it only on the first pedal after the guitar. Leave the real guitar's volume and tone fully up and turn the ones in the plugin. The [impedance program](impedance/README.md) can follow your real guitar's knobs instead, but has only been tried on simulated guitars.
- **Automation** belongs to a place in the list of knobs, not to a knob's name, so draw it after choosing the pedal.

## Pedals and amps

The menu follows the folders in `pedals`: each folder there is a category. You can rename and move them freely, as long as no two pedals have the same folder name.

Many of the circuits come from [robine-spice](https://github.com/bailleul-dev/robine-spice) ([licence](pedals/robine-spice%20licence.txt)). The others are read from schematics. The comments at the top of each `pedal.txt`, or of the `.cir` file beside it, say which, and what had to be estimated.

### Guitar amps

Whole amps, from the input to the speaker. They need a cabinet after them, such as an impulse response.

| Name | What it is |
|---|---|
| [5E3](pedals/Guitar%20amps/5E3/pedal.txt) | Fender tweed Deluxe |
| [5E3 Iron](pedals/Guitar%20amps/5E3%20Iron/pedal.txt) | The 5E3 with an output transformer that saturates |
| [Bassman 5F6-A](pedals/Guitar%20amps/Bassman%205F6-A/pedal.txt) | Fender tweed Bassman, 4 x 10 |
| [Champ 5F1](pedals/Guitar%20amps/Champ%205F1/pedal.txt) | Fender tweed Champ, 5 W and one knob |
| [Deluxe Reverb](pedals/Guitar%20amps/Deluxe%20Reverb/pedal.txt) | Fender blackface, with spring reverb and tremolo |
| [Princeton Reverb](pedals/Guitar%20amps/Princeton%20Reverb/pedal.txt) | Fender blackface, the small one with reverb and tremolo |
| [Twin Reverb](pedals/Guitar%20amps/Twin%20Reverb/pedal.txt) | Fender blackface, 85 W, with spring reverb and tremolo |
| [AC30-6 Top Boost](pedals/Guitar%20amps/AC30-6%20Top%20Boost/pedal.txt) | Vox AC30 from the 1960s, Normal and Top Boost channels |
| [AC30](pedals/Guitar%20amps/AC30/pedal.txt) | Vox AC30C2, Top Boost channel |
| [1959 Super Lead](pedals/Guitar%20amps/1959%20Super%20Lead/pedal.txt) | Marshall JMP, both channels, no master volume |
| [1962 Bluesbreaker](pedals/Guitar%20amps/1962%20Bluesbreaker/pedal.txt) | Marshall combo with KT66 tubes and tremolo |
| [JCM800 2204](pedals/Guitar%20amps/JCM800%202204/pedal.txt) | Marshall, 50 W with master volume |
| [JCM800](pedals/Guitar%20amps/JCM800/pedal.txt) | Marshall 2203, 100 W with master volume |
| [DR103](pedals/Guitar%20amps/DR103/pedal.txt) | Hiwatt Custom 100, both channels, clean and stiff |
| [OR120](pedals/Guitar%20amps/OR120/pedal.txt) | Orange Graphic MkII with the FAC switch |
| [Rockerverb 50](pedals/Guitar%20amps/Rockerverb%2050/pedal.txt) | Orange, both channels and spring reverb ([drawings](https://www.scribd.com/document/353017945/Orange-Rockerverb-Guitar-Amplifier-Schematic)) |
| [Model T](pedals/Guitar%20amps/Model%20T/pedal.txt) | Sunn, both channels at once: turn down the one you do not want ([drawing](https://schematicheaven.net/newamps/sunn_model_t.pdf)) |
| [Express](pedals/Guitar%20amps/Express/pedal.txt) | Trainwreck, with EL34 or 6V6 tubes ([drawings](https://www.scribd.com/document/597539829/Trainwreck-express)) |
| [ODS](pedals/Guitar%20amps/ODS/pedal.txt) | Dumble Overdrive Special |
| [Mark IIC+](pedals/Guitar%20amps/Mark%20IIC+/pedal.txt) | Mesa/Boogie, with lead channel and graphic EQ. The heaviest one on the processor |
| [Dual Rectifier](pedals/Guitar%20amps/Dual%20Rectifier/pedal.txt) | Mesa/Boogie, two channels and all five modes |
| [SLO-100](pedals/Guitar%20amps/SLO-100/pedal.txt) | Soldano, both channels |
| [5150](pedals/Guitar%20amps/5150/pedal.txt) | Peavey, both channels |
| [BE-100](pedals/Guitar%20amps/BE-100/pedal.txt) | Friedman, Clean, BE and HBE channels ([drawing](https://elektrotanya.com/freidman_be100_-v2_rev1.5_amplifier_sch.pdf/download.html)) |
| [JC-120](pedals/Guitar%20amps/JC-120/pedal.txt) | Roland Jazz Chorus, channel 2. The chorus is in stereo: put it on a stereo track with a stereo cabinet after it |

### Bass amps

Also whole amps that need a cabinet after them.

| Name | What it is |
|---|---|
| [B-15N](pedals/Bass%20amps/B-15N/pedal.txt) | Ampeg Portaflex, 1968 |
| [SVT](pedals/Bass%20amps/SVT/pedal.txt) | Ampeg, 300 W, 1970, both channels |
| [1992 Super Bass](pedals/Bass%20amps/1992%20Super%20Bass/pedal.txt) | Marshall JMP, 100 W, 1970, both channels |
| [DR201](pedals/Bass%20amps/DR201/pedal.txt) | Hiwatt, 200 W, both channels |
| [Bass 400](pedals/Bass%20amps/Bass%20400/pedal.txt) | Mesa/Boogie, 1985, with graphic EQ |
| [360-361](pedals/Bass%20amps/360-361/pedal.txt) | Acoustic, solid state, 1970, with Variamp and fuzz |
| [800RB](pedals/Bass%20amps/800RB/pedal.txt) | Gallien-Krueger, solid state, 1982, with two power amps |

### Power amps

These go between a preamp and a cabinet. Set **Preamp** to the preamp in front, and leave its **Out** and this **In** at 0 dB.

| Name | What it is |
|---|---|
| [100W Power Amp](pedals/Power%20amps/100W%20Power%20Amp/pedal.txt) | Marshall JCM800 2203, 4 x EL34 |
| [Dual Rectifier Power Amp](pedals/Power%20amps/Dual%20Rectifier%20Power%20Amp/pedal.txt) | Mesa/Boogie Dual Rectifier, 4 x 6L6 |
| [Twin Reverb Power Amp](pedals/Power%20amps/Twin%20Reverb%20Power%20Amp/pedal.txt) | Fender Twin Reverb, 4 x 6L6 |
| [VH4 Power Amp](pedals/Power%20amps/VH4%20Power%20Amp/pedal.txt) | Diezel VH4, 4 x EL34, KT77 or 6L6 |

### Preamps

These need a power amp or a cabinet after them.

| Name | What it is |
|---|---|
| [Bassman Preamp](pedals/Preamps/Bassman%20Preamp/pedal.txt) | Fender 5F6-A |
| [JCM800 Preamp](pedals/Preamps/JCM800%20Preamp/pedal.txt) | Marshall 2203 |
| [JCM2000 Preamp](pedals/Preamps/JCM2000%20Preamp/pedal.txt) | Marshall DSL |
| [Rockerverb Preamp](pedals/Preamps/Rockerverb%20Preamp/pedal.txt) | Orange Rockerverb 50 |
| [IVP](pedals/Preamps/IVP/pedal.txt) | Solid state preamp from 1978, with a clean and a Tube Voice channel |
| [Figment Preamp](pedals/Preamps/Figment%20Preamp/pedal.txt) | PedalPCB's preamp with three JFETs |
| [Mofeta](pedals/Preamps/Mofeta/pedal.txt) | PedalPCB's Sunn Model T with JFETs. Both channels play at once: turn down the one you do not want |
| [TTTSNB Preamp](pedals/Preamps/TTTSNB%20Preamp/pedal.txt) | Mark IIC+ style preamp by N.E. Williams |
| [TTTSNB](pedals/Preamps/TTTSNB/pedal.txt) | The same with its EQ |

### Boosts and overdrives

| Name | What it is |
|---|---|
| [TS9](pedals/Boosts%20and%20overdrives/TS9/pedal.txt) | Ibanez Tube Screamer |
| [SD-1](pedals/Boosts%20and%20overdrives/SD-1/pedal.txt) | Boss Super Overdrive |
| [Blues Breaker](pedals/Boosts%20and%20overdrives/Blues%20Breaker/pedal.txt) | Marshall, 1992 |
| [Centaur](pedals/Boosts%20and%20overdrives/Centaur/pedal.txt) | Klon |
| [OCD](pedals/Boosts%20and%20overdrives/OCD/pedal.txt) | Fulltone, version 1.7 |
| [MOSFET Overdrive](pedals/Boosts%20and%20overdrives/MOSFET%20Overdrive/pedal.txt) | robine-spice's own design |
| [Bass Driver](pedals/Boosts%20and%20overdrives/Bass%20Driver/pedal.txt) | Bass preamp and overdrive with a clean blend. It has its own cabinet filter |

### Distortions

| Name | What it is |
|---|---|
| [Rat](pedals/Distortions/Rat/pedal.txt) | ProCo, with the LM308 |
| [Distortion+](pedals/Distortions/Distortion+/pedal.txt) | MXR |
| [Protolith](pedals/Distortions/Protolith/pedal.txt) | CMOS distortion after the Stone Grey |
| [B3K](pedals/Distortions/B3K/pedal.txt) | Bass overdrive with a clean blend |

### Fuzzes

Turn on **Pickup** for these (see [Use](#use)). It matters most for the Fuzz Face, Fuzz Factory, Special Porpoise, Woolly Mammoth and Flock.

| Name | What it is |
|---|---|
| [Fuzz Face](pedals/Fuzzes/Fuzz%20Face/pedal.txt) | From the sixties, with four pairs of germanium transistors and one of silicon, and smaller input capacitors for less bass |
| [Big Muff Triangle](pedals/Fuzzes/Big%20Muff%20Triangle/pedal.txt) | The first Big Muff, about 1971 |
| [Big Muff Ram's Head](pedals/Fuzzes/Big%20Muff%20Ram%27s%20Head/pedal.txt) | Violet, 1973 |
| [Big Muff Green Russian](pedals/Fuzzes/Big%20Muff%20Green%20Russian/pedal.txt) | From the nineties |
| [Kewpie Fuzz](pedals/Fuzzes/Kewpie%20Fuzz/pedal.txt) | Big Muff with three toggles |
| [Muffin Factory](pedals/Fuzzes/Muffin%20Factory/pedal.txt) | Big Muff with a choice of transistors and diodes and 20 DIP switches. Starts close to a Big Muff. With **Stage 1 Transistor** at Silicon, turn on **Clip 1 Comp**: without it the transistor gets hardly any current |
| [Pharaoh Supreme](pedals/Fuzzes/Pharaoh%20Supreme/pedal.txt) | Big Muff with six kinds of clipping, from germanium to none. LED and Bypass are about 10 dB louder than Silicon |
| [Pyrocumulus Fuzz](pedals/Fuzzes/Pyrocumulus%20Fuzz/pedal.txt) | Big Muff with bass and treble knobs |
| [Scythe](pedals/Fuzzes/Scythe/pedal.txt) | Silicon and germanium fuzz |
| [Squidward](pedals/Fuzzes/Squidward/pedal.txt) | Octave up |
| [Ungula](pedals/Fuzzes/Ungula/pedal.txt) | Germanium Big Muff with a mid control |
| [War Scythe](pedals/Fuzzes/War%20Scythe/pedal.txt) | Scythe, Squidward and Ungula in a row, each with a switch |
| [Fuzz Factory](pedals/Fuzzes/Fuzz%20Factory/pedal.txt) | Z.Vex. Squeals on purpose, though a real one does so at other settings |
| [Special Porpoise](pedals/Fuzzes/Special%20Porpoise/pedal.txt) | Also oscillates by itself |
| [Woolly Mammoth](pedals/Fuzzes/Woolly%20Mammoth/pedal.txt) | Z.Vex, for bass. Pinch gates it |
| [Brassmaster](pedals/Fuzzes/Brassmaster/pedal.txt) | Maestro, for bass, with an octave and a clean blend |
| [FZ-2](pedals/Fuzzes/FZ-2/pedal.txt) | Boss, 1993, with an octave and a clean boost |
| [Multibender](pedals/Fuzzes/Multibender/pedal.txt) | Tone Bender Mk I, Mk 1.5 and Mk II on one toggle, in silicon |
| [Superpercolator](pedals/Fuzzes/Superpercolator/pedal.txt) | Harmonic Percolator in silicon with a riff and a chord side, each with its own gain and level |
| [Transformer Octave](pedals/Fuzzes/Transformer%20Octave/pedal.txt) | Octavia |
| [Blender](pedals/Fuzzes/Blender/pedal.txt) | Octave fuzz with a clean blend |
| [Insurgent](pedals/Fuzzes/Insurgent/pedal.txt) | Octave fuzz with a gated oscillator |
| [Desolate Fuzz](pedals/Fuzzes/Desolate%20Fuzz/pedal.txt) | Gated, with two JFETs and an op-amp |
| [Nein Fuzz](pedals/Fuzzes/Nein%20Fuzz/pedal.txt) | With three JFETs |
| [Beatle Juice Fuzz](pedals/Fuzzes/Beatle%20Juice%20Fuzz/pedal.txt) | Two stages |
| [Flock](pedals/Fuzzes/Flock/pedal.txt) | Plays harmonies, see [below](#flock) |

### Compressors and filters

| Name | What it is |
|---|---|
| [Orange Squeezer](pedals/Compressors%20and%20filters/Orange%20Squeezer/pedal.txt) | Compressor |
| [Optical Compressor](pedals/Compressors%20and%20filters/Optical%20Compressor/pedal.txt) | Compressor around a photocell |
| [Cry Baby](pedals/Compressors%20and%20filters/Cry%20Baby/pedal.txt) | Wah |
| [Mu-Tron III](pedals/Compressors%20and%20filters/Mu-Tron%20III/pedal.txt) | Envelope filter, 1972 |
| [Bass Balls](pedals/Compressors%20and%20filters/Bass%20Balls/pedal.txt) | Envelope filter, Electro-Harmonix, 1978 |
| [TTTSNB EQ](pedals/Compressors%20and%20filters/TTTSNB%20EQ/pedal.txt) | Three movable bands and a graphic EQ, by N.E. Williams |
| [UniCab](pedals/Compressors%20and%20filters/UniCab/pedal.txt) | PedalPCB's analog cabinet simulator. Put it after a preamp or a distortion |

### Modulation

| Name | What it is |
|---|---|
| [Phase 90](pedals/Modulation/Phase%2090/pedal.txt) | MXR phaser |
| [Uni-Vibe](pedals/Modulation/Uni-Vibe/pedal.txt) | Phase shifter from the 1960s, with a lamp and photocells |
| [BF-2](pedals/Modulation/BF-2/pedal.txt) | Boss flanger, 1980 |
| [AF2](pedals/Modulation/AF2/pedal.txt) | Ibanez Airplane Flanger with its Taxi and Takeoff modes |
| [Chorus](pedals/Modulation/Chorus/pedal.txt) | With an MN3007 delay chip |
| [Tremolo](pedals/Modulation/Tremolo/pedal.txt) | With a JFET |
| [Optical Tremolo](pedals/Modulation/Optical%20Tremolo/pedal.txt) | With a photocell |
| [Ring Modulator](pedals/Modulation/Ring%20Modulator/pedal.txt) | Two transformers and a ring of four diodes |
| [OC-2](pedals/Modulation/OC-2/pedal.txt) | Boss octaver, for single notes ([drawing](https://thermionic-studios.com/wiki/index.php?title=OC-2)) |

### Delays and reverbs

| Name | What it is |
|---|---|
| [Analog Delay](pedals/Delays%20and%20reverbs/Analog%20Delay/pedal.txt) | Two MN3005 chips, 30 to 600 ms |
| [PT2399 Echo](pedals/Delays%20and%20reverbs/PT2399%20Echo/pedal.txt) | 41 to 614 ms |
| [Tape Echo](pedals/Delays%20and%20reverbs/Tape%20Echo/pedal.txt) | 60 ms to 1.2 s, with wow and flutter |
| [Echo Dream 2](pedals/Delays%20and%20reverbs/Echo%20Dream%202/pedal.txt) | Death By Audio, a modulated echo into a fuzz |
| [6G15](pedals/Delays%20and%20reverbs/6G15/pedal.txt) | Fender's spring reverb unit, 1961 |
| [Plate Reverb](pedals/Delays%20and%20reverbs/Plate%20Reverb/pedal.txt) | After Dattorro's paper of 1997 |
| [Room Reverb](pedals/Delays%20and%20reverbs/Room%20Reverb/pedal.txt) | Small room |
| [Ambient Reverb](pedals/Delays%20and%20reverbs/Ambient%20Reverb/pedal.txt) | Large and slow |

### Speaker or resistor

All the whole amps except the JC-120 and all the power amps have a **Speaker** button for what the output transformer drives. The list is the same in every amp, for guitar and bass, and each amp starts with what suits it. Under **Load**:

- **Resistor** is flat. Use it if your impulse response was recorded through a tube amp, since that already holds the lift that a speaker gives to the lows and highs.
- **Guitar 12 inch** is an average guitar speaker.
- **Green Beret, Veteran 30, Jensen P12R and Jensen C12N** are particular guitar speakers.
- **Bass 4x12, 8x10, 1x15 and 1x18** are bass cabinets. The 1x15 is a Jensen C15N in a cabinet with an opening, like the Portaflex.

**Cabinet** sets an open or a closed back for the four particular guitar speakers. The others have a fixed cabinet, so it is grey there. The number of speakers is not in the list because it hardly matters: at the same impedance, one, two or four of the same speaker behind a closed back differ by less than 1 dB. Another speaker, or an open back, changes the sound by several dB, mostly in the lows.

This only changes how the amp behaves. You still need a cabinet after it. The speakers' values are from data sheets and estimates.

### Flock

A fuzz that plays harmonies to single notes, not chords. It follows best with the neck pickup and **Pickup** on.

How high Track reaches and how fast it glides and drops are estimates, because they depend on the CD4046 chip in the pedal. The [CD4046 program](cd4046/README.md) measures a chip on a breadboard and writes the line for `pedal.txt`.

## Add a pedal

1. Scaffold a folder with `python tools/new_pedal.py "My Pedal" --template overdrive` (or open a starter schematic in [`ltspice/`](ltspice/README.md) and convert it with `python tools/import_ltspice.py`), or put in a robine-spice `.cir` file as it is.
2. Choose it from the menu. A mistake in the file is shown with its line number.
3. Optional: describe a face in `faceplate/faceplate.json` and run `python build.py face "Name"`. Without one the plugin draws a plain face and auto-places controls that omit coordinates.

[BUILDING_PEDALS.md](BUILDING_PEDALS.md) goes through it step by step (including the LTspice starter kit, `.include` parts library, live `--watch` workflow, and exporting existing pedals to LTspice), [PEDAL_FORMAT.md](PEDAL_FORMAT.md) lists everything a `pedal.txt` can hold, and [OPTIMIZATION.md](OPTIMIZATION.md) helps with large circuits.

A project keeps its own copy of `pedal.txt`. After editing the file, click the name at the top and then **Read this pedal's file again** — or turn on **Advanced → Auto-reload when pedal file changes** while developing a circuit.

## How accurate it is

The circuits are compared with the circuit simulator ngspice, and the difference is mostly well under 0.1 %. That shows that the circuit is solved correctly, not that it sounds like the real thing: almost none has been compared with a real pedal or amp, and the parts have typical values.

The plugin adds 31 samples of delay (0.65 ms at 48 kHz), which the music program makes up for.

## Checks

They need Python 3.10 or newer:

```
python -m pip install numpy scipy soundfile sounddevice pillow
python build.py render plugin
```

- `python check.py <name>` checks the engine, mostly against ngspice. It takes ngspice's library from [KiCad](https://www.kicad.org) or from the path in `NGSPICE_LIB`. Start with `devices`, `opamps`, `tubes` and `loud`.
- `python host.py <name>` checks the built plugin, on Windows only. Start with `sound`, `state` and `hands`.

The other names are the functions in those two files.

## Make a package

`python build.py package` (CLAP) and `python build.py package_vst3` (CLAP and VST3) write a zip to `out`, with the pedals that git knows. The version is in `src/plugin.cpp`. [The GitHub workflow](.github/workflows/build.yml) builds and tests the packages for all systems, and publishes a release for each `v*` tag.

## Files

| File | What it is |
|---|---|
| `src/engine.h`, `src/vec.h` | reads a pedal file and solves the circuit |
| `src/box.h` | everything around the circuit: knobs, stereo, pickups, the pedal folder |
| `src/plugin.cpp`, `src/ui*` | the plugin and its window |
| `src/render.cpp` | the engine as a command-line program |
| `build.py`, `CMakeLists.txt` | building and packaging |
| `check.py`, `reference.py`, `host.py`, `tests/` | the checks |
| [`ltspice/`](ltspice/README.md), `tools/`, `pedals/library/` | LTspice templates/symbols, importer/exporter/scaffolder/validator CLI tools, and shared `.include` parts library |
| [`impedance/`](impedance/README.md) | measures a guitar's impedance |
| [`cd4046/`](cd4046/README.md) | measures a CD4046 for the Flock |
| [`recordings/SF300/`](recordings/SF300/README.md), [`recordings/Echo Dream 2/`](recordings/Echo%20Dream%202/README.md) | what to record from the real pedals to compare with |

## Names and licence

Names of pedals, amps and their makers belong to their owners and are used only to say which circuit is described. Pedal Box is not made, approved or supported by any of them.

Pedal Box is under the [MIT licence](LICENSE). Other people's work in it is listed in [Third-party notices.txt](Third-party%20notices.txt).
