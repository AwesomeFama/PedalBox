# LTspice Starter Kit for Pedal Box

Open either starter schematic directly in LTspice, modify it into your pedal or amp, and import it into Pedal Box with one command.

## Files in this folder

| File | Purpose |
|---|---|
| `pedal_9v_template.asc` | Ready-to-run 9 V overdrive starter (9 V rail, 4.5 V `VB` bias, `IN`/`OUT` labels, `PB_JRC4558`, `Drive` & `Level` pots) |
| `amp_tube_template.asc` | Ready-to-run 300 V `12AX7` tube preamp starter (`B+` rail, `IN`/`OUT` labels, `Volume` pot, `.volts 5 80`) |
| `pedalbox.lib` | LTspice subcircuits & `.model`s matching `pedals/library/` (`PB_POT_*`, `PB_SW`, `PB_<opamp>`, `PB_<tube>`, discrete parts) |
| `pb_pot.asy` | Potentiometer symbol (`low`, `wiper`, `high`) — set Value to `PB_POT_B`, `PB_POT_15A`, `PB_POT_15C`, `PB_POT_A`, or `PB_POT_C` |
| `pb_switch.asy` | Toggle switch symbol (`Closed=1` closed, `Closed=0` open) |
| `pb_opamp.asy` | Lightweight 2-diode op-amp (`PB_TL072`, `PB_JRC4558`, `PB_NE5532`, `PB_LM308`, `PB_LM741`, `PB_RC4558`, `PB_OPA2134`) |
| `pb_triode.asy` | Preamp triode (`PB_12AX7`, `PB_ECC83`, `PB_12AT7`, `PB_12AU7`) |
| `pb_pentode.asy` | Power pentode (`PB_EL34`, `PB_6L6`, `PB_6V6`, `PB_EL84`) |

## Quick Workflow

1. **Copy a template** (keep it in `ltspice/`, or copy `pedalbox.lib` and `pb_*.asy` beside your schematic so LTspice finds them).
2. **Edit & simulate in LTspice**:
   - Name each `pb_pot` instance after the knob you want (e.g. `Drive`, `Tone`, `Level`).
   - Optionally set metadata as LTspice comments on the sheet: `; .pedal "My Drive"`, `; .about "..."`, `; .volts 5 80`.
   - Press **Run** to verify DC bias and waveforms.
3. **Convert to Pedal Box** (either directly from `.asc` if LTspice is installed, or from *View → SPICE Netlist* `.net`):
   ```bash
   python tools/import_ltspice.py ltspice/my_pedal.asc -o "pedals/Boosts and overdrives/My Pedal/pedal.txt"
   ```
4. **Live-edit loop (`--watch`)**:
   ```bash
   python tools/import_ltspice.py ltspice/my_pedal.asc -o "pedals/Boosts and overdrives/My Pedal/pedal.txt" --watch --check
   ```
   Every time you hit **Ctrl+S** in LTspice, `import_ltspice.py` re-exports the netlist, updates `pedal.txt`, and checks DC bias & stability. In the DAW, turn on **Advanced → Auto-reload when pedal file changes** (or click the reload bar) to hear every edit right away.
