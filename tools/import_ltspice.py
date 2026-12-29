#!/usr/bin/env python3
"""Convert an LTspice (.asc / .net / .cir) or KiCad SPICE netlist into a Pedal Box pedal.txt.

Usage:
    python tools/import_ltspice.py ltspice/my_pedal.asc -o "pedals/Boosts and overdrives/My Pedal/pedal.txt"
    python tools/import_ltspice.py circuit.net -o "pedals/Boosts and overdrives/My Pedal/pedal.txt" --name "My Drive"
    python tools/import_ltspice.py ltspice/my_pedal.asc -o "pedals/Boosts and overdrives/My Pedal/pedal.txt" --watch --check

Supports:
  - Direct .asc input (runs LTspice -netlist automatically if LTspice is installed)
  - Pedal Box LTspice kit symbols (PB_POT_*, PB_SW, PB_<opamp>, PB_<triode>, PB_<pentode>)
  - Standard LTspice opamp2 symbols (reordered to Pedal Box's plus minus out vcc vee pin order)
  - KiCad SPICE netlists (.title, .control/.endc blocks, Net-(...) node names)
  - Shared pedals/library (.include "parts") and auto-placed controls (or --standalone)
  - --watch mode for live Ctrl+S editing in LTspice

Pure Python 3 standard library.
"""
import argparse
import math
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Lightweight 2-diode op-amp subcircuits matching pedals/library/opamps.txt.
OPAMP_SPECS = {
    # name_lower: (headroom_hi, headroom_lo, cgain, gout, note)
    "tl071":   (2.1, 2.1, "6.366e-11", "0.01",     "TL07x JFET op-amp, ~2.5 MHz"),
    "tl072":   (2.1, 2.1, "6.366e-11", "0.01",     "TL072 JFET op-amp, ~2.5 MHz"),
    "tl074":   (2.1, 2.1, "6.366e-11", "0.01",     "TL074 JFET op-amp, ~2.5 MHz"),
    "tl082":   (2.1, 2.1, "6.366e-11", "0.01",     "TL082 JFET op-amp, ~2.5 MHz"),
    "tl051":   (2.0, 2.0, "5.305e-11", "0.01",     "TL051 JFET op-amp, ~3 MHz"),
    "tl022":   (1.3, 1.3, "3.183e-10", "0.01333",  "TL022 low-power op-amp, ~0.5 MHz"),
    "jrc4558": (1.8, 1.8, "5.305e-11", "0.01",     "JRC4558 / NJM4558, ~3 MHz"),
    "njm4558": (1.8, 1.8, "5.305e-11", "0.01",     "NJM4558 / JRC4558, ~3 MHz"),
    "rc4558":  (1.6, 1.6, "5.305e-11", "0.01",     "RC4558, ~3 MHz"),
    "ne5532":  (2.1, 2.1, "1.592e-11", "0.01",     "NE5532, ~10 MHz"),
    "lm308":   (1.02, 1.03, "3e-11", "0.004",      "LM308, ~0.48 MHz, slew rate 0.2 V/us up and 0.29 V/us down"),
    "lm741":   (2.2, 1.9, "1.592e-10", "0.01333",  "LM741 / uA741, ~1 MHz"),
    "ua741":   (2.2, 1.9, "1.592e-10", "0.01333",  "uA741 / LM741, ~1 MHz"),
    "lf356":   (2.6, 2.6, "3.183e-11", "0.01",     "LF356 JFET op-amp, ~5 MHz"),
    "mc33172": (1.4, 1.4, "8.84e-11",  "0.003333", "MC33172, ~1.8 MHz"),
    "op07":    (2.0, 2.0, "2.653e-10", "0.01",     "OP07, ~0.6 MHz"),
    "opa2134": (1.5, 1.5, "1.989e-11", "0.01",     "OPA2134, ~8 MHz"),
    "opamp2":  (1.8, 1.8, "5.305e-11", "0.01",     "Generic 3 MHz op-amp"),
}

# The LM308 is slow enough to hear, so it has an input pair with a limited current.
LM308_LINES = [
    "Rin plus minus 4e7",
    "Itail 0 tail 1.47e-05",
    "Epair p 0 plus minus 1",
    "Dp tail p opamp_pair",
    "Dn tail n opamp_pair",
    "Vn n 0 -0.01458",
    "Fpair 0 stage Vn 1",
    "Irest stage 0 8.7e-06",
    "Rstage stage 0 3.316e9",
    "Cstage stage 0 3e-11",
    "Vhigh vcc top 1.02",
    "Dhigh stage top opamp_limit",
    "Vlow bottom vee 1.03",
    "Dlow bottom stage opamp_limit",
    "Gout 0 out stage out 0.004",
    ".ends",
]

PB_TRIODES = {"12ax7", "ecc83", "12at7", "ecc81", "12au7", "ecc82", "12bh7", "6sl7"}
PB_PENTODES = {"el34", "el34pair", "el84", "el84pair", "6l6", "6l6pair", "5881", "6v6", "6v6pair", "kt66", "kt77", "6550", "6k6"}

PB_POT_TAPERS = {
    "pb_pot_b":   "B",
    "pb_pot_15a": "15A",
    "pb_pot_15c": "15C",
    "pb_pot_a":   "A",
    "pb_pot_c":   "C",
    "pb_pot":     "B",
}

GENERIC_POT_SUBCKTS = {"pot", "potentiometer", "pot_lin", "pot_log", "pot_antilog", "pot_audio", "pot_revlog"}

SKIP_DIRECTIVES = {
    ".tran", ".ac", ".dc", ".op", ".noise", ".tf", ".sens", ".title",
    ".step", ".meas", ".measure", ".four", ".save", ".plot", ".print",
    ".backanno", ".options", ".option", ".opt", ".ic", ".nodeset",
    ".wave", ".lib", ".inc", ".include", ".func", ".temp", ".global", ".end",
}

UNIT_MULT = {
    "f": 1e-15, "p": 1e-12, "n": 1e-9, "u": 1e-6, "m": 1e-3,
    "k": 1e3, "meg": 1e6, "g": 1e9, "t": 1e12,
}


def read_text_auto(path: Path) -> str:
    raw = path.read_bytes()
    if raw.startswith(b"\xff\xfe") or raw.startswith(b"\xfe\xff"):
        return raw.decode("utf-16")
    if raw.startswith(b"\xef\xbb\xbf"):
        return raw[3:].decode("utf-8")
    if b"\x00" in raw[:200]:
        return raw.decode("utf-16-le", errors="replace")
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("cp1252", errors="replace")


def norm_units(tok: str) -> str:
    s = tok.replace("\u00b5", "u").replace("\u03bc", "u").replace("\u03a9", "")
    s = re.sub(r"(?i)(?<=[0-9])ohms?\b", "", s)
    return s


def sanitize_node(node: str) -> str:
    """Make KiCad/LTspice node names safe for Pedal Box's tokenizer (no parens/commas/slashes)."""
    if node.lower() in ("0", "gnd"):
        return "0"
    s = node.strip()
    if s.startswith("/"):
        s = s[1:] or "N"
    s = re.sub(r"[(),/\s]+", "_", s).strip("_")
    return s or "N"


def clean_inst_name(raw: str) -> str:
    """Strip LTspice's X§ prefix (inserted when an X-symbol is renamed, e.g. X§Drive -> Drive)."""
    if "\u00a7" in raw:
        return raw.split("\u00a7", 1)[1]
    if len(raw) > 1 and raw[0] in ("X", "x"):
        return raw[1:]
    return raw


def parse_spice_num(s: str):
    s = norm_units(s).strip()
    m = re.match(r"^([+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)([a-zA-Z]*)$", s)
    if not m:
        return None
    val = float(m.group(1))
    suf = m.group(2).lower()
    if not suf or suf in ("v", "a", "h", "hz", "s"):
        return val
    if suf.startswith("meg"):
        return val * 1e6
    if suf[0] in UNIT_MULT:
        return val * UNIT_MULT[suf[0]]
    return None


def fmt_num(v: float) -> str:
    av = abs(v)
    if av == 0:
        return "0"
    for scale, suf in ((1e6, "Meg"), (1e3, "k"), (1.0, ""), (1e-3, "m"), (1e-6, "u"), (1e-9, "n"), (1e-12, "p")):
        if av >= scale * 0.9999:
            return f"{v / scale:g}{suf}"
    return f"{v:g}"


def split_tokens(line: str):
    """Split SPICE line while keeping quoted strings and stripping ; comments."""
    out, cur, in_q = [], [], False
    for ch in line:
        if ch == '"':
            in_q = not in_q
            cur.append(ch)
        elif not in_q and ch == ";":
            break
        elif not in_q and ch.isspace():
            if cur:
                out.append("".join(cur))
                cur = []
        else:
            cur.append(ch)
    if cur:
        out.append("".join(cur))
    return out


def eval_braced(expr: str, params: dict) -> str:
    """Substitute {param} or simple arithmetic {a*b} using collected .param constants."""
    def repl(m):
        inner = m.group(1).strip()
        if inner.lower() in params:
            return fmt_num(params[inner.lower()])
        env = {k: v for k, v in params.items()}
        env.update({"pi": math.pi, "sqrt": math.sqrt, "exp": math.exp, "log": math.log})
        def sub_num(nm):
            val = parse_spice_num(nm.group(0))
            return repr(val) if val is not None else nm.group(0)
        expr_py = re.sub(r"\b\d+(?:\.\d+)?(?:meg|[fpnumkgt])\b", sub_num, inner, flags=re.I)
        try:
            res = eval(expr_py.lower(), {"__builtins__": {}}, env)
            if isinstance(res, (int, float)) and math.isfinite(res):
                return fmt_num(float(res))
        except Exception:
            pass
        return m.group(0)
    return re.sub(r"\{([^}]+)\}", repl, expr)


def make_opamp_subckt(name: str, ltspice_pins: bool) -> str:
    hi, lo, cg, go, note = OPAMP_SPECS[name.lower()]
    pins = "plus minus vcc vee out" if ltspice_pins else "plus minus out vcc vee"
    if name.lower() == "lm308":
        return "\n".join([
            f"* {note} (Pedal Box model; pin order: {pins})",
            f".subckt {name} {pins}",
            *LM308_LINES,
            ".model opamp_pair D IS=1e-15 N=1.517",
        ])
    return "\n".join([
        f"* {note} (Pedal Box lightweight 2-diode model; pin order: {pins})",
        f".subckt {name} {pins}",
        "Rin plus minus 1e9",
        "Ggain 0 stage plus minus 1m",
        "Rgain stage 0 1e8",
        f"Cgain stage 0 {cg}",
        f"Vhigh vcc top {hi}",
        "Dhigh stage top opamp_limit",
        f"Vlow bottom vee {lo}",
        "Dlow bottom stage opamp_limit",
        f"Gout 0 out stage out {go}",
        ".ends",
    ])


def grid_positions(count: int, width: float, height: float):
    """Auto-lay out knobs/switches cleanly in rows on the pedal face (mm, origin at center)."""
    if count == 0:
        return []
    cols = min(count, 4 if width >= 100 else 3)
    rows = math.ceil(count / cols)
    top_y = height * 0.28 if rows > 1 else height * 0.22
    step_y = min(26.0, (height * 0.50) / max(rows - 1, 1)) if rows > 1 else 0.0
    pos = []
    for idx in range(count):
        r, c = divmod(idx, cols)
        in_row = min(cols, count - r * cols)
        span_x = (width - 24.0) * (in_row - 1) / max(cols - 1, 1) if in_row > 1 else 0.0
        x = -span_x / 2.0 + (span_x * c / (in_row - 1) if in_row > 1 else 0.0)
        y = top_y - r * step_y
        pos.append((round(x, 1), round(y, 1)))
    return pos


def extract_meta_comments(text: str) -> dict:
    """Extract optional Pedal Box metadata from schematic/netlist comments:
    ; .pedal "Name"   |   ; .about "Text"   |   ; .volts 5 80   |   ; .include "speakers-8"
    """
    meta = {"includes": []}
    for raw in text.splitlines():
        s = raw.strip()
        # Match LTspice .asc TEXT lines ("TEXT x y Align Size ;.pedal ...") or plain comment lines ("* .pedal ...")
        m = re.match(r"^(?:TEXT\s+\S+\s+\S+\s+\S+\s+\S+\s+)?[*;]\s*(\.(?:pedal|about|volts|include|inc)\b.*)$", s, re.I)
        if not m:
            continue
        directive = m.group(1).strip()
        toks = split_tokens(directive)
        if not toks:
            continue
        k = toks[0].lower()
        if k == ".pedal" and len(toks) >= 2:
            meta["name"] = toks[1].strip('"')
        elif k == ".about" and len(toks) >= 2:
            meta["about"] = toks[1].strip('"')
        elif k == ".volts" and len(toks) >= 2:
            try:
                meta["volts_in"] = float(toks[1])
                meta["volts_out"] = float(toks[2]) if len(toks) >= 3 else float(toks[1])
            except ValueError:
                pass
        elif k in (".include", ".inc") and len(toks) >= 2:
            meta["includes"].append(toks[1].strip('"'))
    return meta


def find_ltspice_exe(user_path: str = "") -> Path | None:
    if user_path:
        p = Path(user_path)
        return p if p.is_file() else None
    for cand in ("LTspice", "LTspice.exe", "XVIIx64.exe", "XVIIx86.exe"):
        found = shutil.which(cand)
        if found:
            return Path(found)
    if sys.platform == "win32":
        roots = [
            Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "ADI" / "LTspice" / "LTspice.exe",
            Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "ADI" / "LTspice" / "LTspice.exe",
            Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "LTC" / "LTspiceXVII" / "XVIIx64.exe",
            Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "LTC" / "LTspiceIV" / "scad3.exe",
        ]
        for p in roots:
            if p.is_file():
                return p
    elif sys.platform == "darwin":
        p = Path("/Applications/LTspice.app/Contents/MacOS/LTspice")
        if p.is_file():
            return p
    return None


def export_asc_to_net(asc_path: Path, ltspice_exe: Path) -> Path:
    r = subprocess.run([str(ltspice_exe), "-netlist", str(asc_path)], capture_output=True, text=True)
    net_path = asc_path.with_suffix(".net")
    if r.returncode != 0 or not net_path.is_file():
        msg = (r.stderr or r.stdout).strip()
        raise RuntimeError(f"LTspice -netlist failed for {asc_path}: {msg or 'no .net produced'}")
    return net_path


def convert(text: str, name: str, in_node: str, out_node: str,
            volts_in: float = 5.0, volts_out: float = 5.0, about: str = "",
            standalone: bool = False, keep_opamp2_pins: bool = False,
            keep_vendor_opamps: bool = False, extra_includes=()):
    meta = extract_meta_comments(text)
    if not about:
        about = meta.get("about", "Imported from LTspice")

    raw_lines = text.splitlines()
    # Join '+' continuation lines while tracking starting 1-based line number
    logical = []
    for lineno, raw in enumerate(raw_lines, 1):
        s = raw.rstrip()
        if s.startswith("+") and logical and not logical[-1][1].lstrip().startswith("*"):
            logical[-1] = (logical[-1][0], logical[-1][1] + " " + s[1:].strip())
        else:
            logical.append((lineno, s))

    title = ""
    if logical and logical[0][1].startswith("*"):
        title = logical[0][1].lstrip("* ").strip()

    # Pass 1: collect .param values
    params = {}
    for lineno, line in logical:
        toks = split_tokens(line)
        if not toks:
            continue
        if toks[0].lower() == ".param":
            rest = line[line.lower().find(".param") + 6:]
            for m in re.finditer(r"([A-Za-z_]\w*)\s*=\s*([^\s,;]+)", rest):
                val = parse_spice_num(m.group(2))
                if val is not None:
                    params[m.group(1).lower()] = val

    warnings = []
    skipped_dirs = set()
    body_lines = []
    models_lines = []
    subckt_lines = []
    knobs = []          # list of (knob_name, start)
    known_knobs = set()
    switches = []       # list of (sw_name, start_pos, positions)
    known_switches = set()
    injected_opamps = {}  # lower_name -> original_name
    used_lib = set()      # which pedals/library/*.txt categories are needed
    need_opamp_limit = False

    def add_knob(kname: str, start: float = 0.5):
        if kname.lower() not in known_knobs:
            known_knobs.add(kname.lower())
            knobs.append((kname, start))

    def add_switch(sname: str, start_pos: str, positions):
        if sname.lower() not in known_switches:
            known_switches.add(sname.lower())
            switches.append((sname, start_pos, list(positions)))

    in_skip_subckt = None
    in_user_subckt = False
    in_control_block = False
    detected_in = sanitize_node(in_node) if in_node else ""
    detected_out = sanitize_node(out_node) if out_node else ""
    all_nodes = set()
    has_rload = False
    has_rsource = False
    defined_models = set()

    for lineno, line in (logical[1:] if title else logical):
        stripped = line.strip()
        if not stripped:
            continue
        if stripped.startswith("*"):
            if not in_skip_subckt and not in_control_block:
                (subckt_lines if in_user_subckt else body_lines).append(stripped)
            continue

        work = eval_braced(stripped, params)
        toks = split_tokens(work)
        if not toks:
            continue
        k = toks[0].lower()

        if in_control_block:
            if k == ".endc":
                in_control_block = False
            continue
        if k == ".control":
            in_control_block = True
            skipped_dirs.add(".control")
            continue

        if in_skip_subckt is not None:
            if k == ".ends":
                in_skip_subckt = None
            continue

        if k.startswith("."):
            if k in SKIP_DIRECTIVES or k == ".param":
                skipped_dirs.add(k)
                continue
            if k == ".model":
                norm = " ".join(norm_units(t) for t in toks)
                m_lv = re.search(r"(?i)\blevel\s*=\s*(\S+)", norm)
                if m_lv and m_lv.group(1) not in ("1", "1.0"):
                    warnings.append(f"line {lineno}: MOSFET LEVEL={m_lv.group(1)} is not supported (only LEVEL=1); check {toks[1]}")
                if len(toks) >= 2:
                    defined_models.add(toks[1].lower())
                models_lines.append(norm)
                continue
            if k == ".subckt":
                sname = toks[1].lower() if len(toks) >= 2 else ""
                base = sname[3:] if sname.startswith("pb_") else sname
                if (base in OPAMP_SPECS and not keep_vendor_opamps) or sname in PB_POT_TAPERS or sname == "pb_sw" or sname in GENERIC_POT_SUBCKTS or (sname.startswith("pb_") and (base in PB_TRIODES or base in PB_PENTODES)):
                    in_skip_subckt = sname
                    if base in OPAMP_SPECS and not sname.startswith("pb_"):
                        warnings.append(f"line {lineno}: replaced vendor .subckt {toks[1]} with Pedal Box lightweight 2-diode op-amp model")
                    continue
                in_user_subckt = True
                subckt_lines.append(" ".join(norm_units(t) for t in toks))
                continue
            if k == ".ends":
                in_user_subckt = False
                subckt_lines.append(".ends")
                continue
            warnings.append(f"line {lineno}: unrecognized directive '{toks[0]}' skipped")
            continue

        if "{" in work:
            warnings.append(f"line {lineno}: unresolved expression in '{work}' (replace with a fixed value or P pot)")

        kind = toks[0][0].upper()
        target = subckt_lines if in_user_subckt else body_lines

        if kind == "B":
            warnings.append(f"line {lineno}: behavioral source '{toks[0]}' (B-source) is NOT supported in Pedal Box; replace with E/G/F or built-in U/T tube/device models")
            target.append(f"* UNSUPPORTED (line {lineno}): {work}")
            continue
        if kind == "W" or (kind == "S" and len(toks) >= 5 and toks[4].lower() not in ("on", "off")):
            warnings.append(f"line {lineno}: voltage/current-controlled switch '{toks[0]}' is NOT supported; replace with a Pedal Box S switch + .switch or JFET/MOSFET")
            target.append(f"* UNSUPPORTED (line {lineno}): {work}")
            continue

        # Voltage sources
        if kind == "V" and not in_user_subckt:
            vname = toks[0]
            n1, n2 = sanitize_node(toks[1]), sanitize_node(toks[2])
            rest_join = " ".join(toks[3:])
            is_ac_input = (
                bool(re.search(r"(?i)\bAC\b", rest_join))
                or vname.lower() in ("vin", "v_in", "v_vin", "vsrc", "vsig", "vguitar", "vinput")
                or (n1.lower() in ("in", "vin", "input", "src") and n2 == "0")
            )
            rest_norm = re.sub(r"(?i)\bSINE\s*\(", "SIN(", rest_join)
            if is_ac_input:
                if not detected_in:
                    detected_in = n1 if n2 == "0" else n2
                target.append(f"* Input source '{vname}' replaced by .in {detected_in} (was: {work})")
                continue
            rser = None
            clean_rest = []
            for t in split_tokens(rest_norm):
                m_rs = re.match(r"(?i)^rser=(.+)$", t)
                if m_rs:
                    rser = norm_units(m_rs.group(1))
                elif t.lower() != "dc":
                    clean_rest.append(norm_units(t))
            val_str = " ".join(clean_rest) if clean_rest else "0"
            if rser and (parse_spice_num(rser) or 0) > 0:
                mid = f"{vname}_int"
                target.append(f"{vname} {mid} {n2} {val_str}")
                target.append(f"R_{vname}_ser {mid} {n1} {rser}")
            else:
                target.append(f"{vname} {n1} {n2} {val_str}")
            all_nodes.update([n1, n2])
            continue

        # Passive R, C, L, I
        if kind in ("R", "C", "L", "I") and len(toks) >= 4:
            pname = toks[0]
            n1, n2 = sanitize_node(toks[1]), sanitize_node(toks[2])
            pval = norm_units(toks[3])
            all_nodes.update([n1, n2])
            if pname.lower() == "rsource":
                has_rsource = True
            rser = rpar = cpar = None
            for extra in toks[4:]:
                el = extra.lower()
                if el.startswith("rser="):
                    rser = norm_units(extra.split("=", 1)[1])
                elif el.startswith("rpar="):
                    rpar = norm_units(extra.split("=", 1)[1])
                elif el.startswith("cpar="):
                    cpar = norm_units(extra.split("=", 1)[1])
                elif el.startswith(("m=", "temp=", "tc")):
                    warnings.append(f"line {lineno}: parameter '{extra}' on {pname} ignored; fold into value manually if needed")
            if rser and (parse_spice_num(rser) or 0) > 0:
                mid = f"{pname}_int"
                target.append(f"{pname} {n1} {mid} {pval}")
                target.append(f"R_{pname}_ser {mid} {n2} {rser}")
            else:
                target.append(f"{pname} {n1} {n2} {pval}")
            if rpar and (parse_spice_num(rpar) or 0) > 0:
                target.append(f"R_{pname}_par {n1} {n2} {rpar}")
            if cpar and (parse_spice_num(cpar) or 0) > 0:
                target.append(f"C_{pname}_par {n1} {n2} {cpar}")
            if kind == "R" and detected_out and {n1.lower(), n2.lower()} == {detected_out.lower(), "0"}:
                has_rload = True
            continue

        # Subcircuit instances X
        if kind == "X" and len(toks) >= 4:
            kv = {}
            pos_toks = [toks[0]]
            for t in toks[1:]:
                if "=" in t:
                    ek, ev = t.split("=", 1)
                    kv[ek.lower()] = norm_units(ev)
                else:
                    pos_toks.append(t)
            xname = pos_toks[0]
            xnodes = [sanitize_node(n) for n in pos_toks[1:-1]]
            xmodel = pos_toks[-1]
            xl = xmodel.lower()
            all_nodes.update(xnodes)

            # Pedal Box LTspice pot symbol (pin order already low wiper high)
            if xl in PB_POT_TAPERS and len(xnodes) == 3:
                rtot = kv.get("rtot", kv.get("r", kv.get("val", "100k")))
                wiper = parse_spice_num(kv.get("wiper", kv.get("pos", "0.5")))
                wiper = 0.5 if wiper is None else max(0.0, min(1.0, wiper))
                taper = kv.get("taper", PB_POT_TAPERS[xl]).upper()
                if taper not in ("A", "B", "C", "15A", "15C"):
                    taper = PB_POT_TAPERS[xl]
                kname = kv.get("knob", clean_inst_name(xname))
                pname = "P" + re.sub(r"\W+", "_", kname)
                add_knob(kname, wiper)
                qknob = f'"{kname}"' if " " in kname else kname
                target.append(f"{pname} {xnodes[0]} {xnodes[1]} {xnodes[2]} {rtot} {taper} {qknob}")
                continue

            # Pedal Box LTspice switch symbol
            if xl == "pb_sw" and len(xnodes) == 2:
                closed = parse_spice_num(kv.get("closed", "1"))
                start_pos = "On" if (closed is None or closed > 0.5) else "Off"
                sname = kv.get("switch", clean_inst_name(xname))
                spart = "S" + re.sub(r"\W+", "_", sname)
                add_switch(sname, start_pos, ("Off", "On"))
                qsw = f'"{sname}"' if " " in sname else sname
                target.append(f'{spart} {xnodes[0]} {xnodes[1]} {qsw} "On"')
                continue

            # Generic LTspice potentiometer subcircuit (usually high wiper low)
            if xl in GENERIC_POT_SUBCKTS and len(xnodes) == 3:
                rtot = kv.get("rtot", kv.get("r", kv.get("val", kv.get("value", "100k"))))
                wiper = parse_spice_num(kv.get("wiper", kv.get("pos", "0.5")))
                wiper = 0.5 if wiper is None else max(0.0, min(1.0, wiper))
                taper = "15A" if ("log" in xl or "audio" in xl) else "15C" if "anti" in xl or "rev" in xl else "B"
                kname = clean_inst_name(xname)
                add_knob(kname, wiper)
                target.append(f"P{kname} {xnodes[2]} {xnodes[1]} {xnodes[0]} {rtot} {taper} {kname}   ; check pin order: low wiper high")
                continue

            # Pedal Box LTspice tube symbols (PB_12AX7, PB_EL34, etc.)
            if xl.startswith("pb_"):
                base = xl[3:]
                if base in PB_TRIODES and len(xnodes) == 3:
                    uname = "U" + re.sub(r"\W+", "_", clean_inst_name(xname))
                    used_lib.add("tubes")
                    target.append(f"{uname} {xnodes[0]} {xnodes[1]} {xnodes[2]} {base.upper()}")
                    continue
                if base in PB_PENTODES and len(xnodes) == 4:
                    uname = "U" + re.sub(r"\W+", "_", clean_inst_name(xname))
                    used_lib.add("tubes")
                    target.append(f"{uname} {xnodes[0]} {xnodes[1]} {xnodes[2]} {xnodes[3]} {base.upper()}")
                    continue
                if base in OPAMP_SPECS and not keep_vendor_opamps:
                    injected_opamps[base] = base.upper()
                    used_lib.add("opamps")
                    need_opamp_limit = True
                    inst = "X" + re.sub(r"\W+", "_", clean_inst_name(xname))
                    target.append(f"{inst} {' '.join(xnodes)} {base.upper()}")
                    continue

            # Recognized op-amp (standard LTspice opamp2 order: plus minus vcc vee out)
            if xl in OPAMP_SPECS and not keep_vendor_opamps:
                injected_opamps[xl] = xmodel.upper()
                used_lib.add("opamps")
                need_opamp_limit = True
                inst = "X" + re.sub(r"\W+", "_", clean_inst_name(xname))
                if len(xnodes) == 5:
                    if not keep_opamp2_pins:
                        # Reorder opamp2 (plus minus vcc vee out) -> Pedal Box (plus minus out vcc vee)
                        xnodes = [xnodes[0], xnodes[1], xnodes[4], xnodes[2], xnodes[3]]
                else:
                    warnings.append(f"line {lineno}: op-amp {xname} ({xmodel}) has {len(xnodes)} pins; expected 5")
                target.append(f"{inst} {' '.join(xnodes)} {xmodel.upper()}")
                continue

            # Tube subcircuit hint for third-party Koren tube subckts
            if re.search(r"(12a[txu]7|ecc8[123]|el34|el84|6l6|6v6|kt[678]8|6550)", xl):
                warnings.append(f"line {lineno}: '{xname}' calls tube subckt '{xmodel}'; use pb_triode/pb_pentode or replace with native U part + .include \"tubes\"")
            inst = "X" + re.sub(r"\W+", "_", clean_inst_name(xname))
            target.append(f"{inst} {' '.join(xnodes)} {xmodel}")
            continue

        # General parts (D, Q, J, M, U, T, K, E, G, F, etc.)
        norm_toks = [norm_units(t) for t in toks]
        # Sanitize node arguments based on part kind
        n_nodes = {"D": 2, "Q": 3, "J": 3, "T": 3, "M": 4, "E": 4, "G": 4, "F": 2}.get(kind, 0)
        if kind == "U":
            n_nodes = max(0, len(norm_toks) - 2)
        for idx in range(1, min(1 + n_nodes, len(norm_toks))):
            norm_toks[idx] = sanitize_node(norm_toks[idx])
            all_nodes.add(norm_toks[idx])
        if kind in ("D", "Q", "J", "M", "U", "T"):
            lib_map = {"D": "diodes", "Q": "bjts", "J": "fets", "M": "fets", "U": "tubes", "T": "tubes"}
            used_lib.add(lib_map[kind])
        target.append(" ".join(norm_toks))

    # Guess input/output nodes if not explicitly specified
    if not detected_out:
        for cand in ("out", "vout", "output", "out_1"):
            for n in all_nodes:
                if n.lower() == cand:
                    detected_out = n
                    break
            if detected_out:
                break
        if not detected_out:
            detected_out = "OUT"
            warnings.append("could not auto-detect output node; set .out <NODE> manually")

    if not detected_in:
        for cand in ("in", "vin", "input", "src"):
            for n in all_nodes:
                if n.lower() == cand:
                    detected_in = n
                    break
            if detected_in:
                break
        if not detected_in:
            detected_in = "IN"
            warnings.append("could not auto-detect input node; set .in <NODE> manually")

    # Determine includes when not standalone
    includes = []
    if not standalone:
        if used_lib:
            includes.append("parts")
        for inc in list(meta.get("includes", [])) + list(extra_includes):
            if inc not in includes:
                includes.append(inc)

    # Header
    total_controls = len(knobs) + len(switches)
    width, height = (119.0, 94.0) if total_controls > 3 else (56.0, 111.0)
    positions = grid_positions(total_controls, width, height)

    header = [
        f"* Converted from LTspice{(' (' + title + ')') if title else ''} by tools/import_ltspice.py",
        f'.pedal "{name}"',
        ".version 1",
        f'.about "{about}"',
    ]
    if standalone or total_controls > 3:
        header.append(f".size {width:g} {height:g}")
        header.append(f".led 0 {round(-height * 0.12, 1):g}")
        header.append(f".foot 0 {round(-height * 0.36, 1):g}")
    else:
        header.append(".led 0 -13")
        header.append(".foot 0 -40")

    if volts_in != 5.0 or volts_out != 5.0:
        header.append(f".volts {volts_in:g} {volts_out:g}")

    for inc in includes:
        header.append(f'.include "{inc}"')

    # Input / Output
    need_rsource = not has_rsource and detected_in.lower() != "src"
    header.append(".in SRC" if need_rsource else f".in {detected_in}")
    header.append(f".out {detected_out}")

    # Controls (omit coordinates by default — Pedal Box auto-places them cleanly!)
    pos_idx = 0
    for kname, start in knobs:
        qname = f'"{kname}"' if " " in kname else kname
        if standalone:
            x, y = positions[pos_idx]; pos_idx += 1
            header.append(f".knob {qname:14s} {x:6.1f} {y:6.1f} {start:g}")
        else:
            header.append(f".knob {qname:14s} {start:g}")
    for sname, start_pos, spos in switches:
        qname = f'"{sname}"' if " " in sname else sname
        qpos = " ".join(f'"{p}"' for p in spos)
        if standalone:
            x, y = positions[pos_idx]; pos_idx += 1
            header.append(f'.switch {qname:12s} {x:6.1f} {y:6.1f} "{start_pos}" {qpos}')
        else:
            header.append(f'.switch {qname:12s} "{start_pos}" {qpos}')

    if need_rsource or not has_rload:
        header.append("")
        if need_rsource:
            header.append(f"RSOURCE SRC {detected_in} 1k")
        if not has_rload:
            header.append(f"RLOAD {detected_out} 0 1Meg")

    out_sections = ["\n".join(header)]
    out_sections.append("* ---- Circuit ----\n" + "\n".join(body_lines))

    # Subcircuits (only emit op-amp subckts inline in --standalone mode or if custom subckts exist)
    if subckt_lines or (standalone and injected_opamps):
        sec = ["* ---- Subcircuits ----"]
        if subckt_lines:
            sec.append("\n".join(subckt_lines))
        if standalone:
            for xl, orig in injected_opamps.items():
                sec.append(make_opamp_subckt(orig, keep_opamp2_pins))
        out_sections.append("\n\n".join(sec))

    if models_lines or (standalone and need_opamp_limit):
        sec = ["* ---- Models ----"]
        if models_lines:
            sec.append("\n".join(models_lines))
        if standalone and need_opamp_limit and "opamp_limit" not in defined_models:
            sec.append(".model opamp_limit D IS=1e-14 N=1")
        out_sections.append("\n".join(sec))

    return "\n\n".join(out_sections) + "\n", warnings, sorted(skipped_dirs)


def process_once(in_path: Path, args, ltspice_exe: Path | None) -> Path:
    asc_meta = {}
    net_path = in_path
    if in_path.suffix.lower() == ".asc":
        asc_meta = extract_meta_comments(read_text_auto(in_path))
        if ltspice_exe is None:
            cand = in_path.with_suffix(".net")
            if cand.is_file():
                print(f"Note: LTspice executable not found; using existing {cand.name}", file=sys.stderr)
                net_path = cand
            else:
                raise RuntimeError(
                    f"LTspice executable not found to export {in_path.name} automatically.\n"
                    f"Either pass --ltspice <path-to-LTspice.exe>, or in LTspice choose View -> SPICE Netlist -> Save As {cand.name}."
                )
        else:
            net_path = export_asc_to_net(in_path, ltspice_exe)

    text = read_text_auto(net_path)
    net_meta = extract_meta_comments(text)
    meta = {**net_meta, **{k: v for k, v in asc_meta.items() if k != "includes"}}
    extra_inc = asc_meta.get("includes", [])

    pedal_name = args.name or meta.get("name") or in_path.stem.replace("_", " ").replace("-", " ").title()
    volts_in = args.volts_in if args.volts_in is not None else meta.get("volts_in", 5.0)
    volts_out = args.volts_out if args.volts_out is not None else meta.get("volts_out", 5.0)
    about = args.about or meta.get("about", "")

    result, warnings, skipped = convert(
        text,
        name=pedal_name,
        in_node=args.in_node,
        out_node=args.out_node,
        volts_in=volts_in,
        volts_out=volts_out,
        about=about,
        standalone=args.standalone,
        keep_opamp2_pins=args.keep_opamp2_pins,
        keep_vendor_opamps=args.keep_vendor_opamps,
        extra_includes=extra_inc,
    )

    if args.output == "-":
        sys.stdout.write(result)
        out_path = Path("-")
    else:
        out_path = Path(args.output) if args.output else in_path.with_name(in_path.stem + "_pedal.txt")
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(result, encoding="utf-8")
        print(f"Wrote {out_path}", file=sys.stderr)

    if skipped:
        print(f"Skipped directives: {', '.join(skipped)}", file=sys.stderr)
    if warnings:
        print(f"Warnings ({len(warnings)}):", file=sys.stderr)
        for w in warnings:
            print(f"  - {w}", file=sys.stderr)
    else:
        print("Converted cleanly with 0 warnings.", file=sys.stderr)

    if args.check and args.output != "-":
        test_py = ROOT / "tools" / "test_pedal.py"
        if test_py.is_file():
            subprocess.run([sys.executable, str(test_py), str(out_path)], check=False)

    return out_path


def main():
    ap = argparse.ArgumentParser(description="Convert an LTspice (.asc/.net/.cir) or KiCad netlist into a Pedal Box pedal.txt.")
    ap.add_argument("input", help="Path to .asc schematic or exported .net/.cir netlist")
    ap.add_argument("-o", "--output", help="Output pedal.txt path (use '-' for stdout; default: <input>_pedal.txt)")
    ap.add_argument("--name", help="Pedal display name (default: ;.pedal comment or file stem)")
    ap.add_argument("--about", default="", help="Short description shown in the plugin")
    ap.add_argument("--in", dest="in_node", default="", help="Circuit input node name (auto-detected if omitted)")
    ap.add_argument("--out", dest="out_node", default="", help="Circuit output node name (auto-detected if omitted)")
    ap.add_argument("--volts-in", type=float, default=None, help="Input full-scale volts (default: 5)")
    ap.add_argument("--volts-out", type=float, default=None, help="Output full-scale volts (5 for pedals, e.g. 40-150 for tube amps)")
    ap.add_argument("--standalone", action="store_true",
                    help="Inline op-amp subcircuits and explicit knob coordinates instead of using .include \"parts\" and auto-layout")
    ap.add_argument("--keep-opamp2-pins", action="store_true",
                    help="Keep LTspice opamp2 pin order (plus minus vcc vee out) instead of reordering to Pedal Box (plus minus out vcc vee)")
    ap.add_argument("--keep-vendor-opamps", action="store_true",
                    help="Keep vendor op-amp .subckts from the netlist instead of using Pedal Box's lightweight models")
    ap.add_argument("--ltspice", default="", help="Path to LTspice executable (used when input is .asc)")
    ap.add_argument("--watch", action="store_true", help="Watch input file and re-convert automatically on every save (Ctrl+C to stop)")
    ap.add_argument("--check", action="store_true", help="Run tools/test_pedal.py after each conversion")
    args = ap.parse_args()

    in_path = Path(args.input)
    if not in_path.is_file():
        sys.exit(f"error: cannot find {in_path}")

    ltspice_exe = find_ltspice_exe(args.ltspice) if in_path.suffix.lower() == ".asc" else None

    try:
        process_once(in_path, args, ltspice_exe)
    except Exception as exc:
        sys.exit(f"error: {exc}")

    if not args.watch:
        return

    print(f"\nWatching {in_path} for changes (Ctrl+C to stop)...", file=sys.stderr)
    last_mtime = in_path.stat().st_mtime_ns
    try:
        while True:
            time.sleep(0.5)
            try:
                cur = in_path.stat().st_mtime_ns
            except OSError:
                continue
            if cur != last_mtime:
                last_mtime = cur
                time.sleep(0.15)  # let LTspice finish flushing the file
                print(f"\n[{time.strftime('%H:%M:%S')}] Change detected, re-converting...", file=sys.stderr)
                try:
                    process_once(in_path, args, ltspice_exe)
                except Exception as exc:
                    print(f"error: {exc}", file=sys.stderr)
    except KeyboardInterrupt:
        print("\nStopped watching.", file=sys.stderr)


if __name__ == "__main__":
    main()
