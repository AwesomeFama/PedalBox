"""Measures transistors, JFETs and diodes with the tester and turns them into .model lines.
  python tester.py check                        is the board wired right?
  python tester.py calibrate [--ref 10000] [--ref-c 23]    empty socket, wire link, a known resistor, optional reference temperature
  python tester.py pnp AC128-1 [--ge]           measure a part: npn, pnp, njf, pjf or diode, and a name for it. --ge: germanium
  python tester.py fit AC128-1 [AC128-2 ...] [--like germanium] [--from 5u --to 500u]
                                                the .model line. --like: the present model, to compare with and to take the rest from
--port COM5 if there are several serial ports.
--sim runs everything on a simulated board, to try it without one: calibrate --sim, then pnp demo --sim --like germanium (the simulated part is that model) and fit demo --sim."""
import argparse, json, subprocess, sys, time
from pathlib import Path
import numpy as np
import parts

HERE = Path(__file__).resolve().parent; MEASURED = HERE/'measured'; CAL = HERE/'calibration.json'; EXE = HERE.parent/'out/tester-sim.exe'
GAIN = 2.5; TOP = 10.1; FULL = {0: 6.144, 1: 4.096, 2: 2.048, 3: 1.024, 4: .512, 5: .256}
# ADC order is B then C. The last resistor is always in series with the relay network.
OHMS = ((1033000, 33000+1e6/11, 33000), (1001500, 1500+1e6/101, 1500))
REVISION = 2
ACROSS = {0: 22e6, 1: 15e6, 2: 4.9e6, 3: 2.4e6, 4: 710e3, 5: 710e3}; COMMON = {0: 10e6, 1: 6e6, 2: 6e6, 3: 3e6, 4: 100e6, 5: 100e6}  # the ADS1115's own load, by its data sheet
MOST, WATTS = .009, .02                                                   # amperes and watts a part is given at most

class Wire:
    """The board on a serial port, or the simulated one: a line out, a line back."""
    def __init__(self, port=None, sim=None):
        self.sim = None
        if sim is not None: self.sim = subprocess.Popen([str(EXE), *map(str, sim)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1); return
        try: import serial; from serial.tools import list_ports
        except ImportError: sys.exit('The serial port needs a package: python -m pip install pyserial')
        found = [p.device for p in list_ports.comports()]
        if not port:
            if len(found) != 1: sys.exit(f'Say which port the board is on, for example --port {found[0] if found else "COM5"}. Ports now: {", ".join(found) or "none"}')
            port = found[0]
        try: self.port = serial.Serial(port, 115200, timeout=25)
        except serial.SerialException as e: sys.exit(f'{port} does not open: {e}\nIs the Arduino program\'s serial monitor open?')
        time.sleep(2.2); self.port.reset_input_buffer()                   # an Arduino starts over when its port is opened
    def ask(self, s):
        if self.sim: self.sim.stdin.write(s+'\n'); self.sim.stdin.flush(); a = self.sim.stdout.readline().strip()
        else: self.port.write((s+'\n').encode()); a = self.port.readline().decode(errors='replace').strip()
        if a.startswith('error converter'): sys.exit('An ADS1115 does not answer. Check SDA, SCL, 5 V and that ADDR is on ground on one and on 5 V on the other.')
        if a.startswith('error outputs'): sys.exit('The MCP4728 does not answer at 0x60. Check SDA, SCL and 5 V.')
        if not a or a.startswith('error'): sys.exit(f'The board answered "{a}" to "{s}". Is the sketch in firmware/ on it?')
        return a

class Bench:
    power_limit, current_limit = WATTS, MOST
    def __init__(self, wire, cal=None):
        self.w, self.cal, self.last = wire, cal, {}; self.range = [0, 0]; self.near = [.1, .1]; self.force = np.zeros(3)
        if wire.ask('?') != f'pedal-box-tester {REVISION}': sys.exit('R2 hardware and the matching tester sketch are required.')
        if cal is not None: self.load_calibration(cal)
    def load_calibration(self, cal):
        if cal.get('revision') != REVISION: sys.exit('Recalibrate the R2 hardware before measuring.')
        self.cal = cal
    def set(self, c, b, e, ranges=None, ms=12):
        """Volts for the three drivers, then C and B ranges (0 high resistance, 2 low)."""
        if ranges is not None: self.range = list(ranges)
        self.force = np.clip([c, b, e], 0, TOP); d = self.cal['drive'] if self.cal else [[0, 1]]*3; codes = [int(np.clip(round((v-o)/g/GAIN*1e3), 0, 4095)) for v, (o, g) in zip(self.force, d)]
        bits = sum({0: 0, 1: 1, 2: 2}[r] << 2*k for k, r in enumerate(self.range)); self.w.ask(f'p {codes[0]} {codes[1]} {codes[2]} 2000 {bits} {ms+8*(0 in self.range)}')
    def off(self, ms=0): self.w.ask(f'w {int(ms)}')
    def raw(self, pairs, cycles=1, fixed=None):
        """One input pair of each converter (the base's, the collector's), in volts at the socket's side of the dividers, and the converters' ranges. fixed: do not choose the range."""
        g = [fixed or self.last.get((k, p), 2) for k, p in enumerate(pairs)]
        for _ in range(7):
            _, a, b, n, _ = self.w.ask('m '+' '.join(str(0x80 | p << 4 | r << 1) for p, r in zip(pairs, g))+f' {cycles}').split(); c = [int(a)/int(n), int(b)/int(n)]
            if fixed: break
            new = [r-1 if abs(x) > 31000 and r > (0 if p > 3 else 1) else r+1 if abs(x) < 13500 and r < 5 else r for x, r, p in zip(c, g, pairs)]
            if new == g: break
            g = new
        for k, p in enumerate(pairs): self.last[k, p] = g[k]
        return np.array([x*FULL[r]/32768*GAIN*(1+6e3/COMMON[r]+(12e3/ACROSS[r] if p < 4 else 0)) for x, r, p in zip(c, g, pairs)]), g
    def read(self, cycles=1):
        """Currents into the collector and the base, voltages collector-emitter and base-emitter, all with the calibration."""
        d, gd = self.raw((0, 0), cycles); v, gv = self.raw((2, 2), cycles); c = self.cal; out = []
        for k in (0, 1):                                                  # 0: the converter of the base, 1: that of the collector
            r = self.range[1-k]; o, s = c['link'][k][str(gv[k])]; v[k] = v[k]/c['trim'][k][str(gv[k])]-(o+s*self.force[2])
            o, s = c['empty'][k][r][str(gd[k])]; out.append((d[k]/c['trim'][k][str(gd[k])]-(o+s*(self.force[2]+v[k])))/c['ohms'][k][r])
        return np.array([out[1], out[0], v[1], v[0]])
    def fuzz(self, i, r, k): return max(5e-5/self.cal['ohms'][k][r], 2e-11)       # what a current is worth at the bottom of a range
    def temperature(self):
        self.set(*self.force); (a, _), _ = self.raw((6, 6), 2, 1); (_, b), _ = self.raw((6, 6), 2, 1); q = b/a
        if not .02 < q < .98: return None
        return 1/(1/298.15+np.log(q/(1-q))/3950)-273.15+(self.cal or {}).get('temperature_offset', 0.)
    def bias(self, e, c, b, sign, cycles=2):
        """Takes the part to a point. c, b: ('v', volts from the emitter) or ('i', amperes), or None for a pin that is left alone. Everything as for an NPN; sign turns it round."""
        want = [c, b]
        def pick(k, current, headroom):
            return next((r for r in (0, 1) if abs(current)*self.cal['ohms'][1-k][r] < headroom), 2)
        i = np.zeros(2); v = np.array([w[1] if w and w[0] == 'v' else self.near[k] for k, w in enumerate(want)])
        r = [pick(k, w[1], 4.5) if w and w[0] == 'i' else 0 if w is None else 1 for k, w in enumerate(want)]
        old = None
        energy = 0.
        def sample(n):
            nonlocal energy
            start = time.perf_counter()
            m = self.read(n)
            ic, ib, vc, vb = m
            power = abs(ic*vc)+abs(ib*vb)
            energy += power*(time.perf_counter()-start+.025 if not self.w.sim else .025+.05*n)
            if power > self.power_limit or max(abs(ic), abs(ib), abs(ic+ib)) > self.current_limit:
                self.off(min(8000, max(100, energy*1e6)))
                return None
            return m
        for turn in range(9):
            f = np.zeros(2)
            for k, w in enumerate(want): R = self.cal['ohms'][1-k][r[k]]; f[k] = 0 if w is None else (w[1]+i[k]*R if w[0] == 'v' else v[k]+w[1]*R)
            if old is not None:                                           # a straight line through the last two tries, where one of them alone creeps
                for k, w in enumerate(want):
                    if w and w[0] == 'v' and r[k] == old[2][k] and abs(v[k]-old[1][k]) > 1e-4: slope = np.clip((old[3][k]-old[0][k])/(v[k]-old[1][k]), 1, 40); f[k] = old[3][k]+(w[1]-v[k])*slope
            # For a passive DUT, pin power = i*(drive-i*R) <= drive^2/(4R).
            # Limit even intermediate guesses, before applying them. Reserve margin for calibration.
            f = sign*(np.clip(e+sign*f, 0, TOP)-e)
            resistances = [self.cal['ohms'][1-k][r[k]] for k in (0, 1)]
            bound = sum(x*x/(4*R) for x, R in zip(f, resistances))
            short = sum(abs(x)/R for x, R in zip(f, resistances))
            scale = max(1., np.sqrt(bound/(.95*self.power_limit)), short/(.98*self.current_limit))
            f /= scale
            self.set(e+sign*f[0], e+sign*f[1], e, r)
            m = sample(1)
            if m is None: return None
            i1, v1 = sign*m[:2], sign*m[2:]
            r1 = [r[k] if not w or w[0] == 'i' else pick(k, i1[k], .9) for k, w in enumerate(want)]
            near = all(w is None or (abs(v1[k]-w[1]) < max(3e-3, .02*abs(w[1])) if w[0] == 'v' else abs(i1[k]-w[1]) < max(5e-3/self.cal['ohms'][1-k][r[k]], .03*abs(w[1]))) for k, w in enumerate(want))
            old = (f if old is None else old[3], v, list(r), f) if r1 == r else None; i, v = i1, v1
            if r1 == r and (near or scale > 1): break
            if turn > 5: r1 = [max(a, b) for a, b in zip(r1, r)]          # a point between two ranges stays on the safer one
            r = r1
        watts = abs(i[0]*v[0])+abs(i[1]*v[1]); m = sample(1 if watts > .003 else cycles+2*(0 in r))
        if m is None: return None
        i, v = sign*m[:2], sign*m[2:]
        self.near = [x if w and w[0] == 'i' else y for w, x, y in zip(want, v, self.near)]
        if energy > 2e-5: self.off(min(energy*1e6, 8000))
        return [i[0], i[1], v[0], v[1], self.fuzz(i[0], self.range[0], 1), self.fuzz(i[1], self.range[1], 0), 2e-4]

def check(b):
    b.cal = None; ok = True; b.set(5, 5, 5, (0, 0), 50)
    def say(name, v, want, tol, hint):
        nonlocal ok; good = abs(v-want) < tol; ok &= good; print(f'{"ok   " if good else "WRONG"} {name}: {v:.3f}, expected {want:.3f}'+('' if good else f'\n      {hint}'))
    for level in (1, 5, 9):
        b.set(level, level, level, (0, 0), 50); v = {p: b.raw((p, p))[0] for p in (4, 5, 7)}
        for k, divider in enumerate(('R38/R39', 'R28/R29')):
            say(f'E driver at {level} V, ADC {k}', v[7][k], level, .25+.02*level, f'Check IC1C, R19 and {divider} to A3.')
        say(f'C driver at {level} V', v[4][1], level, .25+.02*level, 'The C driver (IC1A) and its divider to A0 of the converter at 0x49.'); say(f'C pin at {level} V', v[5][1], level, .25+.02*level, 'The C follower (IC2A), 1M between driver and pin, the divider to A1 at 0x49. The socket must be empty.')
        say(f'B driver at {level} V', v[4][0], level, .25+.02*level, 'The B driver (IC1B) and its divider to A0 of the converter at 0x48.'); say(f'B pin at {level} V', v[5][0], level, .25+.02*level, 'The B follower (IC2B), 1M between driver and pin, the divider to A1 at 0x48. The socket must be empty.')
    t = b.temperature(); print(f'{"ok   " if t is not None and 5 < t < 45 else "WRONG"} temperature: {"no sensor" if t is None else f"{t:.1f} C"}'); ok &= t is not None and 5 < t < 45; b.off()
    print('The board looks right. The relays are checked by calibrate.' if ok else 'Something is wired wrong; start with the first WRONG line.'); return ok

def calibrate(b, ohms, ready, reference_c=None):
    """Empty socket: what the dividers and leaks read as current. Wire link: what they read as voltage. The known resistor: the size of the sense resistors and of the converters' ranges."""
    levels = (1.2, 5, 8.8); b.cal = None; ready('Leave the socket empty.'); b.off(200); x = []
    for level in (1, 3, 5, 7, 9): b.set(level, level, level, (0, 0), 40); v = b.raw((4, 4), 2)[0]; x.append([v[1], v[0], b.raw((7, 7), 2)[0].mean()])
    cal = {'drive': [[float(o), float(g)] for g, o in (np.polyfit((1, 3, 5, 7, 9), np.array(x)[:, k], 1) for k in range(3))]}; b.cal = {**cal}
    table = lambda pair, ranges, n: [{str(g): [float(o), float(s)] for g in range(1, 6) for s, o in [np.polyfit(levels, y[:, g-1, k], 1)]} for y in [np.array([[b.raw((pair, pair), n, g)[0] for g in range(1, 6)] for l in levels if not b.set(l, l, l, ranges, 40)])] for k in (0, 1)]
    cal['revision'] = REVISION
    if reference_c is not None:
        t = b.temperature()
        if t is None or not np.isfinite(reference_c) or abs(reference_c-t) > 3:
            b.off(); sys.exit('Check thermometer and reference temperature. Offset must be within 3 C.')
        cal['temperature_offset'] = reference_c-t
    apart = [(4, 6), (6, 4)]                                                # collector and base a volt off the emitter, both ways: tells an empty socket from a full one
    for c, bb in apart:
        b.set(c, bb, 5, (0, 0), 60)
        if max(abs(b.raw((0, 0), 2)[0])) > .1: b.off(); sys.exit('The empty socket draws current. Is something in it, or is a pin wired wrong?')
    empty = [table(0, (r, r), 4) for r in (0, 1, 2)]; cal['empty'] = [[empty[r][k] for r in (0, 1, 2)] for k in (0, 1)]
    ready('Put a wire link across all three pins, C, B and E.')
    for c, bb in apart:
        b.set(c, bb, 5, (0, 0), 60)
        if max(abs(b.raw((2, 2), 2)[0])) > .1: b.off(); sys.exit('The three pins are not at the same voltage. Is the link in, and does it reach all of them?')
    cal['link'] = table(2, (0, 0), 4)
    cal['trim'], cal['ohms'] = [None, None], [None, None]
    for k, pin in ((1, 'C'), (0, 'B')):
        ready(f'Put the {ohms:g} ohm resistor between {pin} and E.'); e = 2.; own = lambda v, r: (v if k else 0, 0 if k else v, r if k else 0, 0 if k else r)
        def state(v, r): c, bb, rc, rb = own(v, r); b.set(e+c, e+bb, e, (rc, rb), 60)
        trim_range = 1 if k else 2  # choose drives that keep both drops inside the highest PGA range
        state(1. if k else .75, trim_range); d = np.array([b.raw((0, 0), 8, g)[0][k]-np.dot(cal['empty'][k][trim_range][str(g)], (1, e+(.5 if k else .175))) for g in range(1, 6)]); v = np.array([b.raw((2, 2), 8, g)[0][k]-np.dot(cal['link'][k][str(g)], (1, e)) for g in range(1, 6)])
        if abs(v[1]) < .1: b.off(); sys.exit(f'No voltage across the resistor. Check the link between {pin} and E and the range relays.')
        t = (d/d[1]+v/v[1])/2; cal['trim'][k] = {str(g): float(t[g-1]) for g in range(1, 6)}; found = []
        for r, volts in ((0, 7.5), (1, 1. if k else 6.), (2, 6.)):
            state(volts, r); dd, gd = b.raw((0, 0), 8); vv, gv = b.raw((2, 2), 8); vv = vv[k]/t[gv[k]-1]-np.dot(cal['link'][k][str(gv[k])], (1, e)); dd = dd[k]/t[gd[k]-1]-np.dot(cal['empty'][k][r][str(gd[k])], (1, e+vv)); found.append(float(dd/(vv/ohms)))
        cal['ohms'][k] = found; print(f'  {pin}: sense resistors {found[0]/1e6:.4f} M, {found[1]/1e3:.4f} k, {found[2]:.2f} ohm')
        for got, want in zip(found, OHMS[k]):
            if not .9 < got/want < 1.1: b.off(); sys.exit(f'{got:.4g} ohm where {want:.4g} should be: the relay of {pin} does not close, a resistor is another value, or the known one is not between {pin} and E.')
    b.off(); cal['when'] = time.strftime('%Y-%m-%d %H:%M'); return cal

def measure(b, kind, say=lambda s: None, germanium=False):
    """Takes a part through its range. Points are as for an NPN or an N channel."""
    b.power_limit, b.current_limit = (.007, .0045) if germanium else (WATTS, MOST)
    b.near = [.1, .1]; sign = -1 if kind in ('pnp', 'pjf') else 1; low, high = 1., 9.2; e = low if sign > 0 else high; points = []
    def temperature():
        b.set(e, e, e, (0, 0), 100)
        t = b.temperature()
        b.off()
        if t is None: sys.exit('No temperature: is the sensor connected?')
        return t
    warm = [temperature()]
    # Test with only the megohm paths before closing any contacts.
    b.set(e+sign*(-.25 if kind == 'diode' else .25), e, e, (0, 0))
    probe = b.read()
    b.off()
    if abs(probe[0]) > 1e-6 or abs(probe[1]) > 1e-6: sys.exit('Unexpected current on the high resistance range. Check socket and relays.')
    if kind == 'diode' and abs(probe[2]) < .0005: sys.exit('Diode looks shorted. Check C and E.')
    leakage = []
    def repeat_leakage():
        if not germanium or kind not in ('diode', 'npn', 'pnp'): return
        # Keep these independent of the fit and restore the last current-source estimate.
        saved = b.near
        p = b.bias(5., ('v', -1.), None, 1) if kind == 'diode' else b.bias(e, ('v', 1.), ('i', 0.), sign)
        b.near = saved
        b.off()
        if p is None: sys.exit('Leakage check exceeded the germanium limits.')
        leakage.append([float(x) for x in p[:4]])
    def go(c, bb, at=None):
        if len(points) >= 20*len(warm): warm.append(temperature())
        p = b.bias(e if at is None else at, c, bb, sign)
        if p is not None: points.append(p); say(p)
        return p
    if kind == 'diode':
        repeat_leakage()
        for j, i in enumerate(np.geomspace(1e-8, .004 if germanium else .0055, 25)):
            if j == 16: repeat_leakage()
            go(('i', i), None)
        if not any(p[0] > 1e-3 and p[2] > .01 for p in points): b.off(); sys.exit('It does not conduct. Is the anode in C and the cathode in E?')
        for v in (.03, .1, .3, 1, 2, 4, 6, 8): go(('v', -v), None, 9.8)
    elif kind in ('npn', 'pnp'):
        repeat_leakage()
        for v in (.3, 1, 3, 7): go(('v', v), ('v', 0.)); go(('v', v), ('v', -.3)); go(('v', v), ('i', 0.))
        p, q = b.bias(e, ('v', 1), ('i', 0.), sign), b.bias(e, ('v', 1), ('i', 4e-6), sign)
        if p is None or q is None or q[1] < 2e-6 or q[0]-p[0] < 2*q[1]: b.off(); sys.exit(f'No gain. Is it {"an NPN" if sign > 0 else "a PNP"}, and are its pins in the right holes?')
        ib = 2e-8; full = False
        while ib < 1e-3 and not full:
            if len(leakage) == 1 and ib >= 1e-6: repeat_leakage()
            for v in (.1, .2, .35, .6, 1.2, 3, 7):
                if v > 1 and points and points[-1][0]*v > b.power_limit: continue
                p = go(('v', v), ('i', ib)); full |= p is None or p[0] > min(.005, b.current_limit*.7)
                if p is None: break
            ib *= 2.2
        for v in (.15, .5, 1):
            for i in (1e-6, 1e-5, 1e-4): go(('v', -v), ('i', i), 5.)  # headroom in either direction
    else:
        p = b.bias(e, ('v', 3), ('v', 0.), sign)
        if p is None: sys.exit('Too much current with the gate at the source. Is the channel the right type, and are drain, gate and source in C, B and E?')
        if p[0] < 1e-5: b.off(); sys.exit(f'Hardly any current with the gate at the source. Is it {"an N" if sign > 0 else "a P"} channel JFET, and are its pins in the right holes?')
        idss = p[0]; e = 5.; off = None
        for v in np.arange(0, 5, .25):
            q = b.bias(5., ('v', 3), ('v', -v), sign)
            if q is not None and q[0] < max(2e-7, 1e-4*idss): off = v; break
        if off is None: off = 5.
        e = np.clip(off+.4, low, 5) if sign > 0 else np.clip(TOP-off-.4, 5, high); far = (TOP-e if sign > 0 else e)-.2
        for x in (0, .1, .2, .3, .4, .5, .6, .7, .8, .9, 1.02):
            for v in (.05, .15, .4, 1, 2, 4, 8):
                if v < far and idss*(1-x)**2*v < b.power_limit: go(('v', v), ('v', -off*x))
        for i in (1e-7, 1e-6, 1e-5, 1e-4): go(('v', .02), ('i', i))
    repeat_leakage()
    warm.append(temperature())
    drift = bool(max(warm)-min(warm) > .5)
    if leakage:
        amps = np.array(leakage)[:, 0]
        drift |= bool(np.ptp(amps) > max(3e-9, .05*abs(np.median(amps))))
    if drift: print('Warning: temperature or leakage drifted. Let the part cool and repeat before relying on the fit.')
    return {'kind': kind, 'celsius': float(np.mean(warm)), 'temperatures': warm, 'leakage_checks': leakage, 'drift': drift,
            'points': [[float(x) for x in p] for p in points], 'when': time.strftime('%Y-%m-%d %H:%M')}

def summary(kind, m, gap, kelvin):
    if kind in ('npn', 'pnp'):
        at = np.array([1e-5, 5e-5, 1e-4, 1e-3, 5e-3]); ib = np.geomspace(1e-9, 1e-3, 200); ic = parts.driven(kind, m, np.full(200, 1.), ib, kelvin, gap)[0]; one = np.ones(1)
        leak = parts.driven(kind, m, 5*one, 0*one, kelvin, gap)[0][0]; good = np.maximum.accumulate(ic); return f'gain at 1 V: '+', '.join(f'{i/np.exp(np.interp(np.log(i), np.log(np.maximum(good, 1e-12)), np.log(ib))):.0f} at {parts.text(i)}A' for i in at if i < good[-1])+f'; collector current with an open base at 5 V '+(f'{parts.text(leak)}A' if leak > 3e-9 else 'too small for the tester')
    one = np.ones(1)
    if kind == 'diode': i = np.geomspace(1e-7, 1e-2, 6); v = np.linspace(0, 3, 6001); y = parts.currents(kind, m, v, v, kelvin, gap)[0][0]; return 'forward voltage '+', '.join(f'{np.interp(x, y, v):.3f} V at {parts.text(x)}A' for x in i)+f'; {parts.text(-parts.currents(kind, m, -5*one, one, kelvin, gap)[0][0][0])}A at -5 V'
    return f'IDSS {parts.text(parts.currents(kind, m, 5*one, 0*one, kelvin, gap)[0][0][0])}A, cut-off {-m["VTO"]:.3f} V'

def off_by(kind, m, points, kelvin, gap, low, high):
    """How far a model is from the measured points: the typical difference of the collector current in per cent (for a bipolar at the measured base current), and of the base voltage or the diode's in millivolts."""
    ic, ib, vce, vbe = np.array(points).T[:4]
    if kind == 'diode': u = ic > max(low, 2e-8); u &= ic < high; v = np.linspace(-.5, 5, 40001); y = parts.currents(kind, m, v, v, kelvin, gap)[0][0]; d = np.interp(ic[u], y, v)-vce[u]; return None, 1e3*np.sqrt(np.mean(d*d))
    if kind in ('npn', 'pnp'): u = (vce > .05) & (ib > 1e-8) & (ic > max(low, 1e-7)) & (ic < high); i, v = parts.driven(kind, m, vce[u], ib[u], kelvin, gap); return 100*np.sqrt(np.mean(np.log(np.maximum(i, 1e-12)/ic[u])**2)), 1e3*np.sqrt(np.mean((v-vbe[u])**2))
    u = (vce > .02) & (abs(ib) < 1e-7) & (ic > max(low, 1e-6)) & (ic < high); i = parts.currents(kind, m, vce[u], vbe[u], kelvin, gap)[0][0]; return 100*np.sqrt(np.mean((i-ic[u])**2/ic[u]**2)), None

def picture(file, kind, points, kelvin, gap, lines):
    import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
    ic, ib, vce, vbe = np.array(points).T[:4]; fig, (a, b) = plt.subplots(1, 2, figsize=(12, 5)); looks = [('#d95f02', '--'), ('#1b6ca8', '-')][-len(lines):]
    if kind == 'diode':
        v = np.linspace(-.05, max(vce), 600); a.semilogy(vce[ic > 0], ic[ic > 0]*1e3, 'k.', label='measured'); r = vce < 0; b.plot(vce[r], ic[r]*1e6, 'k.'); w = np.linspace(min(vce), 0, 200)
        for (n, m), (c, s) in zip(lines, looks): y = parts.currents(kind, m, v, v, kelvin, gap)[0][0]; a.semilogy(v[y > 1e-9], y[y > 1e-9]*1e3, s, color=c, label=n); b.plot(w, parts.currents(kind, m, w, w, kelvin, gap)[0][0]*1e6, s, color=c)
        a.set(xlabel='forward voltage, V', ylabel='mA', title='Forward'); b.set(xlabel='V', ylabel='µA', title='Reverse')
    elif kind in ('npn', 'pnp'):
        u = (ib > 1e-8) & (abs(vce-.35) < .1) & (ic > 0); a.semilogx(ic[u]*1e3, ic[u]/ib[u], 'k.', label='measured'); g = np.geomspace(1.5e-8, max(ib[u]), 80)
        for (n, m), (c, s) in zip(lines, looks): y = parts.driven(kind, m, np.full(80, .35), g, kelvin, gap)[0]; a.semilogx(y*1e3, y/g, s, color=c, label=n)
        o = (abs(ib) < 8e-9) & (vbe > .001) & (vce > .2); b.plot(vce[o], ic[o]*1e6, 'k.'); w = np.linspace(.05, max(vce), 80)
        for (n, m), (c, s) in zip(lines, looks): b.plot(w, parts.driven(kind, m, w, np.full(80, np.median(ib[o]) if o.any() else 0), kelvin, gap)[0]*1e6, s, color=c)
        a.set(xlabel='collector current, mA', ylabel='collector current / base current', title='Gain at 0.35 V'); b.set(xlabel='collector-emitter voltage, V', ylabel='µA', title='Leakage, base open')
    else:
        u = (abs(ib) < 1e-7); sat = u & (abs(vce-vce[u & (vce < 4.5)].max()) < .3); v = np.linspace(min(vbe[sat]), 0, 200); d = np.median(vce[sat]); a.plot(vbe[sat], ic[sat]*1e3, 'k.', label='measured'); b.plot(vce[u], ic[u]*1e3, 'k.'); w = np.linspace(0, max(vce), 100)
        for (n, m), (c, s) in zip(lines, looks):
            a.plot(v, parts.currents(kind, m, np.full(200, d), v, kelvin, gap)[0][0]*1e3, s, color=c, label=n)
            for x in sorted(vbe[sat]): b.plot(w, parts.currents(kind, m, w, np.full(100, x), kelvin, gap)[0][0]*1e3, s, color=c, lw=.8)
        a.set(xlabel='gate-source voltage, V', ylabel='mA', title=f'At {d:.1f} V'); b.set(xlabel='drain-source voltage, V', ylabel='mA', title='Every gate voltage')
    a.legend(); [x.grid(alpha=.3) for x in (a, b)]; fig.tight_layout(); fig.savefig(file, dpi=110); plt.close(fig)

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); p.add_argument('what', choices=['check', 'calibrate', 'fit', *parts.TYPES]); p.add_argument('names', nargs='*'); p.add_argument('--port'); p.add_argument('--ge', action='store_true')
    p.add_argument('--ref', type=parts.number, default=1e4); p.add_argument('--like'); p.add_argument('--from', dest='low', type=parts.number, default=0); p.add_argument('--to', dest='high', type=parts.number, default=1); p.add_argument('--sim', nargs='?', const='1'); p.add_argument('--ref-c', type=float, help='thermometer reference in degrees C at calibration'); a = p.parse_args()
    if a.sim: globals().update(MEASURED=EXE.parent/'tester-sim', CAL=EXE.parent/'tester-sim/calibration.json'); MEASURED.mkdir(parents=True, exist_ok=True)
    if a.what == 'fit':
        if not a.names: p.error('which part?')
        found = []
        for name in a.names:
            f = MEASURED/f'{name}.json'
            if not f.exists(): sys.exit(f'{name} has not been measured. There are: {", ".join(x.stem for x in MEASURED.glob("*.json")) or "none"}')
            d = json.loads(f.read_text()); kind, kelvin, gap = d['kind'], d['celsius']+273.15, .67 if d['germanium'] else 1.11; like = None
            if d.get('drift'): print(f'Warning: {name} drifted during measurement. Repeat at a steady temperature.')
            if a.like:
                like = next((m for n, where, m in parts.models(kind) if n.lower() == a.like.lower()), None)
                if like is None: sys.exit(f'No {parts.TYPES[kind]} model called {a.like} in the pedals. There are: {", ".join(sorted({n for n, _, _ in parts.models(kind)}))}')
            m, sure, told = parts.fit(kind, d['points'], kelvin, d['germanium'], like, a.low, a.high); found.append(m); print(f'\n{name}, {d["celsius"]:.1f} C, {len(d["points"])} points\n{parts.line(name, kind, m, like)}')
            if 'LEAK' in m and told['LEAK'] and m['LEAK'] < 5e8:
                size, pins = f'{m["LEAK"]/1e6:.3g}Meg', 'anode cathode' if kind == 'diode' else 'collector base'
                print(f'R_{name}_leak {pins} {size}      the leakage grows with the voltage; a pedal needs this resistor beside the part for that')
            kept = [k for k, t in told.items() if not t and k != 'LEAK']; print(f'At 27 C: {summary(kind, m, gap, parts.WARM)}'); print(f'The measurement says little about {", ".join(kept)}: '+('as in the present model, or nearly.' if like else 'a usual value.') if kept else 'Every value was measured.')
            lines = [(f'now: {a.like}', parts.complete(kind, like, gap))] if like else []; lines.append(('fitted', m))
            for n, x in lines: i, v = off_by(kind, x, d['points'], kelvin, gap, a.low, a.high); print(f'{n}: off by '+' and '.join(s for s in (i is not None and f'{i:.1f} % in current', v is not None and f'{v:.1f} mV') if s))
            picture(MEASURED/f'{name}.png', kind, d['points'], kelvin, gap, lines); print(f'Picture: {MEASURED/f"{name}.png"}')
        if len(found) > 1: mid = {k: float(np.exp(np.median([np.log(m[k]) for m in found]))) for k in found[0]}; print(f'\nThe middle of {len(found)} parts, value by value:\n{parts.line("typical", kind, mid, like)}')
        return
    if a.sim and not EXE.exists(): sys.exit('Build the simulated board first: python build.py tester')
    b = Bench(Wire(a.port, a.sim.split() if a.sim else None))
    if a.what == 'check': check(b)
    elif a.what == 'calibrate':
        steps = iter(['empty', 'link', f'resistor {a.ref:g} c', f'resistor {a.ref:g} b'])
        def ready(s):
            if a.sim: print(s); b.w.ask('!part '+next(steps))
            else: input(f'{s} Then press Enter. ')
        CAL.write_text(json.dumps(calibrate(b, a.ref, ready, a.ref_c), indent=1)); print(f'Saved: {CAL}')
    else:
        if len(a.names) != 1: p.error('one name for the part')
        if not CAL.exists(): sys.exit('Calibrate first: python tester.py calibrate')
        f = MEASURED/f'{a.names[0]}.json'
        if f.exists() and input(f'{f.name} exists. Measure again and replace it? [y/N] ').lower() != 'y': return
        if a.sim:
            like = next((m for n, _, m in parts.models(a.what) if n.lower() == (a.like or '').lower()), None)
            if like is None: sys.exit(f'--like NAME says which model the simulated part is: {", ".join(sorted({n for n, _, _ in parts.models(a.what)})) or "none of this type in the pedals"}')
            b.w.ask(f'!part {parts.TYPES[a.what]} '+' '.join(f'{k}={v!r}' for k, v in like.items())+(' EG=.67' if a.ge else ''))
        b.load_calibration(json.loads(CAL.read_text()))
        d = measure(b, a.what, lambda p: print(f'  {parts.text(p[0])+"A":>10} {parts.text(p[1])+"A":>10} {p[2]:7.3f} V {p[3]:7.3f} V'), germanium=a.ge); d['germanium'] = a.ge
        MEASURED.mkdir(exist_ok=True); f.write_text(json.dumps(d)); print(f'Saved: {f}\nNext: python tester.py fit {a.names[0]}')

if __name__ == '__main__': main()
