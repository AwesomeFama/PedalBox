"""Measures live what a guitar looks like to a pedal, and reads its volume and tone knobs from that. README.md shows the box it needs.
  python impedance.py                         the window, with the UMC404HD or the Quad Cortex, whichever is connected
  python impedance.py --sim                   the same with a simulated guitar, box and interface
  python impedance.py --sim --link            and tell the plugin about that guitar, as it is told about a real one
  python impedance.py --list                  the ASIO devices
--device "Quad Cortex" picks one. --rate 48000. --level -3: how loud the tones are, in dB below the most the output gives.
--input 1 --copy-input 2 --tone 3 --copy 4: the channels. --copy-input 0: without the second cable; then calibrate at every start."""
import argparse, json, math, os, sys, threading, time
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent; MEASURED = HERE/'measured'
WINDING, TREBLE = 130e-12, 22e-9                                          # as in src/engine.h: the winding's capacitance and the capacitor at the tone pot
GUITARS = {'Single coil': (2.4, 6e3, 610e-12, 125e3), 'Humbucker': (4.4, 8e3, 630e-12, 250e3), 'Hot humbucker': (8, 16e3, 650e-12, 250e3)}   # as in src/box.h: henry, ohms, farads with the cable, the two pots side by side
SHORT = .32                                                               # seconds of sound behind each live answer. The sweep looks at three times as much
POOR = 6                                                                  # from here on what step 5 found does not describe the guitar
TOPS = {'volume': .995, 'tone': .95}                                      # from these readings on a knob counts as full up, until the window is told otherwise. Into a fuzz, volume 9.9 takes up to 5 dB off the highs and has to stay apart from 10; tone 9.5 takes 0.1 dB, and the tones hardly hear it either
STRANGE = 10                                                              # from here on the guitar is not the one that was measured
STEPS = ('open', 'load', 'short', 'full', 'turn'); SECONDS = {'open': 5, 'load': 5, 'short': 5, 'full': 6, 'turn': 14, 'extra': 6}

# --- The guitar as a circuit ----------------------------------------------------------------------
def taper(x): a = (.88/.12)**2; return (a**np.clip(x, 0, 1)-1)/(a-1)      # share of the track below the wiper, the plugin's taper A
def topped(x, top):
    """A knob's place as passed on, when readings from top on count as full up. What that takes off the end is spread over the next three times as much below it, so the knob never jumps."""
    x = min(max(float(x), 0.), 1.); return 1. if x >= top else x+max(x-(4*top-3), 0)/3
def coil(f, henry, ohms, iron=0., edge=1e4):
    """iron: the share of the inductance that currents in the pickup's metal take away far above the frequency edge. The plugin knows none of that, but the tones up there meet it."""
    s = 2j*np.pi*f; return 1/(ohms+s*henry*(1-iron*s/(s+2*np.pi*edge)))+s*WINDING
def over(f, track, bleed):
    """Ohms from the pickup to the volume pot's wiper: that part of its track, with the treble bleed across it. bleed: farads, ohms in series with them, ohms across both; None without one."""
    return track if bleed is None else track/(1+track*(1/(bleed[1]+1/(2j*np.pi*f*bleed[0]))+1/bleed[2]))
def guitar(f, pickup, cable, pot, volume=1., tone=1., tone_pot=None, treble=TREBLE, bleed=None):
    """Admittance at the end of the cable, in siemens. pickup: the coil's own admittance at f."""
    s = 2j*np.pi*f; a = taper(volume); top = pickup+1/((tone_pot or pot)*taper(tone)+1/(s*treble))
    return s*cable+1/np.maximum(a*pot, 20)+1/(over(f, (1-a)*pot, bleed)+1/top)

def fit(f, y, sigma):
    """The pickup, its cable and pots that come closest to a guitar measured full up, and how far off they are. The first four are what the plugin takes. cable, ohm, coil: the same with the metal, for following the knobs."""
    from scipy.optimize import least_squares
    z = 1/y; weight = 1/np.hypot(.005, sigma/abs(y)); model = lambda h, r, c, pots, *metal: 1/guitar(f, coil(f, h, r, *metal), c-WINDING, 2*pots)
    def off(p): d = (model(*np.exp(p))-z)/abs(z)*weight; return np.r_[d.real, d.imag]
    low, high = np.log([.05, 100, WINDING*1.05, 5e3, 1e-3, 500]), np.log([60, 2e5, 2e-8, 5e6, .9, 1e5]); solve = lambda g, n: least_squares(off, np.log(g), bounds=(low[:n], high[:n]), loss='soft_l1')
    best = np.exp(min((solve(g, 4) for g in GUITARS.values()), key=lambda q: q.cost).x); rich = np.exp(min((solve([*best, i, e], 6) for i in (.05, .3) for e in (3e3, 12e3)), key=lambda q: q.cost).x)
    miss = lambda p: float(np.sqrt(np.mean(abs(model(*p)/z-1)**2))); return dict(zip(('henry', 'ohms', 'farads', 'pots'), map(float, best)), off=miss(best), rich=[float(q) for q in rich], rich_off=miss(rich))

def nearest(g):
    """The plugin's pickup whose impedance is closest over the guitar's range."""
    f = np.geomspace(80, 8000, 60); curve = lambda h, r, c, p: np.log(abs(guitar(f, coil(f, h, r), c-WINDING, 2*p))); mine = curve(*(g[k] for k in ('henry', 'ohms', 'farads', 'pots')))
    return min(GUITARS, key=lambda k: np.mean((curve(*GUITARS[k])-mine)**2))

# --- The tones ------------------------------------------------------------------------------------
class Tones:
    """Tones that fit a whole number of times in one stretch of sound, so that none leaks into another. window: four terms of Blackman-Harris, silent four steps from its middle and beyond."""
    def __init__(self, rate, sweep):
        short = round(SHORT*rate); self.n = n = short*(3 if sweep else 1); high = (17e3, 19.5e3, 21.5e3) if rate < 88000 else (21e3, 27e3, 33e3)   # a guitar has next to nothing up there, even while it plays
        live = np.array([7, 11]+[round(q*SHORT) for q in high]); step = rate/n; self.rate = rate
        far = lambda k: k*step > 2000 or min(abs(k*step-m*q) for m in (50, 60) for q in (round(k*step/m), round(k*step/m)+1)) >= 4.2*step   # from mains hum and its harmonics
        if sweep:
            bins = [int(k)*3 for k in live]
            for f in np.geomspace(24, high[-1], 64):
                for k in sorted(range(int(f/step)-12, int(f/step)+13), key=lambda k: abs(k*step-f)):
                    if k > 6 and far(k) and min(abs(k-b) for b in bins) >= 9: bins.append(k); break
            self.bins = np.sort(bins); self.live = np.searchsorted(self.bins, live*3); size = 1+2.5/(1+(self.bins*step/150)**2)   # boost low frequencies where the guitar's impedance is lowest and 1/f noise and hum sit
        else: self.bins = live; self.live = np.arange(len(live)); size = np.array([.4, .4, .2/3, .2/3, .2/3])   # the low ones need more: they have the hand's thumps to compete with
        self.f = self.bins*step; self.sweep = sweep
        if sweep: self.probe = [next(q for d in range(4, 60) for q in (k-d, k+d) if q > 2 and far(q) and min(abs(self.bins-q)) >= 4) for k in self.bins]
        else: self.high_probes = np.array([[k+d for d in (-16, -12, -8, 8, 12, 16)] for k in self.bins[2:]])   # six symmetric bins beside each high tone
        draw, best = np.random.default_rng(1), None
        for _ in range(60):
            s = np.zeros(n//2+1, complex); s[self.bins] = size*np.exp(2j*np.pi*draw.random(len(size))); w = np.fft.irfft(s, n); top = abs(w).max()/np.sqrt(np.mean(w*w))
            if best is None or top < best[0]: best = top, w/abs(w).max()
        self.wave = best[1].astype(np.float32); p = 2*np.pi*np.arange(n)/n; self.window = .35875-.48829*np.cos(p)+.14128*np.cos(2*p)-.01168*np.cos(3*p)
    def ratio(self, x, turning=False):
        """Guitar line over the copy of the tones, at every tone, and how uncertain it is by what is heard beside the tones."""
        s = np.fft.rfft((x-x.mean(0))*self.window[:, None], axis=0); copy = s[self.bins, 1]; copy = np.where(abs(copy) > 0, copy, 1e-30); r = s[self.bins, 0]/copy
        if self.sweep: return r, abs(s[self.probe, 0]/copy)
        s_low = abs(s[24 if turning else 3, 0])/abs(copy[:2]); s_high = np.sqrt(np.mean(abs(s[self.high_probes, 0])**2, axis=1))/abs(copy[2:])   # live: bin 3 (9.4 Hz), below guitar notes and mains hum; step 5 (muted, turning): bin 24 (75 Hz), free of turn sidebands
        return r, np.r_[s_low, s_high]
    def quick(self, x):
        """The same for the high tones alone, in seven pieces of a quarter of the time, the newest last: they are far enough apart for that, and so tell what happened while a knob was turned. Also how much each piece counts in the whole."""
        q = self.n//4; f = self.f[self.f > 1e4]; at = np.arange(7)*(self.n-q)//6; w = self.window[::4][:q]; t = np.arange(q)/self.rate
        if not hasattr(self, 'turns'): self.turns = w*np.exp(-2j*np.pi*np.r_[f, f-150, f-100, f+100, f+150][:, None]*t)
        s = np.array([self.turns@x[i:i+q] for i in at]).reshape(7, 5, len(f), 2); copy = s[:, 0, :, 1]; copy = np.where(abs(copy) > 0, copy, 1e-30); part = self.window[at+q//2]
        return s[:, 0, :, 0]/copy, np.sqrt((abs(s[:, 1:, :, 0])**2).mean((0, 1)))/abs(copy).mean(0), part/part.sum()

# --- Measuring ------------------------------------------------------------------------------------
class Trouble(Exception): pass

class Meter:
    """The line reads r = x + a/(y0 + y): y is the guitar, y0 the box and the input, x what leaks past the resistor. Nothing plugged in, a short and a known resistor give the three unknowns at every tone."""
    def __init__(self, audio, level=-3., resistor=1e4):
        self.audio, self.level, self.resistor = audio, level, resistor; self.sweep, self.live = Tones(audio.rate, True), Tones(audio.rate, False); self.raw, self.pickups, self.active, self.guitar, self.pot, self.bleed, self.inner = {}, [], 0, None, None, None, 0.; self.guitars, self.guitar_name, self.guitar_when, self._last_guitar = {}, None, None, None; self.now = None; self.load()
    # what is kept on disk
    def place(self): return MEASURED/f'{self.audio.key}.json'
    def guitar_place(self): return MEASURED/f'{self.audio.key}-guitar.json'
    def guitars_place(self): return MEASURED/f'{self.audio.key}-guitars.json'
    def about(self): return dict(rate=self.audio.rate, level=self.level, tones=[int(b) for b in self.sweep.bins])
    def guitar_key(self): return dict(rate=self.audio.rate, tones=[int(b) for b in self.sweep.bins], resistor=self.resistor)
    def save(self):
        if self.audio.steady: MEASURED.mkdir(exist_ok=True); self.place().write_text(json.dumps(dict(about=self.about(), resistor=self.resistor, when=time.strftime('%Y-%m-%d %H:%M'), raw={k: [v.real.tolist(), v.imag.tolist()] for k, v in self.raw.items()}), indent=1))
    def _pack_guitar(self):
        items = [dict(name=p['name'], guitar=p['guitar'], full=[p['full'].real.tolist(), p['full'].imag.tolist()], inner=float(p['inner'])) for p in self.pickups]
        return dict(when=self.guitar_when, pot=self.pot, bleed=list(self.bleed) if self.bleed else None, active=self.active, pickups=items)
    def _apply_guitar(self, d, name=None):
        self.pickups = [dict(name=p['name'], guitar=p['guitar'], full=np.array(p['full'][0])+1j*np.array(p['full'][1]), inner=float(p['inner'])) for p in d['pickups']]
        self.active = min(int(d.get('active', 0)), len(self.pickups)-1); self.pot = d.get('pot'); self.bleed = tuple(d['bleed']) if d.get('bleed') else None; self.guitar_when = d.get('when'); self.guitar_name = name
        self._sync(); self.know(self.pot or 2*self.guitar['rich'][3], focus=self.active)
    def _write_guitars(self):
        if not self.audio.steady: return
        MEASURED.mkdir(exist_ok=True)
        self.guitars_place().write_text(json.dumps(dict(about=self.guitar_key(), current=self.guitar_name, last=self._last_guitar, guitars=self.guitars), indent=1))
    def save_guitar(self, name=None):
        """Keeps the current guitar (steps 4, 5 and any extra pickups) on disk, under a name if given."""
        if not self.pickups: return None
        self.guitar_when = time.strftime('%Y-%m-%d %H:%M')
        if name is not None:
            name = name.strip()
            if not name: raise Trouble('Type a name for this guitar.')
            self.guitar_name = name; self.guitars[name] = self._pack_guitar(); self._last_guitar = None
        elif self.guitar_name and self.guitar_name in self.guitars:
            self.guitars[self.guitar_name] = self._pack_guitar()
        else:
            self.guitar_name = None; self._last_guitar = self._pack_guitar()
        self._write_guitars(); return self.guitar_name
    def select_guitar(self, name):
        """Switch to a saved guitar by name."""
        if not self.calibrated() or name not in self.guitars: return False
        self._apply_guitar(self.guitars[name], name); self._write_guitars(); return True
    def delete_guitar(self, name=None):
        """Delete a saved guitar by name; switches to another saved guitar if one remains."""
        name = self.guitar_name if name is None else name
        if name not in self.guitars: return False
        del self.guitars[name]
        if self.guitar_name == name:
            if self.guitars: self._apply_guitar(self.guitars[next(iter(self.guitars))], next(iter(self.guitars)))
            else: self.clear_guitar(); self._last_guitar = None
        self._write_guitars(); return True
    def clear_guitar(self):
        self.pickups, self.active, self.guitar, self.pot, self.bleed, self.inner, self.guitar_name, self.guitar_when = [], 0, None, None, None, 0., None, None
    def load(self):
        try: d = json.loads(self.place().read_text())
        except (OSError, ValueError): return
        if self.audio.steady and d['about'] == self.about():
            self.resistor = d['resistor']; self.raw = {k: np.array(a)+1j*np.array(b) for k, (a, b) in d['raw'].items()}; self.when = d['when']
            if self.calibrated(): self.load_guitars()
    def load_guitars(self, activate=True):
        self.guitars, self._last_guitar = {}, None
        if not self.audio.steady: return
        try: d = json.loads(self.guitars_place().read_text())
        except (OSError, ValueError): d = None
        if d and d.get('about') == self.guitar_key():
            self.guitars = {k: v for k, v in (d.get('guitars') or {}).items() if v.get('pickups')}
            last = d.get('last'); self._last_guitar = last if isinstance(last, dict) and last.get('pickups') else None
            cur = d.get('current')
            if activate:
                if cur in self.guitars: self._apply_guitar(self.guitars[cur], cur)
                elif self._last_guitar: self._apply_guitar(self._last_guitar, None)
            return
        try: old = json.loads(self.guitar_place().read_text())            # migrate single-guitar file from earlier version
        except (OSError, ValueError): return
        a = old.get('about') or {}
        if a.get('rate') != self.audio.rate or a.get('tones') != [int(b) for b in self.sweep.bins] or old.get('resistor') != self.resistor or not old.get('pickups'): return
        self._last_guitar = dict(when=old.get('when'), pot=old.get('pot'), bleed=old.get('bleed'), active=old.get('active', 0), pickups=old['pickups'])
        if activate: self._apply_guitar(self._last_guitar, None)
    def _sync(self):
        if not self.pickups: self.guitar = None; return
        p = self.pickups[self.active]; self.guitar, self.full, self.inner = p['guitar'], p['full'], p['inner']
        if 'map' in p: self.own, self.map, self.ohms = p['own'], p['map'], p['ohms']
    def tops(self, new=None):
        """From where on each knob counts as full up; new ones are kept on disk."""
        place = MEASURED/f'{self.audio.key}-tops.json'
        if new is not None:
            if self.audio.steady: MEASURED.mkdir(exist_ok=True); place.write_text(json.dumps(new))
            return new
        try: d = json.loads(place.read_text()); return {k: min(max(float(d[k]), .9), 1.) for k in TOPS}
        except (OSError, ValueError, KeyError, TypeError): return dict(TOPS)
    def calibrated(self): return all(k in self.raw for k in ('open', 'load', 'short'))
    # sound in and out
    def start(self, tones):
        self.tones = tones; self.audio.play(tones.wave*10**(self.level/20)); self.wait = int(self.audio.rate*(.5+self.audio.latency)); self.kept = np.zeros((0, 2)); self.new = 0; self.all = []
    def feed(self):
        x, lost = self.audio.take()
        if lost: self.kept = self.kept[:0]; self.new = 0                  # a gap: what was heard before it does not fit what comes after
        cut = min(self.wait, len(x)); self.wait -= cut; fresh = x[cut:]; self.new += len(fresh); self.kept = np.concatenate([self.kept, fresh])
    def check(self, x, playing=False):
        top, copy = abs(x[:, 0]).max(), np.sqrt(np.mean(x[:, 1]**2)); self.loud = top > .985
        if self.loud and not playing: raise Trouble('The guitar input is too loud. Turn its gain down, then calibrate again.')
        if abs(x[:, 1]).max() > .985: raise Trouble('The input with the copy of the tones is too loud. Turn its gain down, then calibrate again.')
        if copy < 1e-4: raise Trouble('No tones on the input for the copy. Check the cable from the copy output to it.')
    # the steps
    def sweep_now(self, x):
        n = self.sweep.n
        if len(x) < 2*n: raise Trouble('The sound from the interface has gaps. Close other audio programs and try again.')
        self.check(x); r = np.array([self.sweep.ratio(x[i:i+n])[0] for i in range(0, len(x)-n+1, n//2)]); med = np.median(r.real, 0)+1j*np.median(r.imag, 0)
        return med, 1.505*np.median(abs(r-med), axis=0)/np.sqrt(len(r)/2)
    def admittance(self, r, sigma, at=slice(None)):
        o, l, s = (self.raw[k][at] for k in ('open', 'load', 'short')); u, uo, ul = 1/(r-s), 1/(o-s), 1/(l-s); a = 1/self.resistor/(ul-uo); return a*(u-uo), abs(a)*abs(u)**2*sigma
    def input(self):
        """What the box and the interface load the guitar with: ohms and farads."""
        o, l, s = (self.raw[k] for k in ('open', 'load', 'short')); y0 = 1/self.resistor*(l-s)/(o-l); f = self.sweep.f; return 1/float(np.median(y0.real[f < 400])), float(np.median((y0.imag/(2*np.pi*f))[(f > 2000) & (f < 12000)]))
    def finish(self, step, x):
        """Works out one step from its sound. Returns what to tell."""
        if step == 'turn': return self.turned(x)
        r, sigma = self.sweep_now(x); mid = (self.sweep.f > 200) & (self.sweep.f < 2000); size = lambda q: float(np.median(abs(q[mid])))
        if step == 'open':
            if size(r) < 1e-4: raise Trouble('The tones do not reach the guitar input. Check the resistor and the tone cable.')
            if float(np.median(sigma[mid]/abs(r[mid]))) > .05: raise Trouble('Too much noise on the input. Check the cables and try again.')
            self.raw = {'open': r}; self.clear_guitar(); return 'Tones arrive.'
        if 'open' not in self.raw: raise Trouble('Start with nothing plugged in.')
        if step == 'load':
            part = size(r)/size(self.raw['open'])
            if part > .6: raise Trouble('No resistor found between tip and sleeve of the guitar jack.')
            if part < 1e-4: raise Trouble('That looks like a short, not a resistor.')
            if float(np.median(sigma[mid]/abs(r[mid]))) > .05: raise Trouble('The resistor reading is unsteady. Hold it still and try again.')
            self.raw['load'] = r; self.raw.pop('short', None); self.clear_guitar(); return f'Found: about {self.resistor/1e3:g} k.'
        if 'load' not in self.raw: raise Trouble('Measure the known resistor first.')
        if step == 'short':
            ohms = self.resistor*size(r)/size(self.raw['load'])
            if ohms > max(300, self.resistor/20): raise Trouble(f'Still about {ohms:,.0f} ohms there. Turn the volume to zero, all the way.')
            if self.resistor*float(np.median(sigma[mid]))/size(self.raw['load']) > max(100, self.resistor/50): raise Trouble('Too much noise at zero. Check the cables and try again.')
            self.raw['short'] = r; self.save(); self.clear_guitar(); self.load_guitars(activate=False); ohms, farads = self.input()
            return f'Input and box: {ohms/1e6:.2f} M, {farads*1e12:.0f} pF.'
        if not self.calibrated(): raise Trouble('Calibrate first: steps 1 to 3.')
        y, sy = self.admittance(r, sigma); keep = sy < .1*abs(y)
        if keep.sum() < 20: raise Trouble('Too much noise. Mute the strings, and turn away from the computer.')
        if size(y) > 1/500: raise Trouble('The guitar is as good as shorted. Is its volume at 10?')
        g = fit(self.sweep.f[keep], y[keep], sy[keep])
        if size(y) < 3e-7: raise Trouble('Nothing plugged in, it seems.')
        if step == 'extra':
            if not self.pickups: raise Trouble('Measure the first pickup in step 4 first.')
            cable = self.track[1]; inner = max(g['rich'][2]-WINDING-cable, -WINDING)
            self.pickups.append(dict(name=f'Pickup {len(self.pickups)+1}', guitar=g, full=y, inner=inner)); self.active = len(self.pickups)-1
            self._sync(); self.know(self.pot or self.track[0], focus=self.active); self.save_guitar()
            return f"{g['henry']:.1f} H, {g['ohms']/1e3:.1f} k, {g['farads']*1e12:.0f} pF, off by {100*g['off']:.1f} %."
        self.guitar_name = None; self.pickups = [dict(name='Pickup 1', guitar=g, full=y, inner=0.)]; self.active = 0; self.pot = self.bleed = None; self._sync(); self.know(2*g['rich'][3]); self.save_guitar()
        return f"{g['henry']:.1f} H, {g['ohms']/1e3:.1f} k, {g['farads']*1e12:.0f} pF, off by {100*g['off']:.1f} %."
    def select_pickup(self, index):
        """Manually choose one of the measured pickup positions."""
        if not (0 <= index < len(self.pickups)): return
        self.active = index; self._sync(); self.know(self.pot or self.track[0], focus=index); self.save_guitar()
    def rename_pickup(self, index, name):
        """Rename one of the measured pickup positions."""
        name = name.strip()
        if not name or not (0 <= index < len(self.pickups)): return
        self.pickups[index]['name'] = name; self.save_guitar()
    def remove_pickup(self, index):
        """Drop a measured pickup position, keeping at least one."""
        if len(self.pickups) <= 1 or not (0 <= index < len(self.pickups)): return
        self.pickups.pop(index); self.active = min(self.active, len(self.pickups)-1); self._sync(); self.know(self.pot or self.track[0], focus=self.active); self.save_guitar()
    def turned(self, x):
        """At its worst place a volume pot adds a quarter of its value: that tells the pot, which full up hides behind the pickup's own losses."""
        if self.guitar is None: raise Trouble('Measure the guitar full up first.')
        n = self.live.n; z, seen = [], []
        for i in range(0, len(x)-n+1, n//8):
            y, s = self.admittance(*self.live.ratio(x[i:i+n], True), self.sweep.live)
            z += [1/abs(y[k]) for k in (0, 1) if s[k] < .04*abs(y[k])]; seen.append((y, s))
        r = self.guitar['rich'][1]; top = np.percentile(z, 99) if len(z) > 20 else 0
        if top < 3*r or top < 2e4: raise Trouble('The volume did not turn. Turn it slowly from 10 to 0 and back.')
        self.pot, self.bleed, self.inner = self.bled(4*top-r, np.array(seen)); self.pickups[self.active]['inner'] = self.inner
        cable = self.guitar['rich'][2]-WINDING-self.inner
        for i, p in enumerate(self.pickups):
            if i != self.active: p['inner'] = max(p['guitar']['rich'][2]-WINDING-cable, -WINDING)
        self.know(self.pot, focus=self.active); self.save_guitar(); self.keep_turn(np.array(seen), 4*top-r); b = self.bleed
        return f'Volume pot: about {self.pot/1e3:.0f} k.'+(f' Treble bleed: about {b[0]*1e12:.0f} pF.' if b else '')+(f' Inside the guitar: about {(WINDING+self.inner)*1e12:.0f} pF.' if self.inner else '')+(f' These do not fit this guitar well (off by {self.bled_miss[1]:.0f}): the knobs will be read badly. Try steps 4 and 5 again.' if self.bled_miss[1] > POOR else '')
    def keep_turn(self, seen, pot):
        """Steps 4 and 5 on disk, to look into a guitar whose knobs are read badly."""
        if isinstance(self.audio, Simulated): return
        pair = lambda v: [np.real(v).tolist(), np.imag(v).tolist()]; MEASURED.mkdir(exist_ok=True)
        (MEASURED/f'{self.audio.key}-turn.json').write_text(json.dumps(dict(about=self.about(), when=time.strftime('%Y-%m-%d %H:%M'), resistor=self.resistor, raw={k: pair(v) for k, v in self.raw.items()}, guitar=self.guitar, full=pair(self.full), seen=pair(seen), top=pot, pot=self.pot, bleed=self.bleed, inner=self.inner, miss=self.bled_miss)))
    def bled(self, pot, seen):
        """The pot, its treble bleed if it has one, and the farads on the pickup's side of the pot (winding plus any shielded lead). While the volume turned, the low tones and the high ones have to agree on one place at every moment; they only do when both are reckoned with."""
        from scipy.optimize import least_squares
        y, s = seen[:, 0], seen[:, 1].real; f = self.live.f; places = np.linspace(0, 1, 201); c_total = self.guitar['rich'][2]; total = c_total-WINDING; w0 = WINDING/c_total; o, l, c = (self.raw[k][self.sweep.live] for k in ('open', 'load', 'short')); box = 1/self.resistor*(l-c)/(o-l)
        log = np.log(np.c_[abs(y), abs(y.real)+abs(y)/20]); j = np.arange(len(y)); fast = abs(log[np.minimum(j+4, len(y)-1)]-log[np.maximum(j-4, 0)]).max(1); slow = np.flatnonzero(fast < .6)   # what is heard while the knob moves fast belongs to no place
        if len(slow) < 40: slow = np.argsort(fast)[:40]
        some = [int(slow[0])]; gap = np.full(len(slow), np.inf)           # of the rest, moments spread evenly over all that was seen, however long the knob stood at its ends
        while len(some) < min(70, len(slow)): gap = np.minimum(gap, abs(log[slow]-log[some[-1]]).max(1)); some.append(int(slow[np.argmax(gap)]))
        some = np.sort(some)
        def off(pot, bleed, inner, y, close, s=None):
            """How far every moment is from its nearest place, and that place."""
            s = seen[some, 1].real if s is None else s; m = guitar(f, self.coil_at(pot, inner), total-inner, pot, places[:, None], 1., bleed=bleed); d = (m-y[:, None])/np.sqrt(s[:, None]**2+(close*abs(y[:, None])+3e-7)**2+(close*abs(m))**2); i = np.arange(len(y)); k = np.argmin((abs(d)**2).sum(-1), 1); best = d[i, k], places[k]
            for to in (np.maximum(k-1, 0), np.minimum(k+1, len(places)-1)):   # between two places
                step = d[i, to]-d[i, k]; part = np.clip(-(d[i, k]*step.conj()).real.sum(-1)/np.maximum((abs(step)**2).sum(-1), 1e-30), 0, 1); e = d[i, k]+part[:, None]*step; nearer = (abs(e)**2).sum(-1) < (abs(best[0])**2).sum(-1)
                best = np.where(nearer[:, None], e, best[0]), np.where(nearer, places[k]+part*(places[to]-places[k]), best[1])
            return best
        def still(pot, bleed, inner):
            """What would have been measured, had the knob stood still at every moment: it moves on while the tones are listened to."""
            v = off(pot, bleed, inner, y, .015, s)[1]; w = self.live.window[::self.live.n//8]; j = np.arange(len(w))-len(w)//2; near = v[np.clip(np.arange(len(v))[:, None]+j, 0, len(v)-1)]
            z = lambda v: 1/(box+guitar(f, self.coil_at(pot, inner), total-inner, pot, v[..., None], 1., bleed=bleed)); return ((box+y)*(z(near)*w[:, None]).sum(1)/w.sum()/z(v)-box)[some]
        def miss(*way): return float(np.mean(np.sort(np.minimum((abs(off(*way, still(*way), .015)[0])**2).sum(-1), 50))[:-4]))   # without the few worst, where the knob jumped
        low, high = np.array([*np.log([pot/2, 2e-11, 1, 3e4]), 0.]), np.array([*np.log([pot*4, 2e-8, 1e6, 1e9]), .95])   # the last: the share of total farads inside the guitar (may be below WINDING on low-capacitance single coils)
        def found(tries, use):
            """The way that fits best from any of the tries. use: which of the five numbers may move; without a bleed the middle three do not count."""
            use = np.array(use); bleeds = 1 in use
            def way(p): return float(np.exp(p[0])), tuple(float(q) for q in np.exp(p[1:4])) if bleeds else None, float(p[4]*c_total-WINDING)
            def closest(p, y, close):
                def flat(q): full = p.copy(); full[use] = q; d = off(*way(full), y, close)[0]; return np.r_[d.real.ravel(), d.imag.ravel()]
                q = least_squares(flat, np.clip(p[use], low[use]+1e-6, high[use]-1e-6), bounds=(low[use], high[use]), loss='soft_l1', diff_step=1e-3, x_scale=np.where(use == 4, .1, 1.)); best = p.copy(); best[use] = q.x; return q.cost, best
            best = min((closest(np.array([*np.log(t[:4]), t[4]]), y[some], .015) for t in tries), key=lambda q: q[0])[1]
            for _ in range(3): best = closest(best, still(*way(best)), .004)[1]
            return way(best)
        kinds = [(pot, 1e-9, 1e3, 1e7), (pot*1.4, 7e-10, 1e3, 1.5e5), (pot, 1e-9, 1e5, 1e7), (pot, 2e-10, 1e5, 1e7)]; way = pot, None, 0.; plain = least = miss(*way)
        for tries, use in (([(*kinds[0], q) for q in (w0, .4, .7)], (0, 4)), ([(*k, w0) for k in kinds], (0, 1, 2, 3)), ([(*k, q) for k in kinds for q in (.1, .4, .7)], (0, 1, 2, 3, 4))):   # the simplest that fits: internal capacitance before treble bleed
            if least < (.5 if way == (pot, None, 0.) else .2): break
            new = found(tries, use); now = miss(*new)
            if now < max(.5*least, least-.4): way, least = new, now
        some = slow; q = (WINDING+way[2])/c_total
        if way[1]:                                                         # a few moments tell what kind of guitar it is, all of them its exact values
            way = found([(way[0], *way[1], q), (way[0], 2.5*way[1][0], *way[1][1:], q)], (0, 1, 2, 3, 4) if abs(way[2]) > 1e-12 else (0, 1, 2, 3))
        elif abs(way[2]) > 1e-12:
            way = found([(*kinds[0], q)], (0, 4))
        self.bled_miss = plain, least; return way
    def coil_at(self, pot, inner=None, p=None):
        """The coil as measured, not as fitted: what is left of the guitar full up without its cable and pots. At the two low tones, use the rich fit when it describes the guitar well, avoiding single-bin sweep noise."""
        g = self.guitar if p is None else p['guitar']; full_all = self.full if p is None else p['full']; inn = (self.inner if p is None else p['inner']) if inner is None else inner
        f = self.live.f; s = 2j*np.pi*f; full = full_all[self.sweep.live].copy()
        if g.get('rich_off', 1.) < .03:
            h, r, c, pots, *metal = g['rich']; low = guitar(f[:2], coil(f[:2], h, r, *metal), c-WINDING, 2*pots)
            if (abs(full[:2]/low-1) < .1).all(): full[:2] = low
        return full-s*(g['rich'][2]-WINDING-inn)-1/pot-1/(pot+1/(s*TREBLE))
    def know(self, pot, focus=None):
        """Every place of the two knobs (for each measured pickup position) and what the tones would find there."""
        if not self.pickups and self.guitar is not None: self.pickups = [dict(name='Pickup 1', guitar=self.guitar, full=self.full, inner=self.inner)]; self.active = 0
        elif len(self.pickups) == 1: self.pickups[0]['inner'] = self.inner
        f = self.live.f; self.v_places = np.r_[np.linspace(0, .98, 99), np.linspace(.982, 1., 10)]   # 0.002 resolution across 9.8..10.0 where taper(x) is steepest
        self.places = np.linspace(0, 1, 101); v, t = np.meshgrid(self.v_places, self.places, indexing='ij'); vw = np.diff(np.r_[0., (self.v_places[:-1]+self.v_places[1:])/2, 1.]); self.v_prior = vw[:, None]
        o, l, c = (self.raw[k][self.sweep.live] for k in ('open', 'load', 'short')); self.short, self.scale = c, self.resistor*(o-l)/(l-c)/(o-c); self.box = 1/self.scale/(o-c)   # ohms at the line = scale*(r-short), with the box and the input beside the guitar
        for p in self.pickups:
            cable = p['guitar']['rich'][2]-WINDING-p['inner']; p['own'] = self.coil_at(pot, p=p)
            p['map'] = guitar(f, p['own'], cable, pot, v[..., None], t[..., None], bleed=self.bleed); p['ohms'] = 1/(p['map']+self.box)
        self._sync(); self.track = pot, self.guitar['rich'][2]-WINDING-self.inner
        self.all_map = np.stack([p['map'] for p in self.pickups]); self.all_ohms = np.stack([p['ohms'] for p in self.pickups]); m = len(self.pickups)
        self._or, self._oi = self.all_ohms.real.astype(np.float32), self.all_ohms.imag.astype(np.float32)   # precomputed real/imag tables keep multi-pickup look() fast
        self._var0 = ((.015*abs(self.all_map)*abs(self.all_ohms)**2)**2+30**2).astype(np.float32)
        self._sr, self._si = np.diff(self._or, axis=1)/2, np.diff(self._oi, axis=1)/2; self._s2 = self._sr**2+self._si**2
        pw = np.full(m, 1/m) if focus is None or m == 1 else np.where(np.arange(m) == focus, .99, .01/(m-1))
        self.belief = (pw[:, None, None]*self.v_prior[None]/len(self.places)*np.ones((1, 1, len(self.places)))).copy()
        self._k = {}; self.noise = 0; self.rest = [self.belief]; self.turning = None; self.fresh = 0; self.seen = np.full(len(f), np.inf); self._sw = 0
    def _blur(self, b, sv, st):
        """Reflecting Gaussian transition in knob space (stationary on [0, 1], exact on the refined volume grid)."""
        def mat(key, p, sig):
            k = self._k.get(key)
            if k is None:
                if sig <= 0: k = np.eye(len(p))
                else:
                    s = sig*.01; wc = np.diff(np.r_[0., (p[:-1]+p[1:])/2, 1.])
                    k = (np.exp(-.5*((p[:, None]-p)/s)**2)+np.exp(-.5*((p[:, None]+p)/s)**2)+np.exp(-.5*((p[:, None]+p-2)/s)**2))*wc[:, None]; k /= k.sum(0, keepdims=True)
                self._k[key] = k
            return k
        return mat(('v', sv), self.v_places, sv)@b@mat(('t', st), self.places, st).T
    def look(self):
        """One live answer from the last third of a second: volume, tone, active pickup, how sure of each, whether the tone knob is heard at all, and whether this is still a measured pickup. None while there is too little sound."""
        n = self.live.n
        if self.guitar is None or len(self.kept) < n: return None
        if self.now is not None and not self.new: return self.now
        self.new = 0; self.kept = self.kept[-n:]; self.check(self.kept, True)
        if self.loud: return self.now                                     # a chord too loud for the input: the knobs stay where they were
        r, sigma = self.live.ratio(self.kept); z, moved, moving = self.follow(r, sigma); y = 1/z-self.box; s = np.hypot(abs(self.scale)*self.noise, moved)
        v_z = (s**2+(abs(z)**2*(.015*abs(y)+3e-7))**2).astype(np.float32); w = 1/(v_z+self._var0)   # in ohms: near the bottom, siemens go to infinity and their noise with them
        mr, mi = np.float32(z.real)-self._or, np.float32(z.imag)-self._oi; d = ((mr*mr+mi*mi)*w).sum(-1).astype(np.float64)
        for at, sign in ((slice(None, -1), np.float32(1.)), (slice(1, None), np.float32(-1.))):   # near the bottom one place of the volume is 20 % from the next: exact projection via ||m - a*u||^2 = ||m||^2 - 2*a*<u,m> + a^2*||u||^2
            wa = w[:, at]; dot = (sign*(self._sr*mr[:, at]+self._si*mi[:, at])*wa).sum(-1); uu = (self._s2*wa).sum(-1)
            along = np.clip(dot/np.maximum(uu, np.float32(1e-30)), np.float32(0.), np.float32(1.))
            d[:, at] = np.minimum(d[:, at], d[:, at]+(along*(along*uu-2*dot)).astype(np.float64))
        vp, tp = self.v_places, self.places; mean = lambda wt, p: (float(wt@p), float(np.sqrt(max(wt@p**2-(wt@p)**2, 0)))); m = len(self.pickups)
        b = self.belief if moving == self.turning or not moving else self.rest[0]; each_t = 1/len(tp); one, other = b.sum(2, keepdims=True), b.sum(1, keepdims=True)   # mostly one knob moves at a time: with the volume down the tone is hard to hear, and then it stays what it was
        if moving == 'volume': b = (self._blur(b, 1.5, 0)+.05*self._blur(b, 8, 0)+1e-3*self.v_prior[None]*other+1e-12)*np.exp(-.6*(d-d.min(1, keepdims=True))); self.belief = b/np.maximum(b.sum(1, keepdims=True), 1e-30)*other
        elif moving: b = (self._blur(b, 0, 1.5)+.05*self._blur(b, 0, 8)+1e-3*each_t*one+1e-12)*np.exp(-.6*(d-d.min(2, keepdims=True))); self.belief = b/np.maximum(b.sum(2, keepdims=True), 1e-30)*one
        else:
            stirred = bool((abs(z-self.seen) > .004*abs(z)+3*abs(self.scale)*self.noise+10).any()); self.fresh = 12 if stirred else max(self.fresh-1, 0)
            sv, st = (1.5, .4) if d.flat[b.argmax()]-d.min() > .05 else (.9, .4) if self.fresh else (.2, .1)   # at rest it hardly spreads, or noise carries it off, as at volume 0 and tone 10
            d_pk = d.min((1, 2)); best_k = int(d_pk.argmin()); pk_seen = m > 1 and np.ptp(d_pk) >= 1.; t_hidden = np.ptp(d[best_k].min(0)) < 1.
            if pk_seen:                                                   # allow switching pickup at the same (volume, tone)
                p_sw = 2e-3; b = (1-p_sw)*b+(p_sw/(m-1))*(b.sum(0, keepdims=True)-b); one, other = b.sum(2, keepdims=True), b.sum(1, keepdims=True)
            if t_hidden:                                                  # tone hidden by low volume: preserve tone marginal (and pickup marginal if pickups are hidden too)
                if pk_seen:
                    bt = b.sum((0, 1), keepdims=True); b = (self._blur(b, sv, 0)+1e-4*self.v_prior[None]*other+1e-8*self.v_prior[None]*bt/m+1e-12)*np.exp(-.6*(d-d.min((0, 1), keepdims=True))); self.belief = b/np.maximum(b.sum((0, 1), keepdims=True), 1e-30)*bt
                else:
                    b = (self._blur(b, sv, 0)+1e-4*self.v_prior[None]*other+1e-12)*np.exp(-.6*(d-d.min(1, keepdims=True))); self.belief = b/np.maximum(b.sum(1, keepdims=True), 1e-30)*other
            elif m > 1 and not pk_seen:                                   # pickups indistinguishable (rare with tone visible): preserve pickup marginal
                pk_w = b.sum((1, 2), keepdims=True); b = (self._blur(b, sv, st)+1e-4*self.v_prior[None]*other+1e-6*one*each_t+1e-9)*np.exp(-.6*(d-d.min((1, 2), keepdims=True))); self.belief = b/np.maximum(b.sum((1, 2), keepdims=True), 1e-30)*pk_w
            else:
                b = (self._blur(b, sv, st)+1e-4*self.v_prior[None]*other+1e-6*one*each_t+(1e-7*self.v_prior[None]*each_t/m if pk_seen else 0)+1e-9)*np.exp(-.6*(d-d.min())); self.belief = b/b.sum()
        if moving or stirred: self.seen = z
        self.turning = moving; self.rest = (self.rest+[self.belief])[-8:] if moving else [self.belief]   # what was known before the turn, or a third of a second ago when it lasts longer
        pk_prob = self.belief.sum((1, 2)); best_pk = int(pk_prob.argmax()); best_miss = float(d[best_pk].min()/(2*len(y)-2))
        if not moving and m > 1 and np.ptp(d.min((1, 2))) >= 1. and best_pk != self.active and pk_prob[best_pk] > .85 and best_miss < STRANGE:
            self._sw += 1
            if self._sw >= 3: self.active = best_pk; self._sw = 0; self._sync()
        else: self._sw = 0
        ba = self.belief[self.active]; bs = ba.sum(); ba = ba/bs if bs > 1e-12 else self.belief.sum(0)
        da = d[self.active]; d101 = np.vstack([da[:98], da[98:101].min(0), da[101:106].min(0), da[106:].min(0)])
        (v, dv), (t, dt) = mean(ba.sum(1), vp), mean(ba.sum(0), tp); alone = np.exp(-.3*(d101-da.min())).sum(0); heard = mean(alone/alone.sum(), tp)[1] < .12   # heard: the tones tell the tone knob's place now, without what was known before
        self.now = dict(volume=v, tone=t, volume_off=dv, tone_off=dt, tone_heard=heard, miss=float(d.min()/(2*len(y)-2)), pickup=self.active, pickup_name=self.pickups[self.active]['name'], pickup_prob=float(pk_prob[self.active]), y=y, sigma=s*abs(y+self.box)**2); return self.now
    def follow(self, r, sigma):
        """Ohms at the line now, and how wrong each may be because a knob moved or a pickup switched in the last third of a second. The high tones are then taken from its newest piece. The low ones cannot be; how far the knob took them meanwhile follows from the places the high ones passed. Also which knob that was, None when both rest or a pickup switched."""
        z = self.scale*(r-self.short); moved = np.zeros(len(z)); high = self.live.f > 1e4; quick = self.live.quick(self.kept)
        if quick is None: self.noise = np.maximum(sigma, .8*self.noise); return z, moved, None
        q, loose, part = quick; k = abs(self.scale[high]); q = self.scale[high]*(q-self.short[high]); loose = k*loose; far = abs(q-q[-1]); spread = np.sqrt((part[:, None]*far**2).sum(0)); moving = None
        if (far > 4*loose+.02*abs(q[-1])+60).any():
            best = np.inf; hold = np.maximum(sigma, .8*self.noise)[~high]; step = abs(np.diff(q, axis=0)); blur = np.zeros(q.shape); blur[1:] = step; blur[:-1] = np.maximum(blur[:-1], step)   # a piece in which the knob moved lies between places
            ra = self.rest[0][self.active]; v, t = ra.sum(1).argmax(), ra.sum(0).argmax()
            for knob, way, at, pl in (('volume', self.ohms[:, t], v, self.v_places), ('tone', self.ohms[v], t, self.places)):   # the likeliest way of either knob through the pieces, from where it was
                jump = ((pl[:, None]-pl)/.25)**2
                d = (abs(q[:, None]-way[:, high])**2/(loose**2+(.15*blur[:, None])**2+(.015*abs(way[:, high]))**2+30**2)).sum(-1); cost = d[0]+jump[at]; back = []
                for one in d[1:]: total = cost[:, None]+jump; back.append(total.argmin(0)); cost = total.min(0)+one
                path = [cost.argmin()]
                for one in back[::-1]: path.append(one[path[-1]])
                low = way[path[::-1]][:, ~high]; mean = part@low; far = np.sqrt((part[:, None]*abs(low-low[-1])**2).sum(0))
                off = cost.min()+(abs(z[~high]-mean)**2/((.3*far)**2+(.02*abs(mean))**2+(abs(self.scale[~high])*hold)**2+30**2)).sum()
                if off < best: best = off; moving = knob; moved[~high] = far
            if len(self.pickups) > 1:                                     # check whether a sudden jump is a pickup switch rather than a knob turn
                o0 = self.all_ohms[self.active, v, t]; d0 = (abs(q-o0[high])**2/(loose**2+(.15*blur)**2+(.015*abs(o0[high]))**2+30**2)).sum(-1)
                for j in range(len(self.pickups)):
                    if j == self.active: continue
                    oj = self.all_ohms[j, v, t]; dj = (abs(q-oj[high])**2/(loose**2+(.15*blur)**2+(.015*abs(oj[high]))**2+30**2)).sum(-1)
                    costs = [d0[:c].sum()+dj[c:].sum() for c in range(len(q))]; cut = int(np.argmin(costs))
                    w0 = part[:cut].sum(); mean = w0*o0[~high]+(1-w0)*oj[~high]; far_sw = np.sqrt(w0)*abs(o0[~high]-oj[~high])
                    off = costs[cut]+(abs(z[~high]-mean)**2/((.3*far_sw)**2+(.02*abs(mean))**2+(abs(self.scale[~high])*hold)**2+30**2)).sum()
                    if off < best: best = off; moving = None; moved[~high] = far_sw
            newer = np.hypot(k*sigma[high], spread) > loose; i = np.flatnonzero(high); z = z.copy(); z[i[newer]] = q[-1][newer]; moved[i] = np.where(newer, loose, spread); sigma = np.where(high & np.isin(np.arange(len(z)), i[newer]), 0, sigma)
        self.noise = np.maximum(sigma, .8*self.noise); return z, moved, moving
    def impedance(self, f, volume=1., tone=1.):
        """Ohms by the fitted guitar with its knobs anywhere."""
        h, r, c, pots, *metal = self.guitar['rich']; pot, cable = self.track; return 1/guitar(f, coil(f, h, r, *metal)+self.loss()+2j*np.pi*f*self.inner, cable, pot, volume, tone, bleed=self.bleed)
    def loss(self): return max(1/self.guitar['rich'][3]-2/self.track[0], 0)   # siemens across the coil, beside the two pots
    def numbers(self):
        """The guitar as the plugin takes it, link.NUMBERS but for the knobs."""
        h, r, c, _, iron, edge = self.guitar['rich']; ohms, farads = self.input(); return dict(henry=h, ohms=r, farads=c, pots=self.track[0]/2, loss=self.loss(), iron=iron, edge=edge, heardOhms=ohms if 1e4 < ohms < 1e8 else 1e8, heardFarads=max(farads, 0.))

# --- The interface --------------------------------------------------------------------------------
class Interface:
    """An ASIO device: the tones out, the guitar and a copy of the tones in, all by one clock."""
    def __init__(self, name=None, rate=None, inputs=(1, 2), outputs=(3, 4)):
        os.environ['SD_ENABLE_ASIO'] = '1'; import sounddevice as sd; self.sd = sd; sys.setswitchinterval(2e-4)   # the driver's calls must not wait for the window's sums when its buffer is short
        found = [d for d in sd.query_devices() if sd.query_hostapis(d['hostapi'])['name'] == 'ASIO']
        fits = [d for w in ([name] if name else ['UMC', 'Quad Cortex']) for d in found if w.lower() in d['name'].lower()]
        if not fits: raise Trouble(f"No ASIO device {'called '+name if name else 'that I know'} is connected. Connected: {', '.join(d['name'] for d in found) or 'none'}. Choose one with --device.")
        d = fits[0]; self.name = d['name']; self.steady = inputs[1] > 0; ins = [c-1 for c in inputs if c]; outs = [c-1 for c in outputs if c]
        if max(ins) >= d['max_input_channels'] or max(outs) >= d['max_output_channels']: raise Trouble(f"{self.name} has {d['max_input_channels']} inputs and {d['max_output_channels']} outputs. Choose others with --input, --copy-input, --tone and --copy.")
        self.key = ''.join(c if c.isalnum() else '-' for c in f"{self.name} {'-'.join(map(str, (*inputs, *outputs)))}"); self.loop = np.zeros(1, np.float32); self.at = 0; self.heard = []; self.lost = False; self.lock = threading.Lock(); self.plugs = ins, outs; self.stream = self.over = None; self.block = self.skip = 0; self.last = time.monotonic()
        self.open(d, [rate] if rate else [96000, 48000, 44100])
    def open(self, d, rates):
        sd, (ins, outs), tried = self.sd, self.plugs, []
        for r in rates:
            now = d['default_low_input_latency']*d['default_samplerate']/r   # the buffer the driver is set to: any other would change it for every program, and 'high' asks for its largest
            try: self.stream = sd.Stream(device=(d['index'], d['index']), samplerate=r, channels=(len(ins), len(outs)), dtype='float32', latency=now, extra_settings=(sd.AsioSettings(ins), sd.AsioSettings(outs)), callback=self.turn); self.stream.start(); break
            except sd.PortAudioError as e: tried.append(f'{r}: {e}'); self.shut()
        else: raise Trouble(f'{self.name} does not open. Close other programs that use it, such as REAPER. ({"; ".join(tried)})')
        self.rate = r; self.latency = sum(self.stream.latency); self.last = time.monotonic()+1   # a driver may need a moment for its first call
    def again(self):
        """Opens the device anew after its sound stopped, as when another program changes the buffer: PortAudio does not pass on that the driver asks for it."""
        self.last = time.monotonic()+1; self.shut(); self.sd._terminate(); self.sd._initialize()   # only this reads the new buffer size
        d = [d for d in self.sd.query_devices() if d['name'] == self.name and self.sd.query_hostapis(d['hostapi'])['name'] == 'ASIO']
        if not d: raise Trouble(f'{self.name} is gone. Waiting for it.')
        self.open(d[0], [self.rate])
        with self.lock: self.heard, self.lost, self.skip = [], True, int(self.rate*(.5+self.latency))
        if not self.steady: self.over = 'The interface stopped and was opened again. Without the cable for the copy that spoils the calibration: restart this program and calibrate again.'
    def shut(self):
        s, self.stream = self.stream, None
        try: s and s.close()
        except self.sd.PortAudioError: pass
    @property
    def about(self): return f'{self.name}, {self.rate/1000:g} kHz'+(f', buffer {self.block}' if self.block else '')
    def turn(self, heard, out, frames, when, status):
        with self.lock:
            i = (self.at+np.arange(frames)) % len(self.loop); out[:] = self.loop[i, None]; self.at += frames; self.lost |= bool(status); self.block = frames; self.last = max(self.last, time.monotonic())
            if self.skip > 0: self.skip -= frames; return                 # just opened again: the tones are still on their way
            self.heard.append(np.column_stack([heard[:, 0], heard[:, 1] if self.steady else out[:, 0]]).astype(float))   # without the second cable: what was sent, which is late by the same time as long as the device stays open
    def play(self, wave):
        with self.lock: self.loop, self.at, self.heard, self.lost = wave.astype(np.float32), 0, [], False
    def take(self):
        if self.over: raise Trouble(self.over)
        if time.monotonic()-self.last > 1: self.again()
        with self.lock: x, lost, self.heard, self.lost = self.heard, self.lost, [], False
        return (np.concatenate(x) if x else np.zeros((0, 2))), lost
    def close(self): self.shut()

class Simulated:
    """The box, an interface with its faults and a guitar that can be turned and played. Sound is worked out in overlapping pieces, each with the knobs where they stand."""
    name = about = 'Simulated interface'; key = 'simulated'; steady = True; latency = .05
    def __init__(self, rate=48000, seed=0, playing=None, clock=True, henry=4.1, ohms=7.6e3, cable=480e-12, pot=5.2e5, loss=9e5, resistor=1e4, output=1.55, full=2.2, iron=.25, tone_pot=None, treble=TREBLE, bleed=None, inner=0.):
        self.rate, self.playing, self.clock, self.resistor = rate, playing, clock, resistor; self.draw = q = np.random.default_rng(seed); off = lambda x, part: x*(1+part*q.uniform(-1, 1)); self.output, self.full = output, full   # volts at digital full scale
        self.inject, self.stray, self.input, self.lead = off(4.7e6, .05), off(4e-13, .5), off(1e6, .03), off(2e-10, .3); self.gain, self.copy, self.late = off(1, .1), off(.4, .3), q.uniform(0, 1e-6); self.leak = off(1e-4, .5)
        self.henry, self.ohms, self.cable, self.pot, self.loss = henry, ohms, cable, pot, loss; self.iron, self.tone_pot, self.treble, self.bleed, self.inner = iron, tone_pot or pot, treble, bleed, inner; self.plugged, self.volume, self.tone, self.play_now = 'nothing', 1., 1., False
        self.hop = round(rate*.04); self.n = 4*self.hop; self.f = np.fft.rfftfreq(self.n, 1/rate); self.f[0] = 1e-3; self.shape = .5-.5*np.cos(np.pi*np.arange(2*self.hop)/self.hop); self.play(np.zeros(1))
    def play(self, wave): self.loop = wave.astype(float); self.at = 0; self.tail = np.zeros((self.n, 2)); self.began = time.monotonic(); self.done = 0; self.ready = np.zeros((0, 2))
    def pickup(self, f):
        if getattr(self, 'coil', None) is not None: return self.coil(f)
        s = 2j*np.pi*f; q = np.sqrt(s/(2*np.pi*3e3)); return 1/(self.ohms+s*self.henry*(1-self.iron*q/(1+q)))+s*(WINDING+self.inner)+1/self.loss   # iron: currents in the metal parts, here pushed out of them bit by bit, which the fit's plain edge does not follow exactly
    def truth(self, f, volume=None, tone=None): return guitar(f, self.pickup(f), self.cable, self.pot, self.volume if volume is None else volume, self.tone if tone is None else tone, self.tone_pot, self.treble, self.bleed)
    def piece(self):
        """The next 40 ms."""
        h, f = self.hop, self.f; s = 2j*np.pi*f; i = self.at+np.arange(2*h); tones = np.fft.rfft(self.loop[i % len(self.loop)]*self.shape, self.n)*self.output; into = 1/self.inject+s*self.stray; own = into+1/self.input+s*self.lead
        if self.plugged == 'guitar':
            hum = sum(2e-3/k*np.sin(2*np.pi*50*k*i/self.rate+k) for k in range(1, 12)); e = hum+(self.playing[i % len(self.playing)] if self.play_now and self.playing is not None else 0); a = taper(self.volume); coil_, up = self.pickup(f), over(f, (1-a)*self.pot, self.bleed)
            low = 1/max(a*self.pot, 20)+s*self.cable+own; top = coil_+1/(self.tone_pot*taper(self.tone)+1/(s*self.treble))+1/(up+1/low); v = tones*into/(own+self.truth(f))+np.fft.rfft(e*self.shape, self.n)*coil_/top/(1+up*low)
        else: v = tones*into/(own+(1/self.resistor if self.plugged == 'resistor' else 0))
        v = v*self.gain*np.exp(-s*self.late)/self.full+tones/self.output*self.leak*(1j*f/2e4); self.tail += np.fft.irfft(np.array([v, tones/self.output*self.copy]).T, self.n, axis=0); y = self.tail[:h].copy(); self.tail = np.concatenate([self.tail[h:], np.zeros((h, 2))]); self.at += h
        return np.clip(y+self.draw.normal(0, 5e-6, (h, 2)), -1, 1)
    def run(self, seconds):
        self.ready = np.concatenate([self.ready, *(self.piece() for _ in range(math.ceil(seconds*self.rate/self.hop)))])
    def take(self):
        if self.clock:
            late = (time.monotonic()-self.began)*self.rate-self.done
            if late > self.rate: self.began += late/self.rate-1; late = self.rate
            if late >= self.hop: k = int(late//self.hop); self.done += k*self.hop; self.run(k*self.hop/self.rate)
        x, self.ready = self.ready, np.zeros((0, 2)); return x, False
    def close(self): pass

def plucks(rate, seconds=20):
    """Something to play in the simulation: decaying notes with a thump of the hand at each."""
    q = np.random.default_rng(3); y = np.zeros(int(rate*seconds)); at = 0
    while at < len(y)-rate//2:
        f = 82.41*2**(q.integers(0, 24)/12); n = min(int(rate*1.5), len(y)-at); t = np.arange(n)/rate; y[at:at+n] += .12*sum(np.sin(2*np.pi*f*k*t+q.uniform(0, 6))*np.exp(-t*(2+k))/k for k in range(1, 12))*np.minimum(t/.002, 1)+.004*np.sin(2*np.pi*25*t)*np.exp(-t/.05); at += int(rate*q.uniform(.15, .7))
    return y

if __name__ == '__main__':
    q = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); q.add_argument('--sim', action='store_true'); q.add_argument('--link', action='store_true'); q.add_argument('--list', action='store_true'); q.add_argument('--device'); q.add_argument('--rate', type=int); q.add_argument('--level', type=float, default=-3.)
    for k, d in (('input', 1), ('copy-input', 2), ('tone', 3), ('copy', 4)): q.add_argument('--'+k, type=int, default=d)
    a = q.parse_args()
    if a.list:
        os.environ['SD_ENABLE_ASIO'] = '1'; import sounddevice as sd
        for d in sd.query_devices():
            if sd.query_hostapis(d['hostapi'])['name'] == 'ASIO': print(f"{d['name']}: {d['max_input_channels']} inputs, {d['max_output_channels']} outputs")
        sys.exit()
    import window; window.show(a)
