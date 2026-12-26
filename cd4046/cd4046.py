"""Measures the oscillator of a CD4046 on a breadboard and writes the .model line for it. README.md has the wiring.
  python cd4046.py list                         the inputs Windows knows
  python cd4046.py measure TI-1 [--device "mini (1+2)"]  asks for the volts, listens for the pitch; goes on where it stopped
  python cd4046.py fit TI-1 [other chips ...]   the .model line, and the middle of several chips
  python cd4046.py measure demo --sim           tries it without a chip, then: fit demo
  python cd4046.py check                        random chips and meters: how far off the fit is"""
import argparse, json, sys, time
from pathlib import Path
import numpy as np
from scipy.optimize import least_squares

MEASURED = Path(__file__).resolve().parent/'measured'
FARADS = 100e-9; NOW = (1.37, 150e-6, .31)                                # the Flock's model today: VTO, KP, SWING
PLAN = [(ohms, volts) for ohms, most in ((10000, 8), (3300, 8), (1000, 8), (100, 5)) for volts in (8, 5, 3.5, 2.5, 2, 1.6) if volts <= most and (ohms > 100 or volts >= 2)]
RATE = 48000

def amps(volts, ohms, vto, kp):
    """The current through R1, by the engine's formula: a transistor whose source is the R1 pin."""
    soft = 2*1.5*.0259; over = soft*np.logaddexp(0, (np.asarray(volts, float)-vto)/soft)
    return kp/2*(2*over/(1+np.sqrt(1+2*kp*ohms*over)))**2
def hertz(volts, ohms, supply, vto, kp, swing): return amps(volts, ohms, vto, kp)/(FARADS*swing*supply)

def pitch(x, rate):
    """Hertz of a square wave from the times it jumps up, whatever the input has done to its flat parts. None and the reason if there is no steady one."""
    x = np.atleast_2d(x.T).T; x = x[:, np.argmax(np.ptp(x, axis=0))]
    if np.ptp(x) < 2e-3: return None, 'hardly any signal'
    d = np.diff(x); top = min(d.max(), -d.min())*.4; up = d > top; hit = np.flatnonzero(up | (d < -top)); s = up[hit]
    first = hit[1:][s[1:] & ~s[:-1]]                                      # the first jump up after each jump down
    if len(first) < 4: return None, 'fewer than four periods'
    gaps = np.diff(first); mean = gaps.mean()
    if np.std(gaps) > .03*mean+1: return None, 'the pitch is not steady'
    return rate/mean, ''

def fit(points):
    """VTO, KP and SWING that fit the volts at the R1 pin and the pitch together."""
    v, r, e, f, s = (np.array([p[k] for p in points], float) for k in ('pin9', 'ohms', 'pin11', 'hertz', 'supply'))
    def off(q):
        a = amps(v, r, q[0], np.exp(q[1])); return np.r_[(a*r-e)/(.02+.01*e), np.log(a/(FARADS*np.exp(q[2])*s*f))/.03]
    q = least_squares(off, [NOW[0], np.log(NOW[1]), np.log(NOW[2])], loss='soft_l1', x_scale=[.1, .3, .1]).x
    return q[0], np.exp(q[1]), np.exp(q[2])
def line(m): return f'.model oscillator VCO C=100n VTO={m[0]:.3g} KP={m[1]*1e6:.3g}u SWING={m[2]:.3g}'

class Input:
    """A Windows input. All its channels are recorded; pitch() takes the loudest."""
    def __init__(self, name=None):
        import sounddevice as sd
        self.sd = sd; api = next(a for a in sd.query_hostapis() if a['name'] == 'Windows WASAPI'); found = [d for d in map(sd.query_devices, api['devices']) if d['max_input_channels']]
        self.all = found; hits = [d for d in found if name.lower() in d['name'].lower()] if name else [d for d in found if d['index'] == api['default_input_device']]
        self.d = hits[0] if len(hits) == 1 else None
    def listen(self, seconds):
        rate = int(self.d['default_samplerate']); x = self.sd.rec(int(seconds*rate), samplerate=rate, channels=self.d['max_input_channels'], device=self.d['index'], dtype='float32', blocking=True)
        return x[rate//5:], rate

class Chip:
    """A simulated chip, resistors, meter and interface, each with its own errors."""
    def __init__(self, seed=0):
        g = self.g = np.random.default_rng(seed)
        self.model = (g.uniform(1., 1.8), NOW[1]*np.exp(g.uniform(-.8, .8)), NOW[2]*np.exp(g.uniform(-.3, .3))); self.scale = g.uniform(.995, 1.005, 2)
        self.body = g.uniform(0, .08); self.supply = g.uniform(8.8, 9.4)  # volts of threshold more for each volt on the R1 pin
    def meter(self, x, volts=True): d = (.001 if x < 2 else .01) if volts else 10.**(np.floor(np.log10(x))-2); return float(round(x*self.scale[0 if volts else 1]/d+self.g.uniform(-1, 1))*d)
    def current(self, volts, ohms):
        a = 0.
        for _ in range(60): a += .5*(amps(volts, ohms, self.model[0]+self.body*a*ohms, self.model[1])-a)
        return a
    def hertz(self, volts, ohms): return self.current(volts, ohms)/(FARADS*self.model[2]*self.supply)
    def sound(self, f, seconds):
        n = int(seconds*RATE); over = 8; t = np.arange(n*over)/RATE/over; x = np.where((t*f+self.g.random()) % 1 < .5, 1., -1.)*.02
        x = np.convolve(x, np.hanning(2*over+1)/over, 'same')[::over]
        from scipy.signal import lfilter
        return (lfilter([1, -1], [1, -np.exp(-2*np.pi*8/RATE)], x)+.0008*np.sin(2*np.pi*50*np.arange(n)/RATE)+self.g.normal(0, 1e-4, n))[RATE//5:], RATE
    def read(self, target, ohms, real):
        v = target+self.g.uniform(-.05, .05); return self.meter(v), self.meter(self.current(v, real)*real), self.hertz(v, real)

def ask(text, low, high):
    while True:
        s = input(text+' ').strip().replace(',', '.').lower()
        try: x = float(s[:-1])*1000 if s.endswith('k') else float(s)
        except ValueError: print('  A number, please. Ctrl+C stops; what is measured is kept.'); continue
        if low <= x <= high: return x
        print(f'  That should be between {low:g} and {high:g}.')

def heard(sound):
    """Listens for 2 s, and for 10 more if the pitch is too low for that."""
    for seconds in (2, 12):
        f, why = pitch(*sound(seconds))
        if f and f > 4/seconds: return f, ''
        if why not in ('fewer than four periods', 'the pitch is not steady', ''): break
    return f, why

def measure(a):
    place = MEASURED/f'{a.names[0]}.json'; points = json.loads(place.read_text()) if place.exists() else []
    chip = Chip(a.seed) if a.sim else None; inp = None if a.sim else Input(a.device)
    if inp and not inp.d: sys.exit('Choose one input with --device and a part of its name that no other has:\n  '+('\n  '.join(d['name'] for d in inp.all) or 'Windows has none'))
    if inp: print(f"Listening on {inp.d['name']}.")
    MEASURED.mkdir(exist_ok=True)
    if points: print(f'{len(points)} of {len(PLAN)} readings are in {place.name} already.')
    now = None
    for near, target in PLAN:
        if any(p['near'] == near and p['target'] == target for p in points): continue
        if near != now:
            now = near; real = near*chip.g.uniform(.95, 1.05) if chip else 0; print(f'\nR1: about {near} ohms, between pin 11 and ground.')
            ohms = chip.meter(real, False) if chip else ask('  Its resistance, measured before it goes in:', near*.5, near*2); supply = chip.meter(chip.supply) if chip else ask('  Volts at pin 16:', 8.5, 10.5)
        while True:
            if chip: pin9, pin11, f = chip.read(target, ohms, real); f, why = heard(lambda s: chip.sound(f, s))
            else:
                pin9 = ask(f'  Turn the pot until pin 9 has about {target:g} V. It has:', max(target-.3, 1.3), target+.3); pin11 = ask('  Volts at pin 11:', 0, pin9)
                input('  Take the meter off and press Enter. '); f, why = heard(inp.listen)
            if f: break
            print(f'  No pitch: {why}.')
            if target <= 2 and (chip or input('  Press Enter to try again, or type s to leave this one out: ').strip().lower() == 's'): break
            if chip: sys.exit(1)
        print(f'  {pin9:.3g} V, {pin11/ohms*1e6:.4g} uA, '+(f'{f:.5g} Hz' if f else 'left out')); points.append(dict(near=near, target=target, ohms=ohms, supply=supply, pin9=pin9, pin11=pin11, hertz=f)); place.write_text(json.dumps(points, indent=1))
    print(f'\nDone. Next: python cd4046/cd4046.py fit {a.names[0]}')

def report(a):
    models = []
    for name in a.names:
        place = MEASURED/f'{name}.json'
        if not place.exists(): sys.exit(f'{name} has not been measured.')
        points = [p for p in json.loads(place.read_text()) if p['hertz']]
        if len(points) < 8 or len({p['near'] for p in points}) < 2: sys.exit(f'{name}: at least 8 readings with two resistors are needed, there are {len(points)}.')
        m = fit(points); models.append(m); print(f'\n{name}\n   R1 ohm   pin 9 V   measured Hz   Flock now   new line')
        worst = 0
        for p in points:
            old, new = (hertz(p['pin9'], p['ohms'], p['supply'], *q) for q in (NOW, m)); far = abs(np.log(new/p['hertz'])); worst = max(worst, far if p['hertz'] > 40 else 0)
            print(f"{p['ohms']:9.0f} {p['pin9']:9.3f} {p['hertz']:13.1f} {old:11.1f} {new:10.1f}{'   <- far off, measure it again?' if far > .15 and p['hertz'] > 40 else ''}")
        print(f'{line(m)}\nAbove 40 Hz it is off by {100*np.expm1(worst):.0f} % at worst.')
    if len(models) > 1: print(f'\nThe middle of {len(models)} chips\n{line(tuple(np.median(np.array(models), axis=0)))}')

def check(a):
    """Random chips measured with random meters; the fit against the true chip between the measured points."""
    v = np.linspace(1.7, 8.5, 60); worst = []; ear = 0
    for seed in range(a.chips):
        c = Chip(seed); points = []
        for near, target in PLAN:
            if not points or points[-1]['near'] != near: real = near*c.g.uniform(.95, 1.05); ohms = c.meter(real, False)
            pin9, pin11, f = c.read(target, ohms, real); h, why = heard(lambda s: c.sound(f, s))
            if not h and f < .5: continue
            if not h: sys.exit(f'chip {seed}, {near} ohm, {target} V, {f:.2f} Hz: {why}')
            ear = max(ear, abs(h/f-1)); points.append(dict(near=near, target=target, ohms=ohms, supply=c.meter(c.supply), pin9=pin9, pin11=pin11, hertz=h))
        m = fit(points); far = []
        for ohms in (1000, 2000, 4000, 7000, 11000):
            true = np.array([c.hertz(x, ohms) for x in v]); far.append(np.abs(hertz(v, ohms, c.supply, *m)/true-1)[true > 40].max())
        old = max(np.abs(hertz(v, o, c.supply, *NOW)/np.array([c.hertz(x, o) for x in v])-1)[np.array([c.hertz(x, o) for x in v]) > 40].max() for o in (1000, 11000))
        worst.append(max(far)); print(f'chip {seed:2d}: threshold {c.model[0]:.2f} V, gain {c.model[1]*1e6:.0f}u, swing {c.model[2]:.2f}, body {c.body:.3f}: fit {m[0]:.2f}, {m[1]*1e6:.0f}u, {m[2]:.2f}; off by {100*max(far):.1f} % at worst, the Flock now by {100*old:.0f} %')
    print(f'\n{a.chips} chips, above 40 Hz: the worst is off by {100*max(worst):.1f} %, the middle one by {100*np.median(worst):.1f} %. The pitch is heard to {100*ear:.3f} %.'); return max(worst) < .15 and ear < .002

if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); p.add_argument('what', choices=('list', 'measure', 'fit', 'check')); p.add_argument('names', nargs='*', help='a name for each chip')
    p.add_argument('--device', help='part of the input\'s name; without it, Windows\' default input'); p.add_argument('--sim', action='store_true', help='a simulated chip'); p.add_argument('--seed', type=int, default=1, help='which simulated chip'); p.add_argument('--chips', type=int, default=20); a = p.parse_args()
    if a.what in ('measure', 'fit') and not a.names: p.error('a name for the chip is missing, for example TI-1')
    if a.what == 'list':
        i = Input()
        for d in i.all: print(f"{d['name']}: {d['max_input_channels']} channels{', the default' if i.d and d['index'] == i.d['index'] else ''}")
    elif a.what == 'measure':
        try: measure(a)
        except (KeyboardInterrupt, EOFError): print('\nStopped. The same command goes on from here.')
    elif a.what == 'fit': report(a)
    else: sys.exit(0 if check(a) else 1)
