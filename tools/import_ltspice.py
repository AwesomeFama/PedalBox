#!/usr/bin/env python3
"""Convert an LTspice exported netlist (.net / .cir) into a starter Pedal Box pedal.txt.

Usage:
    python tools/import_ltspice.py circuit.net -o "pedals/Boosts and overdrives/My Pedal/pedal.txt"
    python tools/import_ltspice.py circuit.net --name "My Drive" --in IN --out OUT --volts-out 5

In LTspice: open your schematic, choose View -> SPICE Netlist, save the .net file
(or copy its text), then run this script on it. Pure Python 3 standard library.
"""
import argparse
import math
import os
import re
import sys
from pathlib import Path

# Lightweight 2-diode op-amp subcircuits matching Pedal Box's verified models.
# Pin order matches LTspice's standard opamp2.asy symbol: (plus minus vcc vee out).
OPAMP_SPECS = {
    # name_lower: (headroom_hi, headroom_lo, cgain, gout, note)
    "tl071":   (2.1, 2.1, "6.366e-11", "0.01",    "TL07x JFET op-amp, ~2.5 MHz"),
    "tl072":   (2.1, 2.1, "6.366e-11", "0.01",    "TL072 JFET op-amp, ~2.5 MHz"),
    "tl074":   (2.1, 2.1, "6.366e-11", "0.01",    "TL074 JFET op-amp, ~2.5 MHz"),
    "tl082":   (2.1, 2.1, "6.366e-11", "0.01",    "TL082 JFET op-amp, ~2.5 MHz"),
    "tl051":   (2.0, 2.0, "5.305e-11", "0.01",    "TL051 JFET op-amp, ~3 MHz"),
    "tl022":   (1.3, 1.3, "3.183e-10", "0.01333", "TL022 low-power op-amp, ~0.5 MHz"),
    "jrc4558": (1.8, 1.8, "5.305e-11", "0.01",    "JRC4558 / NJM4558, ~3 MHz"),
    "njm4558": (1.8, 1.8, "5.305e-11", "0.01",    "NJM4558 / JRC4558, ~3 MHz"),
    "rc4558":  (1.6, 1.6, "5.305e-11", "0.01",    "RC4558, ~3 MHz"),
    "ne5532":  (2.1, 2.1, "1.592e-11", "0.01",    "NE5532, ~10 MHz"),
    "lm308":   (2.0, 2.0, "1.592e-10", "0.01",    "LM308, ~1 MHz"),
    "lm741":   (2.2, 1.9, "1.592e-10", "0.01333", "LM741 / uA741, ~1 MHz"),
    "ua741":   (2.2, 1.9, "1.592e-10", "0.01333", "uA741 / LM741, ~1 MHz"),
    "lf356":   (2.6, 2.6, "3.183e-11", "0.01",    "LF356 JFET op-amp, ~5 MHz"),
    "mc33172": (1.4, 1.4, "8.84e-11",  "0.003333","MC33172, ~1.8 MHz"),
    "op07":    (2.0, 2.0, "2.653e-10", "0.01",    "OP07, ~0.6 MHz"),
    "opa2134": (1.5, 1.5, "1.989e-11", "0.01",    "OPA2134, ~8 MHz"),
    "opamp2":  (1.8, 1.8, "5.305e-11", "0.01",    "Generic 3 MHz op-amp"),
}

SKIP_DIRECTIVES = {
    ".tran", ".ac", ".dc", ".op", ".noise", ".tf", ".sens",
    ".step", ".meas", ".measure", ".four", ".save", ".plot", ".print",
    ".backanno", ".options", ".option", ".opt", ".ic", ".nodeset",
    ".wave", ".lib", ".inc", ".include", ".func", ".temp", ".global", ".end",
}

POT_SUBCKTS = {"pot", "potentiometer", "pot_lin", "pot_log", "pot_antilog", "pot_audio", "pot_revlog"}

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
    # LTspice sometimes writes UTF-16LE without BOM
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
        # Safe numeric expression evaluation with known params
        env = {k: v for k, v in params.items()}
        env.update({"pi": math.pi, "sqrt": math.sqrt, "exp": math.exp, "log": math.log})
        # Replace spice suffixes inside numbers (e.g. 10k -> 10e3)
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


def convert(text: str, name: str, in_node: str, out_node: str, volts_out: float,
            ltspice_opamp_pins: bool, keep_vendor_opamps: bool):
    raw_lines = text.splitlines()
    # Join '+' continuation lines while tracking starting 1-based line number
    logical = []
    for lineno, raw in enumerate(raw_lines, 1):
        s = raw.rstrip()
        if s.startswith("+") and logical and not logical[-1][1].lstrip().startswith("*"):
            logical[-1] = (logical[-1][0], logical[-1][1] + " " + s[1:].strip())
        else:
            logical.append((lineno, s))

    # First line of an LTspice .net file is the schematic path/title comment
    title = ""
    if logical and logical[0][1].startswith("*"):
        title = logical[0][1].lstrip("* ").strip()

    # Pass 1: collect .param values and detect existing .subckt definitions
    params = {}
    defined_subckts = set()
    for lineno, line in logical:
        toks = split_tokens(line)
        if not toks:
            continue
        k = toks[0].lower()
        if k == ".param":
            rest = line[line.lower().find(".param") + 6:]
            for m in re.finditer(r"([A-Za-z_]\w*)\s*=\s*([^\s,;]+)", rest):
                val = parse_spice_num(m.group(2))
                if val is not None:
                    params[m.group(1).lower()] = val
        elif k == ".subckt" and len(toks) >= 2:
            defined_subckts.add(toks[1].lower())

    warnings = []
    skipped_dirs = set()
    body_lines = []
    models_lines = []
    subckt_lines = []
    knobs = []          # list of (knob_name, start)
    known_knobs = set()
    injected_opamps = {}  # lower_name -> original_name
    need_opamp_limit = False

    def add_knob(kname: str, start: float = 0.5):
        if kname.lower() not in known_knobs:
            known_knobs.add(kname.lower())
            knobs.append((kname, start))

    in_skip_subckt = None
    in_user_subckt = False
    detected_in = in_node
    detected_out = out_node
    all_nodes = set()
    has_rload = False

    for lineno, line in logical[1:] if title else logical:
        stripped = line.strip()
        if not stripped:
            continue
        if stripped.startswith("*"):
            if not in_skip_subckt:
                (subckt_lines if in_user_subckt else body_lines).append(stripped)
            continue

        # Substitute .param expressions & normalize units
        work = eval_braced(stripped, params)
        toks = split_tokens(work)
        if not toks:
            continue
        k = toks[0].lower()

        if in_skip_subckt is not None:
            if k == ".ends":
                in_skip_subckt = None
            continue

        # Directives
        if k.startswith("."):
            if k in SKIP_DIRECTIVES or k == ".param":
                skipped_dirs.add(k)
                continue
            if k == ".model":
                norm = " ".join(norm_units(t) for t in toks)
                # Warn if MOSFET LEVEL != 1
                m_lv = re.search(r"(?i)\blevel\s*=\s*(\S+)", norm)
                if m_lv and m_lv.group(1) not in ("1", "1.0"):
                    warnings.append(f"line {lineno}: MOSFET LEVEL={m_lv.group(1)} is not supported (only LEVEL=1); check {toks[1]}")
                models_lines.append(norm)
                continue
            if k == ".subckt":
                sname = toks[1].lower() if len(toks) >= 2 else ""
                if sname in OPAMP_SPECS and not keep_vendor_opamps:
                    in_skip_subckt = sname
                    warnings.append(f"line {lineno}: replaced vendor .subckt {toks[1]} with Pedal Box lightweight 2-diode op-amp model")
                    continue
                if sname in POT_SUBCKTS:
                    in_skip_subckt = sname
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

        # Unsupported SPICE behavioral parts
        if kind == "B":
            warnings.append(f"line {lineno}: behavioral source '{toks[0]}' (B-source) is NOT supported in Pedal Box; replace with E/G/F or built-in U/T tube/device models")
            target.append(f"* UNSUPPORTED (line {lineno}): {work}")
            continue
        if kind == "W" or (kind == "S" and len(toks) >= 5 and toks[4].lower() not in ("on", "off")):
            warnings.append(f"line {lineno}: voltage/current-controlled switch '{toks[0]}' is NOT supported; replace with a Pedal Box S switch + .switch or JFET/MOSFET")
            target.append(f"* UNSUPPORTED (line {lineno}): {work}")
            continue

        # Voltage sources: detect AC/signal test input vs DC supply vs LFO
        if kind == "V" and not in_user_subckt:
            vname, n1, n2 = toks[0], toks[1], toks[2]
            rest_toks = toks[3:]
            rest_join = " ".join(rest_toks)
            is_ac_input = (
                bool(re.search(r"(?i)\bAC\b", rest_join))
                or vname.lower() in ("vin", "v_in", "vsrc", "vsig", "vguitar", "vinput")
                or (n1.lower() in ("in", "vin", "input", "src") and n2.lower() in ("0", "gnd"))
            )
            # Check for LTspice SINE(...) -> SIN(...)
            rest_norm = re.sub(r"(?i)\bSINE\s*\(", "SIN(", rest_join)
            if is_ac_input:
                if not detected_in:
                    detected_in = n1 if n2.lower() in ("0", "gnd") else n2
                target.append(f"* Input source '{vname}' replaced by .in {detected_in} (was: {work})")
                continue
            # Split inline Rser= on DC voltage sources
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

        # Passive R, C, L, I: expand LTspice inline Rser/Rpar/Cpar, strip tol/pwr/V/Irms metadata
        if kind in ("R", "C", "L", "I") and len(toks) >= 4:
            pname, n1, n2, pval = toks[0], toks[1], toks[2], norm_units(toks[3])
            all_nodes.update([n1, n2])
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
                # Silently drop LTspice BOM metadata (tol=, pwr=, V=, Irms=, mfg=, pn=, type=)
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
            if kind == "R" and detected_out and ({n1.lower(), n2.lower()} == {detected_out.lower(), "0"} or {n1.lower(), n2.lower()} == {detected_out.lower(), "gnd"}):
                has_rload = True
            continue

        # Subcircuit instances X: handle pots and common op-amps
        if kind == "X" and len(toks) >= 4:
            # Find subcircuit model name (last non-key=val token)
            kv = {}
            pos_toks = [toks[0]]
            for t in toks[1:]:
                if "=" in t:
                    ek, ev = t.split("=", 1)
                    kv[ek.lower()] = norm_units(ev)
                else:
                    pos_toks.append(t)
            xname = pos_toks[0]
            xnodes = pos_toks[1:-1]
            xmodel = pos_toks[-1]
            xl = xmodel.lower()
            all_nodes.update(xnodes)

            # Potentiometer subcircuit?
            if xl in POT_SUBCKTS and len(xnodes) == 3:
                rtot = kv.get("rtot", kv.get("r", kv.get("val", kv.get("value", "100k"))))
                wiper = parse_spice_num(kv.get("wiper", kv.get("pos", "0.5")))
                if wiper is None:
                    wiper = 0.5
                taper = "15A" if ("log" in xl or "audio" in xl) else "15C" if "anti" in xl or "rev" in xl else "B"
                kname = xname[1:] if len(xname) > 1 else xname
                add_knob(kname, max(0.0, min(1.0, wiper)))
                # Typical LTspice pot pin order is (top/high, wiper, bottom/low) -> Pedal Box (low, wiper, high)
                target.append(f"P{kname} {xnodes[2]} {xnodes[1]} {xnodes[0]} {rtot} {taper} {kname}   ; check pin order: low wiper high")
                continue

            # Recognized op-amp?
            if xl in OPAMP_SPECS and not keep_vendor_opamps:
                injected_opamps[xl] = xmodel
                need_opamp_limit = True
                if len(xnodes) != 5:
                    warnings.append(f"line {lineno}: op-amp {xname} ({xmodel}) has {len(xnodes)} pins; Pedal Box op-amp subckt expects 5")
                target.append(f"{xname} {' '.join(xnodes)} {xmodel}")
                continue

            # Tube subcircuit hint
            if re.search(r"(12a[txu]7|ecc8[123]|el34|el84|6l6|6v6|kt[678]8|6550)", xl):
                warnings.append(f"line {lineno}: '{xname}' calls tube subckt '{xmodel}'; replace with built-in U/T part (see BUILDING_PEDALS.md)")
            target.append(" ".join(pos_toks))
            continue

        # General parts (D, Q, J, M, U, T, K, E, G, F, etc.)
        norm_toks = [norm_units(t) for t in toks]
        for n in norm_toks[1:4]:
            all_nodes.add(n)
        target.append(" ".join(norm_toks))

    # Guess output node if not explicitly specified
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

    # Enclosure size & auto-layout for knobs
    width, height = (119.0, 94.0) if len(knobs) > 3 else (56.0, 111.0)
    positions = grid_positions(len(knobs), width, height)

    header = [
        f"* Converted from LTspice netlist{(' (' + title + ')') if title else ''} by tools/import_ltspice.py",
        "* Review all TODO/WARNING comments, pot pin orders (low wiper high), and op-amp pin order before playing.",
        f'.pedal "{name}"',
        ".version 1",
        f'.about "Imported from LTspice"',
        f".size {width:g} {height:g}",
        f".led 0 {round(-height * 0.12, 1):g}",
        f".foot 0 {round(-height * 0.36, 1):g}",
    ]
    if volts_out != 5.0:
        header.append(f".volts 5 {volts_out:g}")
    header.append(".in SRC")
    header.append(f".out {detected_out}")
    for (kname, start), (x, y) in zip(knobs, positions):
        qname = f'"{kname}"' if " " in kname else kname
        header.append(f".knob {qname:14s} {x:6.1f} {y:6.1f} {start:g}")
    header.append("")
    header.append("* Input source impedance (like a buffered pedal / interface) and output load")
    if detected_in.lower() != "src":
        header.append(f"RSOURCE SRC {detected_in} 1k")
    if not has_rload:
        header.append(f"RLOAD {detected_out} 0 1Meg")
    header.append("")

    out_sections = ["\n".join(header)]
    out_sections.append("* ---- Circuit ----\n" + "\n".join(body_lines))

    if subckt_lines or injected_opamps:
        sec = ["* ---- Subcircuits ----"]
        if subckt_lines:
            sec.append("\n".join(subckt_lines))
        for xl, orig in injected_opamps.items():
            sec.append(make_opamp_subckt(orig, ltspice_opamp_pins))
        out_sections.append("\n\n".join(sec))

    if models_lines or need_opamp_limit:
        sec = ["* ---- Models ----"]
        if models_lines:
            sec.append("\n".join(models_lines))
        if need_opamp_limit and not any("opamp_limit" in m.lower() for m in models_lines):
            sec.append(".model opamp_limit D IS=1e-14 N=1")
        out_sections.append("\n".join(sec))

    return "\n\n".join(out_sections) + "\n", warnings, sorted(skipped_dirs)


def main():
    ap = argparse.ArgumentParser(description="Convert an LTspice .net/.cir file into a Pedal Box pedal.txt.")
    ap.add_argument("input", help="Path to LTspice exported .net or .cir file")
    ap.add_argument("-o", "--output", help="Output pedal.txt path (use '-' for stdout; default: <input>_pedal.txt)")
    ap.add_argument("--name", help="Pedal display name (default: input file stem)")
    ap.add_argument("--in", dest="in_node", default="", help="Circuit input node name (auto-detected if omitted)")
    ap.add_argument("--out", dest="out_node", default="", help="Circuit output node name (auto-detected if omitted)")
    ap.add_argument("--volts-out", type=float, default=5.0, help="Output full-scale volts (5 for pedals, e.g. 40-150 for tube amps)")
    ap.add_argument("--pedalbox-opamp-pins", action="store_true",
                    help="Use Pedal Box op-amp pin order (plus minus out vcc vee) instead of LTspice opamp2 order (plus minus vcc vee out)")
    ap.add_argument("--keep-vendor-opamps", action="store_true",
                    help="Keep vendor op-amp .subckts from the netlist instead of substituting lightweight models")
    args = ap.parse_args()

    in_path = Path(args.input)
    if not in_path.is_file():
        sys.exit(f"error: cannot find {in_path}")
    text = read_text_auto(in_path)
    pedal_name = args.name or in_path.stem.replace("_", " ").replace("-", " ").title()

    result, warnings, skipped = convert(
        text,
        name=pedal_name,
        in_node=args.in_node,
        out_node=args.out_node,
        volts_out=args.volts_out,
        ltspice_opamp_pins=not args.pedalbox_opamp_pins,
        keep_vendor_opamps=args.keep_vendor_opamps,
    )

    if args.output == "-":
        sys.stdout.write(result)
    else:
        out_path = Path(args.output) if args.output else in_path.with_name(in_path.stem + "_pedal.txt")
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(result, encoding="utf-8")
        print(f"Wrote {out_path}", file=sys.stderr)

    if skipped:
        print(f"Skipped LTspice directives: {', '.join(skipped)}", file=sys.stderr)
    if warnings:
        print(f"\nWarnings ({len(warnings)}):", file=sys.stderr)
        for w in warnings:
            print(f"  - {w}", file=sys.stderr)
    else:
        print("Converted cleanly with 0 warnings.", file=sys.stderr)


if __name__ == "__main__":
    main()
