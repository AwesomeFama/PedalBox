"""Checks the measuring without a box: simulated boxes, interfaces and guitars, their values drawn at random within what parts and pots really do. Usage: python check.py [guitars [the first one]] [-v]
The guitar is played with the recording in ../tests, or with made-up notes if that is missing."""
import os, sys, time
os.environ.setdefault('OPENBLAS_NUM_THREADS', '1')
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import numpy as np
import impedance as im

RECORDING = im.HERE.parent/'tests/guitar.flac'
IRON, PARTS, LEVEL = (float(os.environ.get(k, d)) for k, d in (('IRON', .35), ('PARTS', .1), ('LEVEL', -3)))   # losses in the pickups' metal, how far the tone pot and its capacitor are from what is assumed, how loud the tones are in dB
BLEEDS = [(1e-9, 1, 1e12), (6.8e-10, 1, 1.5e5), (1.2e-9, 1.3e5, 1e12), (1.8e-10, 1.3e5, 1e12), (4.7e-10, 1, 1e12), (2.2e-9, 1, 2.2e5)]   # the usual ones: farads, ohms in series, ohms across
PLACES = [(1, 1), (.9, 1), (.7, 1), (.5, 1), (.3, 1), (.1, 1), (1, .7), (1, .4), (.8, .4), (.5, .4), (1, .4), (1, .1), (.6, .1), (1, .1), (1, 0), (.7, 0), (1, .5), (.8, .8)]

def played(rate):
    if not RECORDING.exists(): return im.plucks(rate)
    import soundfile, scipy.signal
    x, fs = soundfile.read(RECORDING); x = (x if x.ndim == 1 else x[:, 0])[:30*fs]*5; g = np.gcd(rate, fs); return scipy.signal.resample_poly(x, rate//g, fs//g)   # 5 V at full scale

def one(job):
    seed, talk = job; q = np.random.default_rng(100+seed); rate = 48000 if seed % 2 else 96000; h, r, c, p = list(im.GUITARS.values())[seed % 3]; off = lambda x, part: x*(1+part*q.uniform(-1, 1))
    kind = dict(output=5.8, full=5.8) if seed % 2 else {}                  # the Quad Cortex mini's levels, else the UMC404HD's
    bleed = BLEEDS[seed % 6] if seed//6 % 2 else None                      # every other six guitars have one
    inner = (0, 0, 2e-10, 6e-10)[(seed+seed//12) % 4]                     # farads inside the guitar, such as a shielded lead to the pickup
    pot = off(2*p, .2); s = im.Simulated(rate, seed, played(rate), False, henry=off(h, .3), ohms=off(r, .3), cable=off(c-im.WINDING, .4), pot=pot, tone_pot=off(pot, PARTS), treble=off(im.TREBLE, PARTS), loss=q.uniform(4e5, 3e6), iron=IRON*q.random(), bleed=bleed, inner=inner, **kind); s.key = 'check'; s.steady = False
    m = im.Meter(s, LEVEL, 1e4); bad, told, worst = [], [], {}
    def step(name, plugged, volume=1.):
        s.plugged, s.volume, s.tone = plugged, volume, 1.; m.start(m.live if name == 'turn' else m.sweep)
        if name == 'turn':
            for v in np.r_[np.linspace(1, 0, 150), np.linspace(0, 1, 150)]: s.volume = v; s.run(.04)
        else: s.run(im.SECONDS[name]+1)
        m.feed(); told.append(m.finish(name, m.kept))
    def refuses(name, *a):
        try: step(name, *a)
        except im.Trouble: return
        bad.append(f'{name} accepted {a}')
    try:
        step('open', 'nothing'); refuses('load', 'nothing'); step('load', 'resistor'); refuses('short', 'guitar', 1.); step('short', 'guitar', 0.); refuses('full', 'guitar', 0.); step('full', 'guitar'); step('turn', 'guitar')
    except im.Trouble as e: return seed, [f'stopped: {e}'], told, worst
    if bool(m.bleed) != bool(bleed): bad.append(f'treble bleed {bleed} taken for {m.bleed}')
    if abs(m.inner-inner) > .3*inner+5e-11: bad.append(f'{inner*1e12:.0f} pF inside the guitar taken for {m.inner*1e12:.0f}')
    g = m.guitar; note = lambda k, x, most: (worst.__setitem__(k, max(worst.get(k, 0), x)), x > most and bad.append(f'{k} {x:.3g}, at most {most:g}'))
    note('full up, measured %', 100*float(np.max(abs(m.full/s.truth(m.sweep.f, 1, 1)-1))), 4); note('inductance %', 100*abs(g['henry']/s.henry-1), 15); note('resistance %', 100*abs(g['ohms']/s.ohms-1), 4); note('capacitance %', 100*abs(g['farads']/(s.cable+inner+im.WINDING)-1), 5); note('volume pot %', 100*abs(m.pot/s.pot-1), 15 if bleed else 6)
    f = np.geomspace(80, 8000, 80); note('the four values for the plugin, dB', float(np.max(abs(20*np.log10(abs(im.guitar(f, im.coil(f, g['henry'], g['ohms']), g['farads']-im.WINDING, 2*g['pots'])/s.truth(f, 1, 1)))))), 1.5)
    n = m.numbers(); note('input, ohms %', 100*abs(n['heardOhms']*(1/s.input+1/s.inject)-1), 5); note('input, farads %', 100*abs(n['heardFarads']/(s.lead+s.stray)-1), 5)
    for v, t in PLACES: note('what the plugin is told, dB'+(', farads inside, not judged' if inner else ''), float(np.max(abs(20*np.log10(abs(im.guitar(f, im.coil(f, n['henry'], n['ohms'], n['iron'], n['edge'])+n['loss'], n['farads']-im.WINDING, 2*n['pots'], v, t)/im.guitar(f, s.pickup(f), s.cable, s.pot, v, t, s.tone_pot, s.treble)))))), 99 if inner else 1.5)   # it knows no treble bleed, and takes all farads beyond the winding's for the cable's
    s.plugged = 'guitar'; m.start(m.live)
    for loud in (False, True):
        s.play_now = loud; tag = 'playing' if loud else 'silent'; wrong, rare = [], []
        for v, t in PLACES:
            s.volume, s.tone = v, t; unsure = bleed and t < 1 and (v < 1 or loud)   # with a bleed, two places far apart can then look much alike
            for k in range(40):
                s.run(.04); m.feed(); a = m.look()
                if a is None or k < (12 if loud else 10): continue
                z = m.impedance(f, a['volume'], a['tone'])*s.truth(f); (rare if unsure else wrong).append(np.max(abs(20*np.log10(abs(z)))));
                if k < 39: continue
                if unsure:
                    q = f'volume, bleed and tone down, {tag}, not judged'; worst[q] = max(worst.get(q, 0), abs(a['volume']-v)); continue
                note(f'volume, {tag}', abs(a['volume']-v), .08);
                if v == t == 1:
                    for knob in im.TOPS: note(f'{knob} at 10 heard below, {tag}', 1-a[knob], 1-im.TOPS[knob])
                note(f'miss, {tag}', a['miss'], im.STRANGE); note(f"tone, {'heard' if a['tone_heard'] else 'not heard'}, {tag}", abs(a['tone']-t), .12 if a['tone_heard'] else 1)
                if v == 1 and t < (.6 if inner else .8) and not a['tone_heard']: bad.append(f'tone {t} not heard with the volume full up, {tag}')
                if talk and not loud: told.append(f"\n      {v} {t}: {a['volume']:.2f} {a['tone']:.2f} miss {a['miss']:.2f}{'' if a['tone_heard'] else ', tone not heard'}")
        if rare: worst[f'impedance, bleed and tone down, {tag}, 95 of 100 dB, not judged'] = float(np.percentile(rare, 95))
        note(f'impedance, {tag}, median dB', float(np.median(wrong)), 1); note(f'impedance, {tag}, 95 of 100 dB', float(np.percentile(wrong, 95)), 3)
    for loud in (False, True):                                            # the volume alone is turned down and up again: the tone must not seem to follow
        s.play_now = loud; s.volume, s.tone = 1., 1.; low = 1.
        for k, v in enumerate(np.r_[np.ones(20), np.linspace(1, .05, 60), np.full(30, .05), np.linspace(.05, 1, 60)]):
            s.volume = v; s.run(.04); m.feed(); a = m.look()
            if a and k > 14: low = min(low, a['tone'])
        note(f"tone seems to follow the volume, {'playing' if loud else 'silent'}", 1-low, .25)
    for loud in (False, True):                                            # quick turns: the answer must not leave the way the knob went, and the knob at rest must seem to rest
        s.play_now = loud; tag = 'playing' if loud else 'silent'; s.volume, s.tone = 1., 1.; past = [1.]
        for k in range(20): s.run(.04); m.feed(); m.look()
        for knob, to, took in (('volume', .3, .12), ('volume', 0, .25), ('volume', .8, .25), ('volume', .2, .12), ('volume', 1, .5), ('tone', .3, .25), ('tone', 1., .12), ('volume', 0, .12)):
            was = getattr(s, knob); other = 'tone' if knob == 'volume' else 'volume'
            for k in range(int((took+.8)/.04)):
                setattr(s, knob, was+(to-was)*min(k*.04/took, 1)); s.run(.04); m.feed(); a = m.look(); past = (past+[s.volume])[-14:]
                if a: note(f'volume in quick turns of the {knob}, {tag}', max(min(past)-a['volume'], a['volume']-max(past)), .25 if bleed else .1)
            note(f'volume after quick turns, {tag}', abs(a['volume']-s.volume), .05)
        for k in range(150): s.run(.04); m.feed(); note(f'volume held at 0, {tag}', m.look()['volume'], .03)
    s.volume = 1.; s.tone = 1.; s.henry *= .4; s.ohms *= .5; s.play_now = False   # another pickup is switched on: it must not pass for the one that was measured
    for _ in range(30): s.run(.04); m.feed(); a = m.look()
    worst['miss, other pickup, least'] = a['miss']; a['miss'] < 3*im.STRANGE and bad.append(f"another pickup goes unnoticed: {a['miss']:.2g}")
    return seed, bad, told, worst

def device():
    """The interface without one: the buffer must stay as the driver has it, also after another program changed it and the sound stopped."""
    class Driver:
        PortAudioError = OSError; now = 128; ready, asked, refuse = True, [], False; AsioSettings = staticmethod(list)
        def query_devices(self): return [dict(name='Quad Cortex', index=0, hostapi=0, max_input_channels=8, max_output_channels=8, default_samplerate=48000., default_low_input_latency=self.known/48000)]
        def query_hostapis(self, i): return dict(name='ASIO')
        def _terminate(self): self.ready = False
        def _initialize(self): self.ready, self.known = True, self.now
        def Stream(self, samplerate, latency, callback, **_):
            if samplerate != 48000 or self.refuse: raise OSError('no')
            assert self.ready; self.asked.append(round(latency*samplerate)); self.call = callback; stream = lambda: None; stream.start = stream.close = lambda: None; stream.latency = latency, latency; return stream
        def sound(self, blocks):
            for _ in range(blocks): out = np.zeros((self.asked[-1], 2), np.float32); self.call(out+.1, out, len(out), None, 0)
    d = Driver(); d._initialize(); was = sys.modules.get('sounddevice'); sys.modules['sounddevice'] = d; bad = []; turns = sys.getswitchinterval()
    try:
        a = im.Interface(); d.sound(10); x, lost = a.take()
        if d.asked != [128] or len(x) != 1280 or lost: bad.append(f'buffer 128: asked for {d.asked}, heard {len(x)}')
        d.now = 256; d.refuse = True; a.last -= 4
        try: a.take(); bad.append('a device that does not open again goes unnoticed')
        except im.Trouble: pass
        d.refuse = False; a.last -= 3; x, lost = a.take(); d.sound(100); y, _ = a.take(); d.sound(20); z, _ = a.take()
        if d.asked != [128, 256] or not lost or len(y) > 3000 or len(z) != 5120: bad.append(f'buffer changed to 256: asked for {d.asked}, lost {lost}, heard {len(y)}, {len(z)}')
        if '256' not in a.about: bad.append(f'the window says {a.about}')
    finally:
        sys.setswitchinterval(turns); sys.modules.pop('sounddevice')
        if was: sys.modules['sounddevice'] = was
    return bad

def tops():
    """Full up: readings from the chosen place on give exactly 10, and below it the knob goes on without a jump, in order, and unchanged further down."""
    bad = []; x = np.linspace(0, 1, 20001)
    for top in (*im.TOPS.values(), .9, .98, 1.):
        y = np.array([im.topped(q, top) for q in x]); step = np.diff(y)
        if (y[x >= top] != 1).any() or y[0] != 0: bad.append(f'{top}: the ends are {y[0]}, {y[x >= top].min()}')
        if step.min() < 0 or step.max() > 1.4*x[1]: bad.append(f'{top}: steps from {step.min():.2g} to {step.max():.2g}')
        if abs(y-x)[x < 4*top-3].max() > 1e-12: bad.append(f'{top}: changes the places far below')
    return bad

def probes():
    """Low-tone probes must ignore Drop-D and Low-E guitar notes, sweep_now must resist a single glitch window, and look must not double-count an unchanged buffer."""
    bad = []; t = im.Tones(48000, False); tt = np.arange(t.n)/48000
    for f in (73.42, 82.41):
        _, sig = t.ratio(np.column_stack([.1*np.sin(2*np.pi*f*tt)+.002*t.wave, t.wave]))
        if sig[:2].max() > 1e-3: bad.append(f'note {f} Hz inflated low-tone sigma to {sig[:2].max():.2g}')
    s = im.Simulated(48000, seed=0, clock=False); s.key = 'probe'; s.steady = False; m = im.Meter(s, -3., 1e4)
    s.plugged = 'nothing'; m.start(m.sweep); s.run(im.SECONDS['open']+1); m.feed(); x = m.kept.copy()
    _, s0 = m.sweep_now(x); x[m.sweep.n:m.sweep.n+200, 0] += .5; _, s1 = m.sweep_now(x)
    if np.median(s1)/max(np.median(s0), 1e-12) > 5: bad.append(f'one glitch inflated sweep_now sigma {np.median(s1)/np.median(s0):.1f}x')
    x_bad = m.kept.copy(); x_bad[:, 0] += np.random.default_rng(0).normal(0, .2, len(x_bad))
    try: m.finish('open', x_bad); bad.append('noisy open calibration was accepted')
    except im.Trouble: pass
    for name, plugged, vol in (('open', 'nothing', 1.), ('load', 'resistor', 1.), ('short', 'guitar', 0.), ('full', 'guitar', 1.)):
        s.plugged, s.volume, s.tone = plugged, vol, 1.; m.start(m.sweep); s.run(im.SECONDS[name]+1); m.feed(); m.finish(name, m.kept)
    s.plugged = 'guitar'; m.start(m.live); s.run(1.2); m.feed(); a1 = m.look(); b1 = m.belief.copy(); a2 = m.look()
    if a1 is None or a2 is not a1 or not np.array_equal(m.belief, b1): bad.append('look updated belief without new samples')
    return bad

def low_winding():
    """A single-coil pickup with less than 130 pF winding capacitance must not be mistaken for a treble bleed."""
    bad = []; s = im.Simulated(48000, seed=7, clock=False, henry=2.4, ohms=6e3, cable=450e-12, pot=250e3, loss=1e6, iron=.15, inner=80e-12-im.WINDING, output=5.8, full=5.8); s.key = 'low_cw'; s.steady = False; m = im.Meter(s, -3., 1e4)
    for name, plugged, vol in (('open', 'nothing', 1.), ('load', 'resistor', 1.), ('short', 'guitar', 0.), ('full', 'guitar', 1.)):
        s.plugged, s.volume, s.tone = plugged, vol, 1.; m.start(m.sweep); s.run(im.SECONDS[name]+1); m.feed(); m.finish(name, m.kept)
    s.plugged, s.volume, s.tone = 'guitar', 1., 1.; m.start(m.live)
    for v in np.r_[np.linspace(1, 0, 150), np.linspace(0, 1, 150)]: s.volume = v; s.run(.04)
    m.feed(); m.finish('turn', m.kept)
    if m.bleed is not None: bad.append(f'80 pF single coil mistaken for treble bleed {m.bleed}')
    if abs(m.pot/250e3-1) > .03: bad.append(f'pot {m.pot/1e3:.1f} k, expected 250 k')
    if abs((im.WINDING+m.inner)-80e-12) > 2e-11: bad.append(f'inside {(im.WINDING+m.inner)*1e12:.0f} pF, expected 80 pF')
    return bad

def tracking():
    """Kept tone must not drift while volume is held low, and volume near 10 (9.95, 9.98) must resolve accurately."""
    bad = []; s = im.Simulated(48000, seed=1, clock=False, henry=2.4, ohms=6e3, cable=480e-12, pot=300e3, loss=5e5, iron=.13, output=5.8, full=5.8); s.key = 'track'; s.steady = False; m = im.Meter(s, -3., 1e4)
    for name, plugged, vol in (('open', 'nothing', 1.), ('load', 'resistor', 1.), ('short', 'guitar', 0.), ('full', 'guitar', 1.)):
        s.plugged, s.volume, s.tone = plugged, vol, 1.; m.start(m.sweep); s.run(im.SECONDS[name]+1); m.feed(); m.finish(name, m.kept)
    s.plugged, s.volume, s.tone = 'guitar', 1., 1.; m.start(m.live)
    for v in np.r_[np.linspace(1, 0, 150), np.linspace(0, 1, 150)]: s.volume = v; s.run(.04)
    m.feed(); m.finish('turn', m.kept)
    s.plugged = 'guitar'; m.start(m.live)
    for t_init, v_hold in ((1., 0.), (.2, .3)):
        s.volume, s.tone = 1., t_init
        for _ in range(30): s.run(.04); m.feed(); a0 = m.look()
        s.volume = v_hold
        for _ in range(300): s.run(.04); m.feed(); a1 = m.look()
        if abs(a1['tone']-a0['tone']) > .02: bad.append(f'tone drifted from {a0["tone"]:.3f} to {a1["tone"]:.3f} at vol {v_hold}')
    for v_true in (1., .998, .995, .99):
        s.volume, s.tone = v_true, 1.
        for _ in range(30): s.run(.04); m.feed(); a = m.look()
        if abs(a['volume']-v_true) > .003: bad.append(f'volume {v_true} read as {a["volume"]:.4f}')
    return bad

def switching():
    """Multiple pickup positions (humbucker, coil split, and parallel middle) must switch automatically live without false switches during volume turns, and persist across restarts."""
    bad = []; rate = 48000; s = im.Simulated(rate, seed=3, playing=im.plucks(rate), clock=False, cable=460e-12, pot=500e3, output=5.8, full=5.8); s.key = '_check_pickups'; s.steady = True
    def mk(h, r, iron, cin, loss=1e6):
        return lambda f: 1/(r+2j*np.pi*f*h*(1-iron*np.sqrt(2j*np.pi*f/(2*np.pi*3e3))/(1+np.sqrt(2j*np.pi*f/(2*np.pi*3e3)))))+2j*np.pi*f*cin+1/loss
    p0, p1 = mk(4.4, 8.2e3, .22, 160e-12, 8e5), mk(2.2, 4.1e3, .15, 110e-12, 1.2e6); p2 = lambda f: p0(f)+p1(f)
    coils = (p0, p1, p2)
    try:
        m = im.Meter(s, -3., 1e4)
        for name, plugged, vol in (('open', 'nothing', 1.), ('load', 'resistor', 1.), ('short', 'guitar', 0.), ('full', 'guitar', 1.)):
            s.plugged, s.volume, s.tone, s.coil = plugged, vol, 1., p0; m.start(m.sweep); s.run(im.SECONDS[name]+1); m.feed(); m.finish(name, m.kept)
        s.plugged, s.volume, s.tone, s.coil = 'guitar', 1., 1., p0; m.start(m.live)
        for v in np.r_[np.linspace(1, 0, 150), np.linspace(0, 1, 150)]: s.volume = v; s.run(.04)
        m.feed(); m.finish('turn', m.kept)
        for c in (p1, p2): s.volume, s.tone, s.coil = 1., 1., c; m.start(m.sweep); s.run(im.SECONDS['extra']+1); m.feed(); m.finish('extra', m.kept)
        m.rename_pickup(0, 'Bridge'); m.save_guitar('Les Paul')
        s.volume, s.tone, s.coil = 1., 1., p1; m.start(m.sweep); s.run(im.SECONDS['full']+1); m.feed(); m.finish('full', m.kept)   # measuring another guitar must not overwrite the saved one
        if m.guitar_name is not None or 'Les Paul' not in m.guitars or len(m.guitars['Les Paul']['pickups']) != 3: bad.append('step 4 overwrote saved guitar')
        m.save_guitar('Tele')
        m2 = im.Meter(s, -3., 1e4)                                        # persistence round-trip with multiple named guitars
        if set(m2.guitars) != {'Les Paul', 'Tele'} or m2.guitar_name != 'Tele' or len(m2.pickups) != 1: bad.append(f'reloaded guitars {list(m2.guitars)}, current={m2.guitar_name}')
        if not m2.select_guitar('Les Paul') or len(m2.pickups) != 3 or m2.pickups[0]['name'] != 'Bridge' or m2.pot is None or abs(m2.pot/500e3-1) > .08: bad.append(f'select_guitar Les Paul failed: {len(m2.pickups)} pickups, pot={m2.pot}')
        s.plugged = 'guitar'; s.play_now = True; m2.start(m2.live); m2.select_pickup(0)
        for target in (0, 1, 2, 0, 2, 1):
            s.volume, s.tone, s.coil = 1., 1., coils[target]
            for _ in range(30): s.run(.04); m2.feed(); a = m2.look()
            if a['pickup'] != target: bad.append(f'pickup {target} read as {a["pickup"]}')
        s.volume, s.tone, s.coil = 1., 1., p0
        for _ in range(25): s.run(.04); m2.feed(); m2.look()
        for to, took in ((.2, .16), (1., .2), (0., .2), (1., .2)):
            was = s.volume
            for k in range(int((took+.5)/.04)):
                s.volume = was+(to-was)*min(k*.04/took, 1); s.run(.04); m2.feed(); a = m2.look()
                if a and a['pickup'] != 0: bad.append(f'false pickup switch to {a["pickup"]} during volume turn'); break
        m2.delete_guitar('Tele')
        if set(m2.guitars) != {'Les Paul'} or m2.guitar_name != 'Les Paul': bad.append(f'delete_guitar left {list(m2.guitars)}')
    finally:
        for suf in ('', '-guitar', '-guitars', '-tops', '-turn'):
            try: (im.MEASURED/f'{s.key}{suf}.json').unlink()
            except OSError: pass
    return bad

if __name__ == '__main__':
    given = [int(a) for a in sys.argv[1:] if a.isdigit()]; n, first = (given+[12, 0][len(given):])[:2]; t = time.time(); most, wrong = {}, 0
    for name, bad in (('interface', device()), ('full up', tops()), ('probes', probes()), ('low winding', low_winding()), ('tracking', tracking()), ('switching', switching())): wrong += len(bad); print(f"{name}: {'BAD' if bad else 'ok'}", *bad, sep='\n    ' if bad else '')
    with ProcessPoolExecutor(max(1, (os.cpu_count() or 2)//2)) as pool:
        for seed, bad, told, worst in pool.map(one, [(k, '-v' in sys.argv) for k in range(first, first+n)]):
            wrong += len(bad); print(f"guitar {seed}: {'BAD' if bad else 'ok'}", *bad, sep='\n    ' if bad else '')
            if '-v' in sys.argv: print('   ', ' '.join(told))
            for k, x in worst.items(): most[k] = min(most.get(k, 1e9), x) if 'least' in k else max(most.get(k, 0), x)
    print(f"\nworst of {n} guitars, played with {'a recording' if RECORDING.exists() else 'made-up notes'}:"); [print(f'  {k:40} {x:.3g}') for k, x in most.items()]; print(f'{wrong} BAD, {time.time()-t:.0f} s'); sys.exit(bool(wrong))
