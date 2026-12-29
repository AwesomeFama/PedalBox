#!/usr/bin/env python3
"""Export a Pedal Box pedal.txt (or .cir) into a runnable LTspice .cir netlist.

Usage:
    python tools/export_ltspice.py "pedals/Boosts and overdrives/TS9/pedal.txt" -o ts9.cir
    python tools/export_ltspice.py "pedals/Fuzzes/Fuzz Face/pedal.txt" Fuzz=0.8 Transistors=Silicon --ac -o ff.cir
    python tools/export_ltspice.py "pedals/Guitar amps/5E3/pedal.txt" Volume=0.7 -o 5e3.cir

Open the generated .cir directly in LTspice and press Run to inspect DC bias (.op),
waveforms (.tran), or frequency response (.ac). Pure Python 3 standard library.
"""
import argparse
import math
import re
import sys
from pathlib import Path

UNIT_MULT = {
    "f": 1e-15, "p": 1e-12, "n": 1e-9, "u": 1e-6, "m": 1e-3,
    "k": 1e3, "meg": 1e6, "g": 1e9, "t": 1e12,
}

TUBE_DEFAULTS = {
    "dztriode": dict(g=2.242e-3, mu=103.2, gamma=1.26, c=3.4, gg=6.177e-4, xi=1.314, cg=9.901, ig0=8.025e-8),
    "cltriode": dict(mu=100.0, k=1.73e-6),
    "triode":   dict(mu=100.0, ex=1.4, kg1=1060.0, kp=600.0, kvb=300.0, gg=6e-4, cg=10.0, xg=1.3),
    "pentode":  dict(mu=10.7, ex=1.31, kg1=1672.0, kg2=4500.0, kp=41.16, kvb=12.7, rgk=2e4, vg=13.0, kn=3.0, vs1=0.0, vs2=0.0),
}


def parse_num(s: str) -> float:
    s = s.replace("\u00b5", "u").replace("\u03bc", "u").replace("\u03a9", "").strip()
    m = re.match(r"^([+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)([a-zA-Z]*)$", s)
    if not m:
        raise ValueError(f"not a number: {s}")
    val = float(m.group(1))
    suf = m.group(2).lower()
    if not suf or suf in ("v", "a", "h", "hz", "s", "ohm", "ohms"):
        return val
    if suf.startswith("meg"):
        return val * 1e6
    if suf[0] in UNIT_MULT:
        return val * UNIT_MULT[suf[0]]
    raise ValueError(f"unknown unit: {s}")


def is_num(s: str) -> bool:
    try:
        parse_num(s)
        return True
    except ValueError:
        return False


def words(line: str):
    out, cur, quoted, opened = [], [], False, False
    for ch in line:
        if ch == '"':
            quoted = not quoted
            opened = True
        elif not quoted and ch == ";":
            break
        elif not quoted and (ch.isspace() or ch in "(),"):
            if opened or cur:
                out.append("".join(cur))
                cur = []
                opened = False
        else:
            cur.append(ch)
    if opened or cur:
        out.append("".join(cur))
    return out


def taper_val(t: str, x: float) -> float:
    x = max(0.0, min(1.0, x))
    if t == "B":
        return x
    if t == "L":
        return 0.2 * x if x < 0.5 else 1.8 * x - 0.8
    if t == "M":
        return 1.0 - taper_val("L", 1.0 - x)
    if t in ("a", "15A"):
        pts = ((.05, 0), (.178, .022), (.22, .035), (.6, .225), (.644, .271),
               (.681, .323), (.71, .38), (.9, .95), (.92, .98), (.95, 1))
        if x <= pts[0][0]:
            return 0.0
        for i in range(1, len(pts)):
            if x < pts[i][0]:
                x0, y0 = pts[i - 1]
                x1, y1 = pts[i]
                return y0 + (y1 - y0) * (x - x0) / (x1 - x0)
        return 1.0
    if t in ("c", "15C"):
        return 1.0 - taper_val("15A", 1.0 - x)
    a = ((1.0 - 0.12) / 0.12) ** 2
    if t == "A":
        return (a ** x - 1.0) / (a - 1.0)
    if t == "C":
        return 1.0 - taper_val("A", 1.0 - x)
    return x


def find_include(from_path: Path, name: str) -> Path:
    rel = Path(name)
    rel_txt = Path(name + ".txt") if not rel.suffix else rel
    def pick(d: Path):
        if (d / rel).is_file():
            return d / rel
        if (d / rel_txt).is_file():
            return d / rel_txt
        return None
    base = from_path.parent
    hit = pick(base)
    if hit:
        return hit
    cur = base
    for _ in range(4):
        for sub in (cur / "library", cur / "pedals" / "library"):
            hit = pick(sub)
            if hit:
                return hit
        if cur.parent == cur:
            break
        cur = cur.parent
    raise FileNotFoundError(f"cannot find .include {name}")


def load_expanded(path: Path, seen=None, depth=0) -> list[str]:
    if seen is None:
        seen = set()
    if depth > 8:
        raise RuntimeError("too many nested .include files")
    key = str(path.resolve()).lower()
    seen.add(key)
    raw = path.read_text(encoding="utf-8-sig", errors="replace").splitlines()
    if path.suffix.lower() != ".txt":
        return [f'.spice "{path.name}"', *raw, ".endspice"]
    out = []
    for line in raw:
        s = line.strip()
        low = s.lower()
        if low.startswith(".circuit "):
            w = words(s)
            cir = path.parent / w[1]
            out.append(f'.spice "{w[1]}"')
            out.extend(cir.read_text(encoding="utf-8-sig", errors="replace").splitlines())
            out.append(".endspice")
        elif low.startswith(".include ") or low.startswith(".inc "):
            w = words(s)
            target = find_include(path, w[1])
            tkey = str(target.resolve()).lower()
            if tkey not in seen:
                out.extend(load_expanded(target, seen, depth + 1))
        else:
            out.append(line)
    return out


def lt_softplus(expr: str) -> str:
    return f"if(({expr})>40, ({expr}), ln(1+exp(min(({expr}),40))))"


def emit_tube_ltspice(name: str, nodes: list[str], kind: str, params: dict) -> list[str]:
    m = {**TUBE_DEFAULTS[kind], **params}
    k_node = nodes[-1]
    p_v = f"V({nodes[0]},{k_node})"
    g_v = f"V({nodes[1]},{k_node})"

    if kind == "cltriode":
        return [f"B{name}p {nodes[0]} {k_node} I={m['k']:.12g}*pwr(max({m['mu']:.12g}*{g_v}+{p_v},0),1.5)"]

    if kind == "triode":
        sp = f"max({p_v},0)/{m['kp']:.12g}*ln(1+exp(min({m['kp']:.12g}*(1/{m['mu']:.12g}+{g_v}/sqrt({m['kvb']:.12g}+max({p_v},0)**2)),200)))"
        lines = [
            f"BE{name} e_{name} 0 V={sp}",
            f"B{name}p {nodes[0]} {k_node} I=2/{m['kg1']:.12g}*pwr(V(e_{name}),{m['ex']:.12g})",
            f"B{name}g {nodes[1]} {k_node} I={m['gg']:.12g}*pwr(ln(1+exp(min({m['cg']:.12g}*{g_v},200)))/{m['cg']:.12g},{m['xg']:.12g})",
        ]
        for ck, a, b in (("cgk", nodes[1], k_node), ("cgp", nodes[1], nodes[0]), ("cpk", nodes[0], k_node)):
            if ck in m:
                lines.append(f"C{name}_{ck} {a} {b} {m[ck]:.12g}")
        return lines

    if kind == "dztriode":
        s1 = lt_softplus(f"{m['c']:.12g}*({p_v}/{m['mu']:.12g}+{g_v})")
        s2 = lt_softplus(f"{m['cg']:.12g}*{g_v}")
        return [
            f"B{name}c {nodes[0]} {k_node} I={m['g']:.12g}*pwr(({s1})/{m['c']:.12g},{m['gamma']:.12g})",
            f"B{name}i ig_{name} 0 V={m['gg']:.12g}*pwr(({s2})/{m['cg']:.12g},{m['xi']:.12g})+{m['ig0']:.12g}",
            f"B{name}g {nodes[1]} {k_node} I=V(ig_{name})",
            f"B{name}p {k_node} {nodes[0]} I=V(ig_{name})",
        ]

    # pentode
    s_v = f"V({nodes[2]},{k_node})"
    low = "5" if nodes[0].lower() == nodes[2].lower() else "1e-3"
    arg = f"{m['kp']:.12g}*(1/{m['mu']:.12g}+{g_v}/max({s_v},{low}))"
    sp = lt_softplus(arg)
    a = 1.0 / m["vs1"] if m["vs1"] else 0.0
    b = 1.0 / m["vs2"] if m["vs2"] else 0.0
    near = f"+pi*pwr(V(e_{name}),{m['ex']:.12g})/{m['kg1']:.12g}/(1+max({p_v},0)*({a:.12g}+{b*b:.12g}*max({p_v},0)))" if (a or b) else ""
    vg, kn, rgk = m["vg"], m["kn"], m["rgk"]
    ig = f"if({g_v}<{vg - kn:.12g}, 0, if({g_v}>{vg + kn:.12g}, ({g_v}-{vg:.12g})/{rgk:.12g}, pwr({g_v}-{vg - kn:.12g},2)/{4*kn*rgk:.12g}))"
    return [
        f"B{name}e e_{name} 0 V=max({s_v},0)/{m['kp']:.12g}*({sp})",
        f"B{name}p {nodes[0]} {k_node} I=2*pwr(V(e_{name}),{m['ex']:.12g})/{m['kg1']:.12g}*atan(max({p_v},0)/{m['kvb']:.12g})",
        f"B{name}s {nodes[2]} {k_node} I=pwr(max({s_v}/{m['mu']:.12g}+{g_v},0),{m['ex']:.12g})/{m['kg2']:.12g}{near}",
        f"B{name}g {nodes[1]} {k_node} I={ig}",
    ]


def export_pedal(path: Path, overrides: dict, analysis: str, amp: float, freq: float,
                 wav_in: str, wav_out: str, use_params: bool):
    lines = load_expanded(path)
    # Join '+' continuations
    logical = []
    spice_mode = False
    spice_row = 0
    for raw in lines:
        s = raw.rstrip()
        if s.strip().lower().startswith(".spice "):
            spice_mode = True
            spice_row = 0
            logical.append(s)
            continue
        if s.strip().lower() == ".endspice":
            spice_mode = False
            logical.append(s)
            continue
        if spice_mode:
            spice_row += 1
        if s.startswith("+") and logical and not logical[-1].lstrip().startswith("*") and (not spice_mode or spice_row > 1):
            logical[-1] += " " + s[1:].strip()
        else:
            logical.append(s)

    # Pass 1: collect controls, renames, models, in/out, volts
    controls = {}       # lower_name -> {"name": orig, "is_switch": bool, "start": float|int, "positions": list}
    renames = {}        # lower_from -> to_name
    models = {}         # lower_name -> (orig_name, type_upper, params_dict, raw_tokens)
    volts_in, volts_out = 5.0, 5.0
    in_node, out_node, spice_input_v = "", "", ""
    pedal_name = path.parent.name
    in_spice = False
    spice_first = False

    for line in logical:
        s = line.strip()
        if not s or s.startswith("*"):
            continue
        if in_spice and spice_first:
            spice_first = False
            continue
        w = words(s)
        if not w:
            continue
        k = w[0].lower()
        if k == ".spice":
            in_spice = True; spice_first = True; continue
        if k == ".endspice":
            in_spice = False; continue
        if k == ".pedal" and len(w) >= 2:
            pedal_name = w[1]
        elif k == ".volts" and len(w) >= 2:
            volts_in = parse_num(w[1])
            volts_out = parse_num(w[2]) if len(w) >= 3 else volts_in
        elif k == ".in" and len(w) >= 2:
            in_node = w[1]
        elif k == ".out" and len(w) >= 2:
            out_node = w[1]
        elif k == ".input" and in_spice and len(w) >= 2:
            spice_input_v = w[1].lower()
        elif k == ".output" and in_spice and len(w) >= 2:
            if not out_node:
                out_node = w[1]
        elif k == ".rename" and len(w) >= 3:
            renames[w[1].lower()] = w[2]
        elif k == ".knob" and len(w) >= 2:
            start = parse_num(w[4]) if len(w) >= 5 else (parse_num(w[2]) if len(w) == 3 else 0.5)
            controls[w[1].lower()] = {"name": w[1], "is_switch": False, "start": max(0.0, min(1.0, start)), "positions": []}
        elif k == ".dip" and len(w) >= 2:
            st = w[4] if len(w) >= 5 else (w[2] if len(w) == 3 else "Off")
            idx = 1 if st.lower() == "on" else 0
            controls[w[1].lower()] = {"name": w[1], "is_switch": True, "start": idx, "positions": ["Off", "On"]}
        elif k == ".switch" and len(w) >= 5:
            def has_pos(idx):
                return any(p.lower() == w[idx].lower() for p in w[idx + 1:])
            xy = len(w) >= 7 and is_num(w[2]) and is_num(w[3]) and (has_pos(4) or not has_pos(2))
            si = 4 if xy else 2
            pos = w[si + 1:]
            idx = next((i for i, p in enumerate(pos) if p.lower() == w[si].lower()), 0)
            controls[w[1].lower()] = {"name": w[1], "is_switch": True, "start": idx, "positions": pos}
        elif k == ".model" and len(w) >= 3:
            mtype = w[2].upper()
            mp = {}
            for tok in w[3:]:
                if "=" in tok:
                    mk, mv = tok.split("=", 1)
                    mp[mk.lower()] = parse_num(mv)
            models[w[1].lower()] = (w[1], mtype, mp, w[3:])
        elif in_spice and w[0][0].upper() == "P" and len(w) >= 5:
            cname = w[0][1:] or "Knob"
            pos = 0.5
            for tok in w[5:]:
                if "=" in tok:
                    ek, ev = tok.split("=", 1)
                    if ek.lower() == "gang":
                        cname = ev
                    elif ek.lower() == "pos":
                        pos = max(0.0, min(1.0, parse_num(ev)))
            cname = renames.get(cname.lower(), cname)
            controls.setdefault(cname.lower(), {"name": cname, "is_switch": False, "start": pos, "positions": []})

    # Apply CLI overrides
    values = {}
    for lk, c in controls.items():
        values[lk] = c["start"]
    for ov_k, ov_v in overrides.items():
        lk = ov_k.lower()
        if lk not in controls:
            raise ValueError(f"no control named '{ov_k}' (available: {', '.join(c['name'] for c in controls.values())})")
        c = controls[lk]
        if c["is_switch"]:
            if is_num(ov_v):
                values[lk] = max(0, min(len(c["positions"]) - 1, int(round(float(ov_v)))))
            else:
                match = [i for i, p in enumerate(c["positions"]) if p.lower() == ov_v.lower()]
                if not match:
                    raise ValueError(f"{c['name']} has no position '{ov_v}' (choices: {', '.join(c['positions'])})")
                values[lk] = match[0]
        else:
            values[lk] = max(0.0, min(1.0, float(ov_v)))

    def switch_is_in(sw_name: str, pos_list: list[str]) -> bool:
        c = controls[sw_name.lower()]
        cur = c["positions"][int(values[sw_name.lower()])].lower()
        return any(p.lower() == cur for p in pos_list)

    # Pass 2: emit LTspice .cir
    out = [
        f"* {pedal_name} — exported for LTspice by tools/export_ltspice.py",
        f"* Source: {path}",
    ]
    if controls:
        summary = ", ".join(
            f"{c['name']}={c['positions'][int(values[lk])]}" if c["is_switch"] else f"{c['name']}={values[lk]:g}"
            for lk, c in controls.items()
        )
        out.append(f"* Settings: {summary}")
    if use_params:
        for lk, c in controls.items():
            if not c["is_switch"]:
                pname = re.sub(r"\W+", "_", c["name"])
                out.append(f".param {pname}={values[lk]:g}")

    warnings = []
    body = []
    in_spice = False
    spice_first = False
    only_active = True

    for line in logical:
        s = line.strip()
        if not s:
            continue
        if s.startswith("*"):
            body.append(s)
            continue
        if in_spice and spice_first:
            spice_first = False
            continue
        w = words(s)
        if not w:
            continue
        k = w[0].lower()

        if k == ".spice":
            in_spice = True; spice_first = True; continue
        if k == ".endspice":
            in_spice = False; continue
        if k == ".only" and len(w) >= 3:
            only_active = switch_is_in(w[1], w[2:])
            continue
        if k == ".always":
            only_active = True
            continue
        if k in (".subckt", ".ends"):
            body.append(" ".join(w))
            continue
        if k.startswith(".") or not only_active:
            continue

        kind = w[0][0].upper()
        name = w[0]

        # Input voltage source inside robine-spice .cir
        if in_spice and kind == "V" and name.lower() == spice_input_v:
            if not in_node:
                in_node = w[1] if w[2].lower() in ("0", "gnd") else w[2]
            body.append(f"* Original .input {name} replaced by Vin below")
            continue

        # Potentiometers
        if kind == "P":
            if in_spice:
                hi, wip, lo = w[1], w[2], w[3]
                rtot = parse_num(w[4])
                cname = name[1:] or "Knob"
                taper = "B"
                for tok in w[5:]:
                    if "=" in tok:
                        ek, ev = tok.split("=", 1)
                        if ek.lower() == "gang":
                            cname = ev
                        elif ek.lower() == "taper":
                            evl = ev.lower()
                            taper = "L" if evl in ("log", "audio", "a") else "M" if evl in ("antilog", "revlog", "c") else "B"
                cname = renames.get(cname.lower(), cname)
            else:
                lo, wip, hi = w[1], w[2], w[3]
                rtot = parse_num(w[4])
                taper = w[5].upper()
                cname = w[6]
            x = values[cname.lower()]
            if use_params and taper == "B":
                pn = re.sub(r"\W+", "_", controls[cname.lower()]["name"])
                if lo != wip:
                    body.append(f"R{name}a {lo} {wip} {{{rtot:g}*limit({pn},1e-4,0.9999)}}")
                if wip != hi:
                    body.append(f"R{name}b {wip} {hi} {{{rtot:g}*(1-limit({pn},1e-4,0.9999))}}")
            else:
                frac = taper_val(taper, x)
                if lo != wip:
                    body.append(f"R{name}a {lo} {wip} {max(rtot * frac, 0.02):.9g}")
                if wip != hi:
                    body.append(f"R{name}b {wip} {hi} {max(rtot * (1.0 - frac), 0.02):.9g}")
            continue

        # Pedal Box switch contact
        if kind == "S" and not in_spice:
            if switch_is_in(w[3], w[4:]):
                body.append(f"R{name} {w[1]} {w[2]} 1m")
            continue

        # Oscillators with MIN/MAX/GANG
        if kind == "V" and len(w) >= 5 and w[3].upper() in ("SIN", "SINE", "PULSE"):
            kv = {t.split("=", 1)[0].lower(): t.split("=", 1)[1] for t in w[4:] if "=" in t}
            nums = [t for t in w[4:] if "=" not in t]
            if "by" in kv:
                warnings.append(f"{name}: current-controlled oscillator BY= exported as fixed frequency")
            if "min" in kv and "max" in kv:
                cname = kv.get("gang", name[1:] or "Speed").lower()
                x = values.get(cname, 0.5)
                hz = parse_num(kv["min"]) * (parse_num(kv["max"]) / parse_num(kv["min"])) ** x
                if w[3].upper() in ("SIN", "SINE"):
                    nums[2] = f"{hz:.9g}"
                else:
                    nums[6] = f"{1.0 / hz:.9g}"
            fn = "SINE" if w[3].upper() in ("SIN", "SINE") else "PULSE"
            body.append(f"{name} {w[1]} {w[2]} {fn}({' '.join(nums)})")
            continue

        # Tubes
        if kind in ("T", "U"):
            mname = w[-1].lower()
            if mname not in models:
                warnings.append(f"{name}: missing .model {w[-1]}")
                continue
            _, mtype, mp, _ = models[mname]
            tkind = mtype.lower()
            if tkind in TUBE_DEFAULTS:
                body.extend(emit_tube_ltspice(name, w[1:-1], tkind, mp))
            else:
                warnings.append(f"{name}: unsupported tube model type {mtype}")
            continue

        # Coupled coils (strip CORE saturating model for basic linear LTspice export)
        if kind == "K":
            coils = [t for t in w[1:] if t[0].lower() == "l"]
            kval = w[1 + len(coils)]
            if len(w) > 2 + len(coils):
                warnings.append(f"{name}: saturating core '{w[-1]}' exported as linear transformer coupling {kval}")
            if len(coils) >= 2:
                body.append(f"{name} {' '.join(coils)} {kval}")
            continue

        # Pedal Box special devices not natively in LTspice
        if kind in ("A", "O", "Y", "N"):
            warnings.append(f"{name} ({kind}-part): Pedal Box native device has no direct LTspice primitive; stubbed out")
            body.append(f"* STUBBED Pedal Box native part: {' '.join(w)}")
            if kind == "A":
                body.append(f"E_{name}_stub {w[1]} {w[2]} {w[3]} {w[4]} 0")
            continue

        body.append(" ".join(w))

    # Add input excitation
    out.append("")
    if in_node:
        if wav_in:
            out.append(f'V_wav_raw _wav_in 0 wavefile="{wav_in}" chan=0')
            out.append(f"E_in {in_node} 0 _wav_in 0 {volts_in:g}")
        else:
            out.append(f"Vin {in_node} 0 SINE(0 {amp:g} {freq:g}) AC 1")
    else:
        warnings.append("no .in node found; add a Vin voltage source manually")

    out.append("")
    out.extend(body)

    # Standard SPICE .model lines (exclude Pedal Box native model types)
    native_types = {"TRIODE", "DZTRIODE", "CLTRIODE", "PENTODE", "BBD", "ECHO", "SPRING",
                    "OPTO", "LAMP", "CORE", "OTA", "COUNTER", "VCO", "PHASE", "NAND"}
    std_models = [
        f".model {orig} {mtype}({' '.join(raw_toks)})"
        for _, (orig, mtype, _, raw_toks) in models.items()
        if mtype not in native_types
    ]
    if std_models:
        out.append("")
        out.append("* ---- Models ----")
        out.extend(std_models)

    # Analysis directives
    out.append("")
    out.append("* ---- LTspice Analysis ----")
    out.append(f"{'' if analysis == 'tran' else '* '}.tran 0 30m 10m")
    out.append(f"{'' if analysis == 'ac' else '* '}.ac dec 100 10 100k")
    out.append(f"{'' if analysis == 'op' else '* '}.op")
    if out_node:
        if wav_out:
            out.append(f'.wave "{wav_out}" 16 48000 V({out_node})/{volts_out:g}')
        else:
            out.append(f'* .wave "ltspice_out.wav" 16 48000 V({out_node})/{volts_out:g}')
    out.append(".end")

    return "\n".join(out) + "\n", warnings


def main():
    ap = argparse.ArgumentParser(description="Export a Pedal Box pedal.txt or .cir into a runnable LTspice .cir netlist.")
    ap.add_argument("pedal", help="Path to pedal.txt or .cir")
    ap.add_argument("knobs", nargs="*", help="Knob/switch settings as Name=value (e.g. Drive=0.8 Transistors=Silicon)")
    ap.add_argument("-o", "--output", help="Output .cir path (default: stdout, or <stem>_ltspice.cir)")
    ap.add_argument("--ac", action="store_const", const="ac", dest="analysis", default="tran", help="Enable .ac frequency sweep instead of .tran")
    ap.add_argument("--op", action="store_const", const="op", dest="analysis", help="Enable .op DC operating point instead of .tran")
    ap.add_argument("--amp", type=float, default=0.5, help="Input sine peak amplitude in volts (default: 0.5)")
    ap.add_argument("--freq", type=float, default=440.0, help="Input sine frequency in Hz (default: 440)")
    ap.add_argument("--wav-in", default="", help="Drive Vin from a dry WAV file (LTspice wavefile=)")
    ap.add_argument("--wav-out", default="", help="Write LTspice output WAV (.wave directive)")
    ap.add_argument("--params", action="store_true", help="Emit .param variables for linear pots so you can .step them in LTspice")
    args = ap.parse_args()

    pedal = Path(args.pedal)
    if not pedal.is_file():
        sys.exit(f"error: cannot find {pedal}")

    overrides = {}
    for item in args.knobs:
        if "=" not in item:
            sys.exit(f"error: expected Name=value, got '{item}'")
        k, v = item.split("=", 1)
        overrides[k] = v

    text, warnings = export_pedal(
        pedal, overrides, args.analysis, args.amp, args.freq,
        args.wav_in, args.wav_out, args.params,
    )

    if not args.output or args.output == "-":
        sys.stdout.write(text)
    else:
        out_path = Path(args.output)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(text, encoding="utf-8")
        print(f"Wrote {out_path}", file=sys.stderr)

    if warnings:
        print(f"Warnings ({len(warnings)}):", file=sys.stderr)
        for w in warnings:
            print(f"  - {w}", file=sys.stderr)


if __name__ == "__main__":
    main()
