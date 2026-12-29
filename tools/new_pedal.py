#!/usr/bin/env python3
"""Scaffold a new ready-to-play Pedal Box pedal or amp folder in seconds.

Usage:
    python tools/new_pedal.py "My Drive" --template overdrive
    python tools/new_pedal.py "My Fuzz" --category Fuzzes --template fuzz
    python tools/new_pedal.py "My Preamp" --category Preamps --template jfet
    python tools/new_pedal.py "My Amp" --category "Guitar amps" --template tube-amp --ltspice
    python tools/new_pedal.py --list

Every generated pedal.txt uses `.include "parts"` and auto-placed controls so it is
short, clean, and ready to play and test immediately. Pure Python 3 standard library.
"""
import argparse
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PEDALS_DIR = ROOT / "pedals"
LTSPICE_DIR = ROOT / "ltspice"

TEMPLATES = {
    "overdrive": (
        "Boosts and overdrives",
        "pedal_9v_template.asc",
        """* {name} — 9 V soft-clipping overdrive starter
.pedal "{name}"
.version 1
.about "Hand-built 9 V overdrive"
.include "parts"
.in SRC
.out OUT

.knob Drive 0.5
.knob Tone  0.5
.knob Level 0.6

* +9 V supply and +4.5 V half-rail bias
V9   VCC 0  9
RB1  VCC VB 10k
RB2  VB  0  10k
CB   VB  0  47u

* Input coupling
RSOURCE SRC IN 1k
C1   IN  G1 22n
R1   G1  VB 510k

* Non-inverting op-amp soft-clipping stage
X1   G1  M1 CLIP VCC 0 JRC4558
R2   M1  F1 4.7k
C2   F1  0  47n
PDRV M1  CLIP CLIP 500k 15A Drive
R3   M1  CLIP 51k
C3   M1  CLIP 51p
D1   M1  CLIP 1N4148
D2   CLIP M1  1N4148

* Passive tone and level
R4   CLIP T1 1k
C4   T1  0  220n
PTONE T1 TW CLIP 20k B Tone
C5   TW  L1 1u
PLVL 0   OUT L1 100k 15A Level
RLOAD OUT 0 1Meg
""",
    ),
    "fuzz": (
        "Fuzzes",
        "pedal_9v_template.asc",
        """* {name} — two-transistor silicon fuzz starter
.pedal "{name}"
.version 1
.about "Hand-built two-transistor fuzz"
.include "parts"
.in SRC
.out OUT

.knob Fuzz   0.8
.knob Volume 0.6

* +9 V supply
V9 VCC 0 9

* Input coupling
RSOURCE SRC IN 1k
C1   IN  B1 2.2u

* Two-stage feedback-biased fuzz (Fuzz Face style)
R1   VCC C1 33k
R4   B1  E2 100k
Q1   C1  B1 0  BC549C
R2   VCC TAP 330
R3   TAP C2 8.2k
Q2   C2  C1 E2 BC549C
PFUZZ 0  FW E2 1k B Fuzz
C2   FW  0  20u

* Output coupling and level
C3   TAP VOL_H 10n
PVOL 0   OUT VOL_H 500k 15A Volume
RLOAD OUT 0 1Meg
""",
    ),
    "jfet": (
        "Preamps",
        "pedal_9v_template.asc",
        """* {name} — JFET gain stage preamp starter
.pedal "{name}"
.version 1
.about "Hand-built 9 V JFET preamp"
.include "parts"
.in SRC
.out OUT

.knob Gain   0.5
.knob Tone   0.5
.knob Volume 0.6

* +9 V supply
V9 VCC 0 9

* Input
RSOURCE SRC IN 1k
R1   IN  0  1Meg
C1   IN  G1 22n
R2   G1  0  1Meg

* J201 common-source gain stage
RD1  VCC D1 10k
J1   D1  G1 S1 J201
RS1  S1  0  1.5k
CS1  S1  0  10u

* Interstage gain pot
C2   D1  GH 22n
PGAIN 0  G2 GH 100k 15A Gain

* Second J201 stage
RD2  VCC D2 10k
J2   D2  G2 S2 J201
RS2  S2  0  1.5k
C3   D2  TH 22n

* Simple treble roll-off & output level
PTONE T1 TW TH 100k B Tone
CT   T1  0  4.7n
PVOL 0   OUT TW 100k 15A Volume
RLOAD OUT 0 1Meg
""",
    ),
    "tube-amp": (
        "Guitar amps",
        "amp_tube_template.asc",
        """* {name} — tube preamp + reactive 8-ohm speaker load starter
.pedal "{name}"
.version 1
.about "Hand-built tube circuit starter (needs a cabinet IR after it)"
.size 119 94
.volts 5 80
.include "parts"
.include "speakers-8"
.in SRC
.out OUT

.knob Gain   0.5
.knob Volume 0.5

* B+ supply
VB+ B+ 0 300

* Input
RSOURCE SRC IN 1k
RGRID IN 0  1Meg
RSTOP IN G1 68k

* First 12AX7 gain stage
RP1  B+  P1 100k
U1   P1  G1 K1 12AX7
RK1  K1  0  1.5k
CK1  K1  0  22u

* Gain control into second 12AX7 stage
C1   P1  GH 22n
PGAIN 0  G2 GH 1Meg 15A Gain
RP2  B+  P2 100k
U2   P2  G2 K2 12AX7
RK2  K2  0  1.5k

* Output volume into ideal transformer + 8-ohm speaker menu (from speakers-8)
C2   P2  VH 22n
PVOL 0   DRV VH 1Meg 15A Volume
RDRV DRV 0  1Meg
EOT  OUT 0  DRV 0 0.25
""",
    ),
    "blank": (
        "Boosts and overdrives",
        "pedal_9v_template.asc",
        """* {name}
.pedal "{name}"
.version 1
.about "Custom circuit"
.include "parts"
.in SRC
.out OUT

.knob Level 0.5

V9 VCC 0 9
RSOURCE SRC IN 1k
PLVL 0 OUT IN 100k 15A Level
RLOAD OUT 0 1Meg
""",
    ),
}


def list_categories():
    if not PEDALS_DIR.is_dir():
        return []
    cats = []
    for p in sorted(PEDALS_DIR.iterdir()):
        if p.is_dir() and p.name.lower() != "library" and not (p / "pedal.txt").is_file():
            cats.append(p.name)
    return cats


def main():
    ap = argparse.ArgumentParser(description="Scaffold a new Pedal Box pedal/amp folder.")
    ap.add_argument("name", nargs="?", help='Pedal display & folder name (e.g. "My Fuzz")')
    ap.add_argument("-t", "--template", choices=sorted(TEMPLATES.keys()), default="overdrive",
                    help="Starter circuit template (default: overdrive)")
    ap.add_argument("-c", "--category", default="", help="Category folder under pedals/ (defaults to template's category)")
    ap.add_argument("--ltspice", action="store_true", help="Also copy a matching starter .asc schematic into ltspice/")
    ap.add_argument("--force", action="store_true", help="Overwrite an existing pedal.txt")
    ap.add_argument("--list", action="store_true", help="List available templates and categories")
    args = ap.parse_args()

    if args.list:
        print("Templates:")
        for k, (cat, _, _) in TEMPLATES.items():
            print(f"  {k:12s} (default category: {cat})")
        print("\nExisting categories in pedals/:")
        for c in list_categories():
            print(f"  {c}")
        return

    if not args.name:
        ap.error("please provide a pedal name (or run with --list)")

    default_cat, asc_name, body = TEMPLATES[args.template]
    category = args.category or default_cat
    dest_dir = PEDALS_DIR / category / args.name
    dest_file = dest_dir / "pedal.txt"

    if dest_file.exists() and not args.force:
        sys.exit(f"error: {dest_file} already exists (use --force to overwrite)")

    dest_dir.mkdir(parents=True, exist_ok=True)
    dest_file.write_text(body.format(name=args.name), encoding="utf-8")
    print(f"Created {dest_file}")

    if args.ltspice:
        slug = re.sub(r"[^A-Za-z0-9]+", "_", args.name).strip("_").lower() or "my_pedal"
        src_asc = LTSPICE_DIR / asc_name
        dst_asc = LTSPICE_DIR / f"{slug}.asc"
        if src_asc.is_file():
            txt = src_asc.read_text(encoding="utf-8")
            txt = re.sub(r';\.pedal "[^"]*"', f';.pedal "{args.name}"', txt)
            dst_asc.write_text(txt, encoding="utf-8")
            print(f"Created {dst_asc}")
            print(f"\nLive-edit from LTspice:")
            print(f'  python tools/import_ltspice.py "{dst_asc}" -o "{dest_file}" --watch --check')

    print(f"\nValidate & check DC bias:")
    print(f'  python tools/test_pedal.py "{dest_file}" --op')


if __name__ == "__main__":
    main()
