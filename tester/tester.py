"""Measures transistors, JFETs and diodes with the tester and turns them into .model lines.
  python tester.py check                        is the board wired right?
  python tester.py calibrate [--ref 10000] [--ref-c 23]    empty socket, wire link, a known resistor, optional reference temperature
  python tester.py pnp AC128-1 [--ge]           measure a part: npn, pnp, njf, pjf or diode, and a name for it. --ge: germanium
  python tester.py fit AC128-1 [AC128-2 ...] [--like germanium] [--from 5u --to 500u]
                                                the .model line. --like: the present model, to compare with and to take the rest from
  python tester.py diode LED-1 [--max-v 4]      --max-v: the most it may get in reverse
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
DIRTY = 1e-8                                                              # amperes per volt from pin to pin: more is not worth taking off
REVERSE = 1., 9.5                                                         # volts --max-v may ask for: identifying a diode takes 1, and the supply gives 9.8 at most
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
        if cal.get('revision') != REVISION or 'between' not in cal: sys.exit('Recalibrate the R2 hardware before measuring.')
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
            _, a, b, n, full = self.w.ask('m '+' '.join(str(0x80 | p << 4 | r << 1) for p, r in zip(pairs, g))+f' {cycles}').split(); c = [int(a)/int(n), int(b)/int(n)]
            if fixed: break
            clipped = full == '1'
            new = [r-1 if (abs(x) > 31000 or clipped) and r > (0 if p > 3 else 1) else r+1 if abs(x) < 13500 and not clipped and r < 5 else r for x, r, p in zip(c, g, pairs)]
            if new == g: break
            g = new
        for k, p in enumerate(pairs): self.last[k, p] = g[k]
        return np.array([x*FULL[r]/32768*GAIN*(1+6e3/COMMON[r]+(12e3/ACROSS[r] if p < 4 else 0)) for x, r, p in zip(c, g, pairs)]), g
    def read(self, cycles=1):
        """Currents into the collector and the base, voltages collector-emitter and base-emitter, all with the calibration."""
        return self.exact(self.seen(cycles))
    def seen(self, cycles=1): return *self.raw((0, 0), cycles), *self.raw((2, 2), cycles), self.force[2], tuple(self.range)
    def exact(self, seen):
        d, gd, v, gv, e, ranges = seen; v = v.copy(); c = self.cal; out = []
        for k in (0, 1):                                                  # 0: the converter of the base, 1: that of the collector
            r = ranges[1-k]; o, s = c['link'][k][str(gv[k])]; v[k] = (v[k]-(o+s*e))/c['trim'][k][str(gv[k])]
            o, s = c['empty'][k][r][str(gd[k])]; out.append((d[k]-(o+s*(e+v[k])))/c['trim'][k][str(gd[k])]/c['ohms'][k][r])
        ce, cb, be = c['between']; across = (v[1]-v[0])*cb                # what flows between the pins beside the part
        return np.array([out[1]-v[1]*ce-across, out[0]-v[0]*be+across, v[1], v[0]])
    def fuzz(self, i, r, k): return max(5e-5/self.cal['ohms'][k][r], 2e-11)       # what a current is worth at the bottom of a range
    def temperature(self):
        self.set(*self.force); (a, b), _ = self.raw((6, 6), 2, 1); q = b/a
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
            ce, cb, be = self.cal['between']; beside = v[0]*ce+(v[0]-v[1])*cb, v[1]*be-(v[0]-v[1])*cb   # the drivers feed the leaks between the pins too
            for k, w in enumerate(want): R = self.cal['ohms'][1-k][r[k]]; f[k] = 0 if w is None else (w[1]+(i[k]+beside[k])*R if w[0] == 'v' else v[k]+(w[1]+beside[k])*R)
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
            r1 = [r[k] if not w or w[0] == 'i' else pick(k, i1[k], max(.9, min((TOP-e if sign > 0 else e)-w[1]-.4, 2.)) if w[1] > 3. else .9) for k, w in enumerate(want)]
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

LOW, HIGH = 10.8, 13.                                                     # volts behind D1: C, B and E have to reach 10, and D6 begins to conduct at 13.3
def supply(b):
    """Volts behind D1, before JP1, and what is wrong with them. The Nano compares them with the thermometer's drive, which the converter at 0x48 knows better than the Nano its own 5 V."""
    b.set(0, 0, 0, (0, 0), 5); _, x, y, _ = b.w.ask('v').split(); known = b.raw((6, 6), 2, 1)[0][0]/GAIN
    if not known > 1: b.off(); sys.exit(f'The thermometer\'s drive (output D of the MCP4728, A2 at 0x48) is at {known:.2f} V instead of 2 V.')
    if not int(y): b.off(); sys.exit('The Nano\'s A1 does not see output D of the MCP4728.')
    v = int(x)/int(y)*known*133/33
    return v, 'It is not plugged in, F1 has tripped or the plug has its plus outside.' if v < 1 else f'{v:.1f} V behind D1 is too low.' if v < LOW else f'{v:.1f} V behind D1 is too high, and the op-amps die at 16 V. Unplug it: it has to be a regulated 12 V supply.' if v > HIGH else None

def check(b):
    b.cal = None; ok = True; v, wrong = supply(b)
    print(f'{"WRONG" if wrong else "ok   "} 12 V supply: {v:.1f} V behind D1'+(f'\n      {wrong}' if wrong else ''))
    if wrong: b.off(); print('Leave JP1 open until this is right.'); return False
    b.set(5, 5, 5, (0, 0), 50)
    if max(max(b.raw((p, p))[0]) for p in (4, 5, 7)) < 3: b.off(); print('The supply is right, and C, B and E do not move because JP1 is open. JP1 can be soldered now; on stripboard, put in IC1 and IC2. Unplug first, and run check again afterwards.'); return False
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

def plugged(b):
    v, wrong = supply(b)
    if wrong: b.off(); sys.exit(f'The 12 V supply: {wrong}')

def drip(b, pin, rest, slope):
    """What leaks from the line of C or B to ground and to 12 V. With an empty socket the 1M range shows it and the lowest range does not, while both have the same dividers. rest, slope: amperes at 0 V, and more per volt."""
    high = max(-rest/12, 0.); low = max(slope-high, 0.); seen = False
    for g, where in ((low, 'ground'), (high, '12 V')):
        if g > DIRTY: b.off(); sys.exit(f'{pin} leaks to {where}: {1e-6/g:.0f} Mohm is too little. Clean the board round the socket, the relays and IC2 and dry it, then calibrate again.')
        if g > DIRTY/10: seen = True; print(f'  {pin} leaks to {where}: {1e-6/g:.0f} Mohm. It is taken off, but it changes with the humidity: clean the board, or calibrate again just before measuring.')
    total = low+high
    if total > DIRTY: b.off(); sys.exit(f'{pin} leaks to the rails: {1e-6/total:.0f} Mohm is too little. Clean the board round the socket, the relays and IC2 and dry it, then calibrate again.')
    if not seen and total > DIRTY/10: print(f'  {pin} leaks to the rails: {1e-6/total:.0f} Mohm. It is taken off, but it changes with the humidity: clean the board, or calibrate again just before measuring.')

def calibrate(b, ohms, ready, reference_c=None):
    """Empty socket: what the dividers and leaks read as current. Wire link: what they read as voltage. The known resistor: the size of the sense resistors and of the converters' ranges."""
    levels = (1.2, 5, 8.8); b.cal = None; plugged(b); ready('Leave the socket empty.'); b.off(200); x = []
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
        if max(abs(b.raw((0, 0), 2)[0])) > .15: b.off(); sys.exit('The empty socket draws current. Is something in it, is a pin wired wrong, or is the board dirty or damp?')
    beside = []                                                             # C and B one at a time 4 V to each side of E: what leaks from pin to pin
    for c, bb in ((9, 5), (1, 5), (5, 9), (5, 1)): b.set(c, bb, 5, (0, 0), 60); beside.append(b.seen(8))
    empty = [table(0, (r, r), 4) for r in (0, 1, 2)]; cal['empty'] = [[empty[r][k] for r in (0, 1, 2)] for k in (0, 1)]
    for k, pin in ((1, 'C'), (0, 'B')): drip(b, pin, *(np.subtract(cal['empty'][k][0]['2'], cal['empty'][k][2]['2'])/(OHMS[k][0]-OHMS[k][2])))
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
            state(volts, r); dd, gd = b.raw((0, 0), 8); vv, gv = b.raw((2, 2), 8); vv = (vv[k]-np.dot(cal['link'][k][str(gv[k])], (1, e)))/t[gv[k]-1]; dd = (dd[k]-np.dot(cal['empty'][k][r][str(gd[k])], (1, e+vv)))/t[gd[k]-1]; found.append(float(dd/(vv/ohms)))
        cal['ohms'][k] = found; print(f'  {pin}: sense resistors {found[0]/1e6:.4f} M, {found[1]/1e3:.4f} k, {found[2]:.2f} ohm')
        for got, want in zip(found, OHMS[k]):
            if not .9 < got/want < 1.1: b.off(); sys.exit(f'{got:.4g} ohm where {want:.4g} should be: the relay of {pin} does not close, a resistor is another value, or the known one is not between {pin} and E.')
    b.off(); cal['between'] = [0., 0., 0.]; b.cal = cal; rows, amps = [], []
    for ic, ib, vce, vbe in map(b.exact, beside): rows += [[vce, vce-vbe, 0, 1, 0], [0, vbe-vce, vbe, 0, 1]]; amps += [ic, ib]
    cal['between'] = [float(x) for x in np.linalg.lstsq(np.array(rows), np.array(amps), rcond=None)[0][:3]]; worst = max(cal['between'])
    print('  between the pins: '+', '.join(f'{pins} '+(f'{1e-6/g:.0f} Mohm' if g > 1e-11 else 'over 100 Gohm') for pins, g in zip(('C-E', 'C-B', 'B-E'), cal['between']))+', taken off every reading')
    if worst > DIRTY: sys.exit(f'{1e-6/worst:.0f} Mohm between two pins is too little. Clean the board round the socket and dry it, then calibrate again.')
    if worst > DIRTY/10: print('  That is less than 1 Gohm. It changes with the humidity: clean the board, or calibrate again just before measuring.')
    cal['when'] = time.strftime('%Y-%m-%d %H:%M'); return cal

CAL_OHMS = 1e4; AGREE = .04                                               # R37, behind the CAL hole; how far two ranges may differ
def lines(b):
    """Before every part: do C, B and E get where they are sent? At one voltage for all three no part draws current."""
    for level in (1., 10.):
        b.set(level, level, level, (0, 0), 30); drive, pin, e = [b.raw((p, p))[0] for p in (4, 5, 7)]; found = {'E': e.mean(), 'C driver': drive[1], 'B driver': drive[0], 'C pin': pin[1], 'B pin': pin[0]}; wrong = [k for k, v in found.items() if abs(v-level) > .06+.01*level]
        if not wrong: continue
        b.off()
        if len(wrong) == 5 and max(found.values()) < level: sys.exit(f'C, B and E reach {found["E"]:.1f} V instead of {level:g} V. The 12 V supply is right, so is JP1 closed?')
        sys.exit(f'Not where they should be at {level:g} V: '+', '.join(f'{k} {found[k]:.2f} V' for k in wrong)+'. Take the part out and run check.')

def ranges(b, kind, max_v=None):
    """Before every part: do neighbouring ranges of C and of B read the same current? The part is the yardstick, at a volt and a milliampere at most, so a relay that has stopped working is found with the part in place. Then: is the wire from CAL still in?"""
    def at(k, own, other, r, hold=0):                                      # line k (0 C, 1 B) through its range r, the other line through its range hold: amperes and volts of k
        f, q = [0., 0.], [hold, hold]; f[k], f[1-k], q[k] = own, other, r; b.set(5+f[0], 5+f[1], 5, q, 10); m = b.read(); return m[k], m[2+k]
    def compare(k, r, most):
        """The natural logarithm of what range r+1 reads over what range r reads at the same voltage, and how far off it may be for the voltmeter's sake; None if the part does not conduct."""
        S = b.cal['ohms'][1-k][r+1]; best = None
        for own, other in [(s*most, s*h) for h in ((0, 1) if k == 0 else (0,)) for s in (1, -1)]:
            (i1, v1), (i2, v2) = at(k, own/2, other, r), at(k, own, other, r)
            if min(i1*own, i2*own, (v2-v1)*own) <= 0 or abs(i2) < 2e-8 or abs(i1) > abs(i2): continue
            g = np.log(i2/i1)/abs(v2-v1); doubt = 1.5e-4*g+5e-5/abs(i2)/S
            if best is None or doubt < best[0]: best = doubt, own, other, i2, v2, g
        if best is None or best[0] > .5: return None
        doubt, own, other, i2, v2, g = best; s = np.sign(own); drive = lambda x: float(np.clip(x, -most, most))
        first = drive(v2+i2*S); i3, v3 = at(k, first, other, r+1)
        i4, v4 = at(k, drive(first+v2-v3+(i3*np.exp(np.clip(g*s*(v2-v3), -9, 3))-i3)*S), other, r+1)   # again, corrected by what the first try missed, for a step of the DAC is 2.5 mV
        if abs(v4-v3) > .0015 and i3*s > 0 and i4*s > 0: g = float(np.clip(np.log(i4/i3)/(s*(v4-v3)), g/3, 3*g))   # how steep the part is right here
        return float(np.log(max(i4*s, 1e-12)/(i2*s))-np.clip(g*s*(v4-v2), -3, 3)), float(doubt)
    out = {}
    for k, pin in enumerate('CB'):
        for most in ((1., min(3., max_v or 3.)) if kind == 'diode' and k == 0 else (1.,)):   # an LED needs more than a volt
            pair = [compare(k, r, most) for r in (0, 1)]
            if any(pair): break
        out[pin] = [p and p[0] for p in pair]; low, high = [0 if p is None or abs(p[0]) < AGREE+p[1] else p[0] for p in pair]
        if not low and not high: continue
        b.off(); mid, short = f'K{2*k+1}', f'K{2*k+2}'; far = max(abs(low), abs(high))
        if far < .7: sys.exit(f'Two ranges of {pin} differ by {100*(np.exp(far)-1):.0f} %: the contact of {mid if high <= 0 else short} or a resistor beside it is not as it was. Calibrate again; if it comes back, change the relay.')
        sys.exit(f'Two ranges of {pin} read currents that differ {np.exp(min(far, 7)):.0f} times: '+(f'{mid} does not close' if high < 0 else f'{short} is stuck closed' if low > 0 and high > 0 else f'{mid} is stuck closed' if low else f'{short} does not close' if pair[0] else f'{short} does not close, or is stuck closed')+'. The part was not measured. Check the relay, its transistor and its coil, then calibrate again.')
    for k, pin in enumerate('CB'):
        for other in ((-1, 1) if k == 0 else (0,)):                        # with B held off to one side or the other a transistor leaves only what is beside it
            for s in (1, -1):
                p = [at(k, s*x, other, 1 if k == 0 else 2, 2*abs(other)) for x in (1., .6)]; slope = lambda a, c: (a[0]-c[0])/(a[1]-c[1])*CAL_OHMS if abs(a[1]-c[1]) > .01 else 0
                if abs(slope(*p)-1) > .04: continue
                p.append(at(k, s*.3, other, 1 if k == 0 else 2, 2*abs(other)))
                if abs(slope(*p[1:])-1) < .12: wire(b, pin)
    b.off(); unseen = [f'K{2*k+1+r}' for k, pin in enumerate('CB') for r in (0, 1) if out[pin][r] is None and (k == 0 or kind != 'diode')]
    print('Before the part: 12 V is there and the ranges agree.'+(f' Not checked, for this part conducts too little there: {", ".join(unseen)}.' if unseen else ''))
    return out

def wire(b, pin): b.off(); sys.exit(f'Between {pin} and E there is something like a 10 k resistor beside the part. Is the wire from CAL still in? Take it out.')

NAMES = {'npn': 'an NPN', 'pnp': 'a PNP', 'njf': 'an N channel JFET', 'pjf': 'a P channel JFET', 'diode': 'a diode'}
def identify(b, kind, germanium=None, max_v=None):
    """What is in the socket, before anything more than a volt and a milliampere: the type, germanium or silicon, and which leg is where. It stops where that is not what was asked for.
    C and B are driven one at a time a volt to each side of E through 11 and 124 kilohms, and what is left on the pin tells which way it conducts."""
    bipolar = kind in ('npn', 'pnp'); most, near = 1., b.near; limits = b.power_limit, b.current_limit
    def stop(s): b.off(); sys.exit(f'{s} The sweep was not started: the part has had {most:g} V at most.')
    def put(c, bb, hold=1, rc=1): b.set(5+c, 5+bb, 5, (rc, hold), 20); return b.read(2)
    def ways(up, down):                                                    # 0: it does not conduct, 1 or -1: one way, 2: both ways
        up, down = abs(up), abs(down); low, high = min(up, down), max(up, down)
        return 0 if low > .85*most else (1 if up < down else -1) if high > .85*most or low < .4*high and high > .004 else 2
    pair = [put(0, 1), put(0, -1)]; base = ways(pair[0][3], pair[1][3])
    if base == 0 and bipolar: most = 1.8; pair = [put(0, most), put(0, -most)]; base = ways(pair[0][3], pair[1][3])   # a Darlington has two junctions in a row
    held = 0 if base in (0, 2) else -base                                  # B is held where its junctions are off, and only another way through the part is left
    rc = 2 if held and most <= 1. else 1                                   # 1.5k tolerates up to 100 uA of germanium I_CBO without flagging a swapped leg, still <= 0.67 mA into a short
    ends = [put(s*most, held*most, 2 if held else 1, rc) for s in (1, -1)]; c = ways(ends[0][2], ends[1][2]); found = kind
    if kind == 'diode' and not base and c == 0:                            # an LED needs more than 1 V; 3 V through 11.4k stays below 0.3 mA
        most = min(3., max_v or 3.); ends = [put(s*most, 0, 1, 1) for s in (1, -1)]
        up, down = [abs(x[0]) for x in ends]; c = 0 if max(up, down) < 1e-6 else 2 if min(up, down) > .4*max(up, down) else 1 if up > down else -1    # by the current: a blue one leaves most of the 3 V on the pin
    if kind == 'diode':
        if base: stop('Something is connected to B. A diode has its anode in C and its cathode in E.')
        if c == 2: stop('It conducts both ways alike: shorted, or not a diode.')
        if c == -1: stop('The diode is the wrong way round: its anode goes in C and its cathode in E.')
        volts, amps = (ends[0][2], ends[0][0]) if c else (None, 0.)
        if volts is None and max_v is not None: stop(f'Nothing conducts at {most:g} V, so it could be the wrong way round, and the forward sweep would then put more than --max-v across it.'+(' Allow 3 V if the part stands it: an LED needs that to be recognised.' if most < 3 else ''))
    else:
        if base == 0: stop('Nothing conducts between B and E. '+('The base looks to be in C.' if c in (1, -1) else 'Is the part in the socket, with all its legs?'))
        if base == 2: stop('B and E conduct both ways. '+('It looks like a JFET with its gate in C or E.' if c in (1, -1) and min(abs(x[2]) for x in ends) > .38 else 'The part is shorted, its legs are in other holes, or it leaks too much to be measured.'))
        on = pair[0 if base == 1 else 1]; volts, amps = abs(on[3]), abs(on[1]); idle = max(abs(put(s, 0)[2]) for s in (1, -1))
        if volts > .38 and idle < 3e-4: stop('C and E are shorted.')
        if volts > .38 and idle < .3: found = 'njf' if base == 1 else 'pjf'  # with the gate at the source a channel conducts, and no silicon transistor does
        elif c: stop(('C and E conduct both ways: shorted' if c == 2 else f'The base looks to be in {"C" if c == -base else "E"}, not in B')+(', or the part leaks too much to be measured.' if volts < .38 else '.'))
        else: found = 'npn' if base == 1 else 'pnp'
    # A few microamperes take a germanium junction .05 to .22 V and a silicon one .45 to .65; a diode gets ten times that.
    bottom = .3 if kind == 'diode' else .25; low = None if volts is not None and found[1:] != 'jf' and bottom <= volts <= .42 else volts is not None and volts < bottom
    what = f'nothing conducts at {most:g} V' if volts is None else f'{"between germanium and silicon" if low is None else "silicon" if not low else "germanium" if bipolar else "germanium or a Schottky"}, {volts:.2f} V at {parts.text(amps)}A'
    if found != kind: stop(f'This is {NAMES[found]}, not {NAMES[kind]} ({what}), or its legs are in other holes.')
    if germanium is None:                                                  # a Schottky diode is measured and fitted as germanium: its current grows with the temperature almost the same
        if low is None: stop(f'Not sure: {what}. Say which with --ge or --si.')
        germanium = low
    elif volts is not None and low is not None and germanium != low: stop(f'This is not {"germanium" if germanium else "silicon"}: {what}. Leave --{"ge" if germanium else "si"} out.')
    gains = None
    if bipolar:                                                            # the same base current with a volt on the collector, and with the collector as the emitter
        b.power_limit, b.current_limit = .001, .001; gains = []
        for v in (1., -1.):
            b.near = [v, .1]; p, q = [b.bias(5., ('v', v), ('i', i), base) for i in (0., 2e-6)]
            if p is None or q is None: stop('It takes more than a milliampere at 1 V with 2 uA into the base: it leaks too much.')
            more = q[1]-p[1]; gains.append(max((q[0]-p[0])/more if v > 0 else (p[0]-q[0])/more-1, 0.) if more > 5e-7 else 0.)
        b.power_limit, b.current_limit = limits; f, r = gains; text = f'gain {f:.0f}, and {r:.0f} with collector and emitter exchanged'; what += '; '+text
        if max(f, r) < 2: stop(f'It does not amplify: {text}.')
        if r > 1.5*f: stop(f'Collector and emitter are in each other\'s holes: {text}.')
        if r > f/1.5: what += ' - not sure which end is the collector. Measured as it is; turn it round to compare'
    elif kind == 'diode': what += '' if volts is not None else ' - not sure what it is. An LED does that, and so does a loose leg'
    else: what += '; drain and source look alike to this test'
    b.near = near; b.off(); print(f'Found {NAMES[found]}: {what}.'); return {'germanium': bool(germanium), 'volts': volts, 'amps': float(amps), 'gains': gains}

def measure(b, kind, say=lambda s: None, germanium=None, max_v=None):
    """Takes a part through its range. Points are as for an NPN or an N channel. germanium: None to find out. max_v: the most a diode may get in reverse, also while it is identified."""
    b.power_limit, b.current_limit = .001, .001; b.near = [.1, .1]; sign = -1 if kind in ('pnp', 'pjf') else 1; low, high = 1., 9.2; e = low if sign > 0 else high; points = []; plugged(b)
    def temperature():
        b.set(e, e, e, (0, 0), 100)
        t = b.temperature()
        b.off()
        if t is None: sys.exit('No temperature: is the thermistor plugged in?')
        return t
    warm = [temperature()]; lines(b)
    if kind == 'diode':                                                   # only the megohms, before any contact closes
        b.set(e-.25, e, e, (0, 0)); short = abs(b.read()[2]) < .0005; b.off()
        if short: sys.exit('Diode looks shorted. Check C and E.')
    agree = ranges(b, kind, max_v); found = identify(b, kind, germanium, max_v); germanium = found['germanium']; b.power_limit, b.current_limit = (.007, .0045) if germanium else (WATTS, MOST)
    leakage = []
    def repeat_leakage():
        if not germanium or kind not in ('diode', 'npn', 'pnp'): return
        # Keep these independent of the fit and restore the last current-source estimate.
        saved = b.near; b.near = [1., .05]                                 # an open base creeps to its voltage on the leakage alone: it starts close to it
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
        top_r = max_v if max_v is not None else (5. if found['volts'] is None or found['volts'] > 1.2 else 8.)
        rev = [v for v in (.03, .1, .3, 1, 2, 4, 6, 8) if v <= top_r]
        if top_r > (rev[-1] if rev else 0): rev.append(top_r)
        for v in rev: go(('v', -v), None, 9.8)
    elif kind in ('npn', 'pnp'):
        repeat_leakage()
        for v in (.3, 1, 3, 7): go(('v', v), ('v', 0.)); go(('v', v), ('i', 0.)); go(('v', v), ('v', -.3))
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
        if off is None:
            p, q = [b.bias(5., ('v', v), ('v', -4.75), sign) for v in (1., 3.)]
            if p and q and all(abs(x[0]/x[2]*CAL_OHMS-1) < .04 for x in (p, q)): wire(b, 'C')
            off = 5.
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
    return {'kind': kind, 'germanium': germanium, 'found': found, 'ranges': agree, 'celsius': float(np.mean(warm)), 'temperatures': warm, 'leakage_checks': leakage, 'drift': drift,
            'points': [[float(x) for x in p] for p in points], 'when': time.strftime('%Y-%m-%d %H:%M')}

def gains(kind, m, gap, kelvin, at=(1e-5, 5e-5, 1e-4, 1e-3, 5e-3), v=1.):
    """The leakage at a volt, which is the collector current with the base open, and the gain without it at each collector current: what the base current adds to the leakage, over the base current. None where the leakage alone is more."""
    ib = np.geomspace(1e-10, 1e-3, 240); more = lambda i: parts.driven(kind, m, np.full(len(i), v), i, kelvin, gap)[0]; leak = more(np.zeros(1))[0]; net = np.maximum.accumulate(np.maximum(more(ib)-leak, 1e-15))
    return leak, [(i, None if i < 1.02*leak else (i-leak)/np.exp(np.interp(np.log(i-leak), np.log(net), np.log(ib)))) for i in at if i-leak < net[-1]]

def summary(kind, m, gap, kelvin, points=None):
    amps = lambda i: f'{parts.text(i)}A' if i > 3e-9 else 'too small for the tester'
    if kind in ('npn', 'pnp'):
        leak, g = gains(kind, m, gap, kelvin); one = np.ones(1)
        return f'leakage (collector current, base open) {amps(leak)} at 1 V, {amps(parts.driven(kind, m, 5*one, 0*one, kelvin, gap)[0][0])} at 5 V; gain at 1 V without the leakage '+', '.join(f'{"below leakage" if x is None else f"{x:.0f}"} at {parts.text(i)}A' for i, x in g)
    one = np.ones(1)
    if kind == 'diode': i = np.geomspace(1e-7, 1e-2, 6); v = np.linspace(0, 3, 6001); y = parts.currents(kind, m, v, v, kelvin, gap)[0][0]; return 'forward voltage '+', '.join(f'{np.interp(x, y, v):.3f} V at {parts.text(x)}A' for x in i)+f'; {parts.text(-parts.currents(kind, m, -5*one, one, kelvin, gap)[0][0][0])}A at -5 V'
    far = max((p[2] for p in points if abs(p[3]) < .02), default=0) if points else 5
    return f'IDSS {parts.text(parts.currents(kind, m, 5*one, 0*one, kelvin, gap)[0][0][0])}A at 5 V{"" if far > 3.9 else f" (extrapolated: measured up to {far:.1f} V)"}, cut-off {-m["VTO"]:.3f} V'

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
        o = (abs(ib) < 8e-9) & (vbe > .001) & (vce > .2); order = np.argsort(vce[o]); leak = np.interp(vce, vce[o][order], ic[o][order]) if o.any() else 0*ic
        u = (ib > 1e-8) & (abs(vce-.35) < .1) & (ic-leak > .02*leak)
        if u.any():
            a.semilogx(ic[u]*1e3, (ic-leak)[u]/ib[u], 'k.', label='measured'); g = np.geomspace(1.5e-8, max(ib[u]), 80)
            for (n, m), (c, s) in zip(lines, looks): y = parts.driven(kind, m, np.full(81, .35), np.append(0, g), kelvin, gap)[0]; a.semilogx(y[1:]*1e3, (y[1:]-y[0])/g, s, color=c, label=n)
        b.plot(vce[o], ic[o]*1e6, 'k.'); w = np.linspace(.05, max(vce), 80)
        for (n, m), (c, s) in zip(lines, looks): b.plot(w, parts.driven(kind, m, w, np.full(80, np.median(ib[o]) if o.any() else 0), kelvin, gap)[0]*1e6, s, color=c)
        a.set(xlabel='collector current, mA', ylabel='what the base current adds / base current', title='Gain at 0.35 V, without the leakage'); b.set(xlabel='collector-emitter voltage, V', ylabel='µA', title='Leakage, base open')
    else:
        u = (abs(ib) < 1e-7); below = u & (vce < 4.5); sat = u & (abs(vce-vce[below].max()) < .3) if below.any() else np.zeros_like(u)
        b.plot(vce[u], ic[u]*1e3, 'k.'); w = np.linspace(0, max(vce), 100)
        if sat.any():
            v = np.linspace(min(vbe[sat]), 0, 200); d = np.median(vce[sat]); a.plot(vbe[sat], ic[sat]*1e3, 'k.', label='measured')
            for (n, m), (c, s) in zip(lines, looks):
                a.plot(v, parts.currents(kind, m, np.full(200, d), v, kelvin, gap)[0][0]*1e3, s, color=c, label=n)
                for x in sorted(vbe[sat]): b.plot(w, parts.currents(kind, m, w, np.full(100, x), kelvin, gap)[0][0]*1e3, s, color=c, lw=.8)
            a.set(xlabel='gate-source voltage, V', ylabel='mA', title=f'At {d:.1f} V')
        b.set(xlabel='drain-source voltage, V', ylabel='mA', title='Every gate voltage')
    if a.get_legend_handles_labels()[0]: a.legend()
    [x.grid(alpha=.3) for x in (a, b)]; fig.tight_layout(); fig.savefig(file, dpi=110); plt.close(fig)

TYPICAL, VOLTS = 5., 10.                                                  # per cent of the collector current and millivolts: a line that misses its own part by more is not handed out
def leak_line(name, kind, m, told=True):
    size = f'{m["LEAK"]/1e6:.3g}Meg' if m.get('LEAK', 1e9) < 5e8 and told else None
    if size: print(f'R_{name}_leak {"anode cathode" if kind == "diode" else "collector base"} {size}      the leakage grows with the voltage; a pedal needs this resistor beside the part for that')
    return size

def report(name, d, like=None, label='', low=0, high=1, anyway=False):
    """Fits one part and prints its line, unless the line does not follow the part. Gives back the numbers, or None if there is no line."""
    kind, kelvin, gap = d['kind'], d['celsius']+273.15, .67 if d['germanium'] else 1.11
    print(f'\n{name}, {d["celsius"]:.1f} C, {len(d["points"])} points')
    if d.get('drift'): print(f'Warning: {name} drifted during measurement. Repeat at a steady temperature.')
    m, sure, told = parts.fit(kind, d['points'], kelvin, d['germanium'], like, low, high); line = parts.line(name, kind, m, like); leak = f'{m["LEAK"]/1e6:.3g}Meg' if 'LEAK' in m and told['LEAK'] and m['LEAK'] < 5e8 else None
    lines = [(f'now: {label}', parts.complete(kind, like, gap))] if like else []; lines.append(('the new line', parts.printed(kind, line, leak, gap)))   # judged by what is printed, not by what was searched
    for n, x in lines: i, v = off_by(kind, x, d['points'], kelvin, gap, low, high); print(f'{n}: off by '+' and '.join(s for s in (i is not None and f'{i:.1f} % in current', v is not None and f'{v:.1f} mV') if s))
    picture(MEASURED/f'{name}.png', kind, d['points'], kelvin, gap, lines); print(f'Picture: {MEASURED/f"{name}.png"}')
    bad = ['it misses the measured points by too much'] if not (i or 0) < TYPICAL or not (v or 0) < VOLTS else []; ends = parts.at_limit(kind, m, told)
    if ends: bad.append(f'{" and ".join(ends)} went as far as the search allows')
    if bad and not anyway: print(f'NO LINE for {name}: {", and ".join(bad)}. Look at the picture. One point off: measure again. A whole region off: fit the currents that matter with --from and --to. --anyway prints the line as it is.'); return None
    if bad: print(f'Warning: {", and ".join(bad)}.')
    print(line)
    if leak: leak_line(name, kind, m)
    warm = f'{d["celsius"]:.1f} C'
    if kind in ('njf', 'pjf'): print(f'The channel is as it was at {warm}; the line has nothing for its temperature. {summary(kind, m, gap, kelvin, d["points"])}')
    else:
        odd = parts.line(f'{name}_at_{d["celsius"]:.0f}C', kind, parts.as_measured(kind, m, kelvin, gap), like)
        print(f'At {warm}, as measured: {summary(kind, m, gap, kelvin)}\nAt 27 C, calculated with a usual temperature law for {"germanium" if d["germanium"] else "silicon"}: {summary(kind, m, gap, parts.WARM)}')
        print(f'The next line is NOT for 27 C. In the plugin, which always works at 27 C, it plays the part as it was at {warm}, with no temperature law in between:\n{odd}')
    if kind in ('npn', 'pnp') and m['BR'] > m['BF']: print('Warning: more gain backwards than forwards. Are collector and emitter in each other\'s holes?')
    kept = [k for k, t in told.items() if not t and k != 'LEAK']; print(f'The measurement says little about {", ".join(kept)}: '+('as in the present model, or nearly.' if like else 'a usual value.') if kept else 'Every value was measured.')
    fixed = [k for k in parts.FIXED if k in m]
    if fixed: print(f'{" and ".join(fixed)}: from the present model, and the rest fitted round {"them" if len(fixed) > 1 else "it"}.')
    return {k: v for k, v in m.items() if k != 'LEAK' or told.get('LEAK')}

def middle(kind, found, like=None):
    keys = [k for k in found[0] if all(k in m for m in found)]
    mid = {k: float(np.exp(np.median([np.log(m[k]) for m in found]))) for k in keys}; print(f'\nThe middle of {len(found)} parts, value by value:\n{parts.line("typical", kind, mid, like)}'); leak_line('typical', kind, mid)
    return mid

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); p.add_argument('what', choices=['check', 'calibrate', 'fit', *parts.TYPES]); p.add_argument('names', nargs='*'); p.add_argument('--port'); stuff = p.add_mutually_exclusive_group(); stuff.add_argument('--ge', action='store_true', help='germanium: only needed if the tester is not sure'); stuff.add_argument('--si', action='store_true', help='silicon: the same')
    p.add_argument('--ref', type=parts.number, default=1e4); p.add_argument('--like'); p.add_argument('--anyway', action='store_true', help='fit: print the line although it does not follow the part'); p.add_argument('--from', dest='low', type=parts.number, default=0); p.add_argument('--to', dest='high', type=parts.number, default=1); p.add_argument('--max-v', type=float, help=f'diode: the most it may get in reverse, {REVERSE[0]:g} to {REVERSE[1]:g} V (5 for an LED and 8 otherwise if left out)'); p.add_argument('--sim', nargs='?', const='1'); p.add_argument('--ref-c', type=float, help='thermometer reference in degrees C at calibration'); a = p.parse_args()
    if a.max_v is not None and a.what != 'diode': p.error('--max-v is for measuring a diode')
    if a.max_v is not None and not REVERSE[0] <= a.max_v <= REVERSE[1]: p.error(f'--max-v goes from {REVERSE[0]:g} to {REVERSE[1]:g} V')
    if a.sim: globals().update(MEASURED=EXE.parent/'tester-sim', CAL=EXE.parent/'tester-sim/calibration.json'); MEASURED.mkdir(parents=True, exist_ok=True)
    if a.what == 'fit':
        if not a.names: p.error('which part?')
        found, kinds = [], set()
        for name in a.names:
            f = MEASURED/f'{name}.json'
            if not f.exists(): sys.exit(f'{name} has not been measured. There are: {", ".join(x.stem for x in MEASURED.glob("*.json")) or "none"}')
            d = json.loads(f.read_text()); kind = d['kind']; kinds.add(kind); like = None
            if len(kinds) > 1: sys.exit(f'{name} is of another kind than the part before it. Fit them apart.')
            if a.like:
                like = next((m for n, where, m in parts.models(kind) if n.lower() == a.like.lower()), None)
                if like is None: sys.exit(f'No {parts.TYPES[kind]} model called {a.like} in the pedals. There are: {", ".join(sorted({n for n, _, _ in parts.models(kind)}))}')
            m = report(name, d, like, a.like, a.low, a.high, a.anyway)
            if m: found.append(m)
        if len(found) > 1: middle(kind, found, like)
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
            b.w.ask(f'!part {parts.TYPES[a.what]} '+' '.join(f'{k}={v!r}' for k, v in like.items())+(' EG=.67' if a.ge or not a.si and like['IS'] > 1e-7 else ''))
        b.load_calibration(json.loads(CAL.read_text()))
        if b.cal['when'][:10] != time.strftime('%Y-%m-%d'): print(f'The calibration is from {b.cal["when"]}. Leakage between the pins follows the humidity: calibrate on the day you measure leakage.')
        d = measure(b, a.what, lambda p: print(f'  {parts.text(p[0])+"A":>10} {parts.text(p[1])+"A":>10} {p[2]:7.3f} V {p[3]:7.3f} V'), germanium=True if a.ge else False if a.si else None, max_v=a.max_v)
        MEASURED.mkdir(exist_ok=True); f.write_text(json.dumps(d)); print(f'Saved: {f}\nNext: python tester.py fit {a.names[0]}')

if __name__ == '__main__': main()
