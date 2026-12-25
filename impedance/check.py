"""Checks the measuring without a box: simulated boxes, interfaces and guitars, their values drawn at random within what parts and pots really do. Usage: python check.py [guitars] [-v]
With PCBstuff beside this repository (or its path in PCBSTUFF) the guitar is played with a real recording, otherwise with made-up notes."""
import os, sys, time
os.environ.setdefault('OPENBLAS_NUM_THREADS', '1')
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import numpy as np
import impedance as im

RECORDING = Path(os.environ.get('PCBSTUFF', im.HERE.parents[1]/'PCBstuff'))/'Silicon-Bender-R1__Neon-05b/soundtest/Pedaltest v2 - Clean DI.wav'
IRON, PARTS, LEVEL = (float(os.environ.get(k, d)) for k, d in (('IRON', .35), ('PARTS', .1), ('LEVEL', -3)))   # losses in the pickups' metal, how far the tone pot and its capacitor are from what is assumed, how loud the tones are in dB
PLACES = [(1, 1), (.9, 1), (.7, 1), (.5, 1), (.3, 1), (.1, 1), (1, .7), (1, .4), (.8, .4), (.5, .4), (1, .4), (1, .1), (.6, .1), (1, .1), (1, 0), (.7, 0), (1, .5), (.8, .8)]

def played(rate):
    if not RECORDING.exists(): return im.plucks(rate)
    import soundfile, scipy.signal
    x, fs = soundfile.read(RECORDING); x = (x if x.ndim == 1 else x[:, 0])[:30*fs]*5; g = np.gcd(rate, fs); return scipy.signal.resample_poly(x, rate//g, fs//g)   # 5 V at full scale

def one(job):
    seed, talk = job; q = np.random.default_rng(100+seed); rate = 48000 if seed % 2 else 96000; h, r, c, p = list(im.GUITARS.values())[seed % 3]; off = lambda x, part: x*(1+part*q.uniform(-1, 1))
    kind = dict(output=5.8, full=5.8) if seed % 2 else {}                  # the Quad Cortex mini's levels, else the UMC404HD's
    pot = off(2*p, .2); s = im.Simulated(rate, seed, played(rate), False, henry=off(h, .3), ohms=off(r, .3), cable=off(c-im.WINDING, .4), pot=pot, tone_pot=off(pot, PARTS), treble=off(im.TREBLE, PARTS), loss=q.uniform(4e5, 3e6), iron=IRON*q.random(), **kind); s.key = 'check'; s.steady = False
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
    g = m.guitar; note = lambda k, x, most: (worst.__setitem__(k, max(worst.get(k, 0), x)), x > most and bad.append(f'{k} {x:.3g}, at most {most:g}'))
    note('full up, measured %', 100*float(np.max(abs(m.full/s.truth(m.sweep.f, 1, 1)-1))), 4); note('inductance %', 100*abs(g['henry']/s.henry-1), 15); note('resistance %', 100*abs(g['ohms']/s.ohms-1), 4); note('capacitance %', 100*abs(g['farads']/(s.cable+im.WINDING)-1), 5); note('volume pot %', 100*abs(m.pot/s.pot-1), 6)
    f = np.geomspace(80, 8000, 80); note('the four values for the plugin, dB', float(np.max(abs(20*np.log10(abs(im.guitar(f, im.coil(f, g['henry'], g['ohms']), g['farads']-im.WINDING, 2*g['pots'])/s.truth(f, 1, 1)))))), 1.5)
    n = m.numbers(); note('input, ohms %', 100*abs(n['heardOhms']*(1/s.input+1/s.inject)-1), 5); note('input, farads %', 100*abs(n['heardFarads']/(s.lead+s.stray)-1), 5)
    for v, t in PLACES: note('what the plugin is told, dB', float(np.max(abs(20*np.log10(abs(im.guitar(f, im.coil(f, n['henry'], n['ohms'], n['iron'], n['edge'])+n['loss'], n['farads']-im.WINDING, 2*n['pots'], v, t)/s.truth(f, v, t)))))), 1.5)
    s.plugged = 'guitar'; m.start(m.live)
    for loud in (False, True):
        s.play_now = loud; tag = 'playing' if loud else 'silent'; wrong = []
        for v, t in PLACES:
            s.volume, s.tone = v, t
            for k in range(40):
                s.run(.04); m.feed(); a = m.look()
                if a is None or k < (12 if loud else 10): continue
                z = m.impedance(f, a['volume'], a['tone'])*s.truth(f); wrong.append(np.max(abs(20*np.log10(abs(z)))));
                if k < 39: continue
                note(f'volume, {tag}', abs(a['volume']-v), .05); note(f'miss, {tag}', a['miss'], im.STRANGE); note(f"tone, {'heard' if a['tone_heard'] else 'not heard'}, {tag}", abs(a['tone']-t), .12 if a['tone_heard'] else 1)
                if v == 1 and t < .8 and not a['tone_heard']: bad.append(f'tone {t} not heard with the volume full up, {tag}')
                if talk and not loud: told.append(f"\n      {v} {t}: {a['volume']:.2f} {a['tone']:.2f} miss {a['miss']:.2f}{'' if a['tone_heard'] else ', tone not heard'}")
        note(f'impedance, {tag}, median dB', float(np.median(wrong)), 1); note(f'impedance, {tag}, 95 of 100 dB', float(np.percentile(wrong, 95)), 2.5)
    s.volume = 1.; s.tone = 1.; s.henry *= .4; s.ohms *= .5; s.play_now = False   # another pickup is switched on: it must not pass for the one that was measured
    for _ in range(30): s.run(.04); m.feed(); a = m.look()
    worst['miss, other pickup, least'] = a['miss']; a['miss'] < 3*im.STRANGE and bad.append(f"another pickup goes unnoticed: {a['miss']:.2g}")
    return seed, bad, told, worst

if __name__ == '__main__':
    n = next((int(a) for a in sys.argv[1:] if a.isdigit()), 12); t = time.time(); most, wrong = {}, 0
    with ProcessPoolExecutor(max(1, (os.cpu_count() or 2)//2)) as pool:
        for seed, bad, told, worst in pool.map(one, [(k, '-v' in sys.argv) for k in range(n)]):
            wrong += len(bad); print(f"guitar {seed}: {'BAD' if bad else 'ok'}", *bad, sep='\n    ' if bad else '')
            if '-v' in sys.argv: print('   ', ' '.join(told))
            for k, x in worst.items(): most[k] = min(most.get(k, 1e9), x) if 'least' in k else max(most.get(k, 0), x)
    print(f"\nworst of {n} guitars, played with {'a recording' if RECORDING.exists() else 'made-up notes'}:"); [print(f'  {k:40} {x:.3g}') for k, x in most.items()]; print(f'{wrong} BAD, {time.time()-t:.0f} s'); sys.exit(bool(wrong))
