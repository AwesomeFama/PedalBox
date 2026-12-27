#!/usr/bin/env python3
"""Validate, inspect DC operating points, benchmark, and audition any Pedal Box pedal.txt or .cir.

Usage:
    python tools/test_pedal.py "pedals/Boosts and overdrives/TS9/pedal.txt"
    python tools/test_pedal.py my_pedal/pedal.txt Drive=0.8 Level=0.5 --op
    python tools/test_pedal.py my_pedal/pedal.txt --wav dry.wav wet.wav
    python tools/test_pedal.py my_pedal/pedal.txt --wav dry.wav wet.wav --compare ltspice.wav

Requires out/render.exe (build once with: python build.py render).
Works with Python 3 standard library; uses numpy if installed for 1/3-octave comparison.
"""
import argparse
import array
import json
import math
import os
import re
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def find_render_bin() -> Path:
    exe = ROOT / "out" / ("render.exe" if sys.platform == "win32" else "render")
    if not exe.is_file():
        sys.exit(f"error: {exe} not found. Build it once with:\n  python build.py render")
    return exe


def parse_volts(pedal_path: Path):
    """Read .volts in [out] from pedal.txt (defaults to 5.0, 5.0)."""
    vin, vout = 5.0, 5.0
    if pedal_path.suffix.lower() != ".txt":
        return vin, vout
    for raw in pedal_path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw.strip()
        if not line or line.startswith("*"):
            continue
        toks = line.split()
        if toks and toks[0].lower() == ".volts" and len(toks) >= 2:
            try:
                vin = float(toks[1])
                vout = float(toks[2]) if len(toks) >= 3 else vin
            except ValueError:
                pass
    return vin, vout


def make_test_signal(rate: int, secs: float, peak_v: float):
    """Multi-tone guitar-like chord + soft attack envelope (64-bit float array)."""
    n = int(rate * secs)
    freqs = (110.0, 164.81, 220.0, 277.18, 329.63, 440.0, 659.25)
    weights = (0.32, 0.22, 0.25, 0.16, 0.18, 0.14, 0.08)
    buf = array.array("d", [0.0]) * n
    fade = min(int(0.015 * rate), n // 4)
    raw_peak = 0.0
    for i in range(n):
        t = i / rate
        env = (i / fade) if i < fade else math.exp(-1.5 * t)
        s = 0.0
        for f, w in zip(freqs, weights):
            s += w * math.sin(2.0 * math.pi * f * t)
        v = env * s
        buf[i] = v
        if abs(v) > raw_peak:
            raw_peak = abs(v)
    scale = peak_v / max(raw_peak, 1e-12)
    for i in range(n):
        buf[i] *= scale
    return buf


def run_render(exe: Path, pedal: Path, in_f64: Path, out_f64: Path, rate: int, extra_args):
    cmd = [str(exe), str(pedal), str(in_f64), str(out_f64), str(rate), *extra_args]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        msg = (r.stderr or r.stdout).strip()
        raise RuntimeError(msg or f"render failed with exit code {r.returncode}")
    return json.loads(r.stdout.strip())


def read_f64(path: Path):
    data = path.read_bytes()
    arr = array.array("d")
    arr.frombytes(data)
    return arr


def write_f64(path: Path, arr):
    path.write_bytes(arr.tobytes())


def read_wav(path: Path):
    """Read mono/stereo PCM (16/24/32-bit) or 32-bit IEEE float WAV -> (rate, channels_list_of_floats)."""
    raw = path.read_bytes()
    if raw[:4] != b"RIFF" or raw[8:12] != b"WAVE":
        raise ValueError(f"{path}: not a WAVE file")
    pos = 12
    fmt = None
    data = None
    while pos + 8 <= len(raw):
        cid = raw[pos:pos + 4]
        csz = struct.unpack_from("<I", raw, pos + 4)[0]
        body = raw[pos + 8:pos + 8 + csz]
        pos += 8 + csz + (csz & 1)
        if cid == b"fmt ":
            tag, ch, sr, _, _, bps = struct.unpack_from("<HHIIHH", body, 0)
            if tag == 0xFFFE and len(body) >= 40:
                sub = struct.unpack_from("<H", body, 24)[0]
                tag = sub
            fmt = (tag, ch, sr, bps)
        elif cid == b"data":
            data = body
    if fmt is None or data is None:
        raise ValueError(f"{path}: missing fmt/data chunk")
    tag, ch, sr, bps = fmt
    if tag == 3 and bps == 32:
        nsamp = len(data) // 4
        vals = struct.unpack(f"<{nsamp}f", data[:nsamp * 4])
    elif tag == 1 and bps == 16:
        nsamp = len(data) // 2
        vals = [v / 32768.0 for v in struct.unpack(f"<{nsamp}h", data[:nsamp * 2])]
    elif tag == 1 and bps == 24:
        nsamp = len(data) // 3
        vals = []
        for i in range(0, nsamp * 3, 3):
            b0, b1, b2 = data[i], data[i + 1], data[i + 2]
            v = b0 | (b1 << 8) | (b2 << 16)
            if v & 0x800000:
                v -= 0x1000000
            vals.append(v / 8388608.0)
    elif tag == 1 and bps == 32:
        nsamp = len(data) // 4
        vals = [v / 2147483648.0 for v in struct.unpack(f"<{nsamp}i", data[:nsamp * 4])]
    else:
        raise ValueError(f"{path}: unsupported WAV format tag={tag} bits={bps}")
    chans = [array.array("d", vals[c::ch]) for c in range(ch)]
    return sr, chans


def write_wav_f32(path: Path, rate: int, chans):
    """Write 32-bit IEEE float WAV (avoids integer clipping while auditioning/comparing)."""
    nch = len(chans)
    nframes = min(len(c) for c in chans)
    interleaved = array.array("f")
    for i in range(nframes):
        for c in range(nch):
            interleaved.append(float(chans[c][i]))
    pcm = interleaved.tobytes()
    fmt_chunk = struct.pack("<HHIIHH", 3, nch, rate, rate * nch * 4, nch * 4, 32)
    header = b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt_chunk) + 8 + len(pcm)) + b"WAVE"
    path.write_bytes(header + b"fmt " + struct.pack("<I", len(fmt_chunk)) + fmt_chunk
                     + b"data" + struct.pack("<I", len(pcm)) + pcm)


def signal_stats(arr):
    n = len(arr)
    if n == 0:
        return 0.0, 0.0, 0.0
    mean = sum(arr) / n
    peak = 0.0
    ss = 0.0
    for v in arr:
        ac = v - mean
        if abs(ac) > peak:
            peak = abs(ac)
        ss += ac * ac
    rms = math.sqrt(ss / n)
    return mean, peak, rms


def compare_waveforms(ref, got, rate: int):
    n = min(len(ref), len(got))
    if n == 0:
        return 0.0, 0.0, None
    mr = sum(ref[:n]) / n
    mg = sum(got[:n]) / n
    err_e = ref_e = got_e = 0.0
    for i in range(n):
        a = ref[i] - mr
        b = got[i] - mg
        d = a - b
        err_e += d * d
        ref_e += a * a
        got_e += b * b
    esr = err_e / max(ref_e, 1e-30)
    rms_db = 10.0 * math.log10(max(got_e, 1e-30) / max(ref_e, 1e-30))
    band_db = None
    try:
        import numpy as np
        a = np.asarray(ref[:n], dtype=np.float64) - mr
        b = np.asarray(got[:n], dtype=np.float64) - mg
        fa = np.abs(np.fft.rfft(a)) ** 2
        fb = np.abs(np.fft.rfft(b)) ** 2
        freqs = np.fft.rfftfreq(n, 1.0 / rate)
        tot = float(np.sum(fa))
        worst = 0.0
        f = 60.0
        while f < 16000.0:
            m = (freqs >= f / (2 ** (1 / 6))) & (freqs < f * (2 ** (1 / 6)))
            pa, pb = float(np.sum(fa[m])), float(np.sum(fb[m]))
            if pa > 1e-10 * tot:
                worst = max(worst, abs(10.0 * math.log10(max(pb, 1e-30) / max(pa, 1e-30))))
            f *= 2 ** (1 / 3)
        band_db = worst
    except ImportError:
        pass
    return esr, rms_db, band_db


def main():
    ap = argparse.ArgumentParser(description="Validate, inspect DC voltages, benchmark, and audition a Pedal Box file.")
    ap.add_argument("pedal", help="Path to pedal.txt or .cir file")
    ap.add_argument("knobs", nargs="*", help="Optional knob/switch settings as Name=value (e.g. Gain=0.8)")
    ap.add_argument("--rate", type=int, default=48000, help="Sample rate in Hz (default: 48000)")
    ap.add_argument("--op", "--dc", action="store_true", dest="show_op", help="Print full DC operating-point table (like LTspice .op)")
    ap.add_argument("--twice", action="store_true", help="Run at 2x internal oversampling rate")
    ap.add_argument("--pickup", help="Guitar pickup preset (single, humbucker, hot) or raw henry:ohms:farads:pots")
    ap.add_argument("--move", help="Sweep a knob during test: Knob:from:to")
    ap.add_argument("--wav", nargs=2, metavar=("IN.wav", "OUT.wav"), help="Render an input WAV through the pedal to a 32-bit float WAV")
    ap.add_argument("--compare", metavar="REF.wav", help="Compare --wav output against a reference WAV (e.g. LTspice .wave export)")
    args = ap.parse_args()

    exe = find_render_bin()
    pedal = Path(args.pedal)
    if not pedal.is_file():
        sys.exit(f"error: cannot find {pedal}")

    vin_fs, vout_fs = parse_volts(pedal)
    extra = list(args.knobs)
    if args.twice:
        extra.append("twice")
    if args.move:
        extra.append(f"move={args.move}")
    if args.pickup:
        presets = {
            "single":    "2.4:6000:610p:125k",
            "humbucker": "4.4:8000:630p:250k",
            "hot":       "8:16000:650p:250k",
        }
        extra.append("pickup=" + presets.get(args.pickup.lower(), args.pickup))

    with tempfile.TemporaryDirectory(prefix="pedalbox_test_") as tmp:
        tmp = Path(tmp)
        in_f64 = tmp / "in.f64"
        out_f64 = tmp / "out.f64"
        out_r = tmp / "out_r.f64"

        # Mode A: WAV render & optional comparison
        if args.wav:
            in_wav, out_wav = Path(args.wav[0]), Path(args.wav[1])
            sr, chans = read_wav(in_wav)
            print(f"Rendering {in_wav} ({sr} Hz, {len(chans)} ch, {len(chans[0]) / sr:.2f} s) through {pedal.name}...")
            out_chans = []
            for ci, ch in enumerate(chans):
                scaled = array.array("d", (v * vin_fs for v in ch))
                write_f64(in_f64, scaled)
                info = run_render(exe, pedal, in_f64, out_f64, sr, extra + [f"right={out_r}"])
                y = read_f64(out_f64)
                dc, pk, rms = signal_stats(y)
                norm = array.array("d", ((v - dc) / vout_fs for v in y))
                out_chans.append(norm)
                print(f"  ch {ci}: peak={pk:.3f} V ({20*math.log10(max(pk/vout_fs,1e-9)):+.1f} dBFS), "
                      f"load={info['load']*100:.1f}%, iter={info['iterations']:.2f}, stuck={info['stuck']}")
                if len(chans) == 1 and out_r.is_file():
                    yr = read_f64(out_r)
                    # If the pedal itself has two distinct outputs (e.g. JC-120), keep stereo output!
                    if any(abs(a - b) > 1e-9 for a, b in zip(y[:min(1000, len(y))], yr[:min(1000, len(yr))])):
                        dcr, _, _ = signal_stats(yr)
                        out_chans.append(array.array("d", ((v - dcr) / vout_fs for v in yr)))
            write_wav_f32(out_wav, sr, out_chans)
            print(f"Wrote {out_wav} (32-bit float, {len(out_chans)} ch, full scale = {vout_fs:g} V)")

            if args.compare:
                ref_sr, ref_ch = read_wav(Path(args.compare))
                if ref_sr != sr:
                    print(f"WARNING: sample rate mismatch (ref {ref_sr} Hz vs render {sr} Hz)")
                esr, rms_db, band_db = compare_waveforms(ref_ch[0], out_chans[0], sr)
                bstr = f", worst 1/3-oct={band_db:.3f} dB" if band_db is not None else " (install numpy for 1/3-oct bands)"
                print(f"Compare vs {args.compare}: ESR={esr:.3e} ({esr*100:.4f}%), RMS diff={rms_db:+.3f} dB{bstr}")
            return

        # Mode B: Built-in multi-level diagnostic test
        print(f"=== Pedal Box Check: {pedal} ===")
        print(f"Full scale: in={vin_fs:g} V, out={vout_fs:g} V | rate={args.rate} Hz{' (2x)' if args.twice else ''}")
        levels = [("Quiet  (0.05 V)", 0.05), ("Normal (0.50 V)", 0.50), ("Hot    (3.00 V)", 3.00)]
        rest_data = None
        max_peak = 0.0
        any_stuck = 0
        for idx, (label, amp) in enumerate(levels):
            sig = make_test_signal(args.rate, 0.5, amp)
            write_f64(in_f64, sig)
            run_extra = extra + (["rest"] if idx == 0 else [])
            info = run_render(exe, pedal, in_f64, out_f64, args.rate, run_extra)
            if idx == 0:
                print(f"Circuit: {info['junctions']} junctions (limit 48), {info['capacitors']} caps/coils (limit 96), "
                      f"{info['nodes']} nodes | over={info['over']}x | latency={info['latency']} samp | "
                      f"start={info['start_ms']:.1f} ms | knob={info['knob_us']:.1f} us")
                rest_data = info.get("rest")
                print(f"\n  {'Level':16s} | {'Peak Out':>9s} {'Gain':>8s} {'dBFS':>7s} | {'Load':>6s} {'p99.9':>6s} | {'Iter':>5s} {'Worst':>5s} {'Stuck':>5s}")
                print("  " + "-" * 80)
            y = read_f64(out_f64)
            dc, pk, rms = signal_stats(y)
            max_peak = max(max_peak, pk)
            any_stuck += info["stuck"]
            in_dc, in_pk, in_rms = signal_stats(sig)
            gain_db = 20.0 * math.log10(max(rms, 1e-12) / max(in_rms, 1e-12))
            dbfs = 20.0 * math.log10(max(pk / vout_fs, 1e-12))
            print(f"  {label:16s} | {pk:8.3f}V {gain_db:+7.1f}dB {dbfs:+6.1f} | "
                  f"{info['load']*100:5.1f}% {info['load_p999']*100:5.1f}% | "
                  f"{info['iterations']:5.2f} {info['worst']:5d} {info['stuck']:5d}")

        print()
        if any_stuck:
            print(f"WARNING: {any_stuck} sample(s) did not converge (stuck > 0). Check floating nodes or extreme component values.")
        else:
            print("Stability: PASS (0 stuck samples across quiet, normal, and hot inputs).")

        if max_peak > vout_fs * 1.25:
            suggested = max(5.0, round(max_peak * 1.3, 1))
            print(f"Tip: Hot output reached {max_peak:.2f} V (above .volts out = {vout_fs:g} V). Consider setting: .volts {vin_fs:g} {suggested:g}")
        elif max_peak < 1e-4:
            print("WARNING: Output is nearly silent (< 0.1 mV). Check .in / .out node names, switches, or biasing.")

        if args.show_op and rest_data:
            print("\n=== DC Operating Point (.op) ===")
            items = sorted(rest_data.items(), key=lambda kv: kv[0].lower())
            cols = 3
            rows = math.ceil(len(items) / cols)
            for r in range(rows):
                parts = []
                for c in range(cols):
                    i = r + c * rows
                    if i < len(items):
                        k, v = items[i]
                        parts.append(f"  {k:16s} = {v:+10.4f} V")
                print("".join(parts))


if __name__ == "__main__":
    main()
