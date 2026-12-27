PEDAL BOX @VERSION@

Plays guitar pedals and amps from their schematics. Each pedal is a text file in the "pedals" folder.


WHAT IT NEEDS

- 64-bit Windows (10 1607+), macOS (11+, Apple Silicon or Intel), or Linux (x86-64 or ARM64 with X11, Cairo and Pango), and a program that loads CLAP plugins.
- On x86-64: a processor with AVX2 (Intel Core since 2013 / Haswell, AMD Ryzen). On an older one the plugin does not load.


INSTALL

1. Close your music program.
2. Copy this whole "Pedal Box" folder to your CLAP folder:
       Windows: C:\Program Files\Common Files\CLAP  (or %LOCALAPPDATA%\Programs\Common\CLAP)
       macOS:   ~/Library/Audio/Plug-Ins/CLAP  (or /Library/Audio/Plug-Ins/CLAP)
       Linux:   ~/.clap                        (or /usr/lib/clap)
   Make the CLAP folder if it is not there. Keep "Pedal Box.clap" and "pedals" beside each other.
3. Start the program and scan for new plugins.

macOS blocks the plugin at first, because it is not signed with an Apple developer account. After step 2, run this in Terminal
(change the path if you copied it elsewhere):
       xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/CLAP/"Pedal Box"

So far it has been tried in a music program on Windows only. On macOS and Linux it has passed automatic plugin tests.

To remove it, delete the folder. One small file with your choices is in %APPDATA%\Pedal Box (Windows),
~/Library/Application Support/Pedal Box (macOS), or ~/.config/pedal-box (Linux).


USE

- Click the name at the top to choose a pedal.
- Drag a knob up or down. Shift moves it finely, double click resets it. Click a switch to flip it.
- Amps, preamps and bass amps need a cabinet after them, such as an impulse response loader. Without one they sound harsh.
- Set In once for your interface. The plugin takes digital full scale as 5 V peak. If your interface's instrument input clips
  at V volts peak, set In to 20 x log10(V / 5) dB: for 2.5 V that is -6 dB.
- Automation belongs to a place in the list of knobs, not to a knob's name. Draw it after choosing the pedal.


HOW CLOSE IT IS TO THE REAL THING

The plugin solves each circuit about as exactly as the circuit simulator ngspice. That does not show that a pedal sounds like
the real one: almost none of them has been compared with it.


NAMES AND LICENCES

Names of pedals, amps and their makers belong to their owners. They are used only to say which circuit is described.
Pedal Box is not made, approved or supported by any of them.

Pedal Box is free software under the MIT licence, in "Licence.txt".
Other people's work in this package is listed in "Third-party notices.txt".
