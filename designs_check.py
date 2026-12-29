"""Our own designs in Pedal Box against ngspice. The reference is each design's own simulation deck, not the file the plugin reads, so
a part that was carried over wrong shows. Run it as: python designs.py check [Name]"""
import json, os, sys, time
from multiprocessing import Pool
from math import log
from pathlib import Path
import numpy as np
import check
from check import esr, worst, feed, SPANS, SR, maker
from designs import DESIGNS, HERE, PCBSTUFF, folder, marks
sys.path.insert(0, str(PCBSTUFF/'Realtime-Model-v1')); import pedal as old   # its ngspice, because the designs start and use the same one

if os.environ.get('PEDAL_RENDER'): check.EXE = Path(os.environ['PEDAL_RENDER'])                 # another build of the engine
SECONDS = 2
# settings to compare, on top of the starting positions
TESTS = {'Argus': [{}, dict(Tone='Square', Gate=.5, Body=0, Sustain=1), dict(Tone='Sine', Input=.4, Sustain=.2, Body=1)],
         'Arkaim': [{}, {'Shift': '600 Hz', 'Notch': 1, 'Slope': .2, 'More': 1}, {'Shift': '710 Hz', 'Low cut': .6, 'Input': .5, 'More': .1}],
         'Percolator': [{}, dict(Sound='Chord'), dict(Gain=.3, Tilt=.9, Mid=.1, Sub=.2), dict(Sound='Chord', Gain=.6, Tilt=.2, Mid=.8, Boost=.3, Level=.3),
                        dict(Transistor='Silicon'), dict(Transistor='Silicon', Sound='Chord'), dict(Transistor='Silicon', Gain=.3, Tilt=.9, Mid=.1, Sub=.2)],
         'Hyper Fuzz': [{}, dict(Octave='Off', Gain=1, Blend=1), dict(Gain=.1, Blend=0, Treble=.9, Bass=.8)],
         'Muff-TS': [{}, {'Blend': 1, 'TS drive': 1, 'Sustain': .3, 'TS tone': .8}, {'Blend': 0, 'Sustain': 1, 'Tone': .2}, dict(Gate=.4), dict(Gate=1, Blend=0, Sustain=1), {'Gate mod': 'Off'}, {'Gate mod': 'Off', 'Gate': 1, 'Blend': 0, 'Sustain': 1}],
         'Clean Boost': [{}, dict(Level=1)]}

def settings(name, k):
    """Every control's position, 0 to 1 or the position's name."""
    d = DESIGNS[name]; s = {n.strip('"'): v for n, _, _, _, v in d['knobs']}
    if 'switch' in d: s[d['switch'][0].strip('"')] = d['switch'][3]
    if 'swap' in d: s[d['swap'][0]] = d['swap'][3]
    assert set(k) <= set(s), k; return s | k

# The engine and each design draw their own audio curve. The reference is turned to where its pot has the same resistance.
def slope(x): f = maker(x); return f/.3 if f < .15 else .5+(f-.15)/1.7        # Argus, Arkaim, Percolator: 15 % at noon
def exponent(x): return log(80*maker(x)+1)/log(81)                            # Muff-TS, Clean Boost
def back(g): return lambda x: 1-g(1-x)                                        # reverse audio

def deck(name, k):
    """The design's own deck at these positions, with the input as ngspice's external source."""
    s = settings(name, k); cwd = Path.cwd(); src = 'DC 0 EXTERNAL'
    sys.path[:0] = [str(PCBSTUFF/p) for p in {'Argus': ('Argus-v1/build-r1', 'Argus-v1'), 'Arkaim': ('Arkaim-Megalith-v1',), 'Percolator': ('Percolator-v1/build-r1', 'Percolator-References-v1'),
                                          'Hyper Fuzz': ('Hyper-Fuzz-v1/build-r1',), 'Muff-TS': ('muff-ts-r1',), 'Clean Boost': ('clean-boost-r2',)}[name]]
    sys.modules.pop('circuit', None)                                          # the Silicon Bender's, loaded by pedal
    if name == 'Argus':
        import simulate, argus
        d = argus.circuit(**simulate.gated(s['Gate']), tone=s['Tone'].lower(), INPUT=slope(s['Input']), BODY=back(slope)(s['Body']), SUSTAIN=back(slope)(s['Sustain']), OUTPUT=slope(s['Output']), gain='typ')+argus.drive(src, 'buffer')
    elif name == 'Arkaim':
        import arkaim
        d = arkaim.circuit(board='Arkaim-Megalith-v1/build-r1', INPUT=back(slope)(s['Input']), CUT=slope(s['Low cut']), SLOPE=slope(s['Slope']), NOTCH=slope(s['Notch']), MORE=s['More'], OUTPUT=s['Output'], shift={'600 Hz': 22, '1060 Hz': 0, '710 Hz': 12}[s['Shift']], gain='typ')+arkaim.drive(src, 'buffer')
    elif name == 'Percolator':
        import simulate
        d = simulate.deck(chord=s['Sound'] == 'Chord', GAIN=back(slope)(s['Gain']), VOLUME=slope(s['Volume']), TILT=s['Tilt'], MID=s['Mid'], BOOST=s['Boost'], SUB=s['Sub'], LEVEL=s['Level'], q1={'Germanium': '48.8/98uA', 'Silicon': 'Si 200'}[s['Transistor']])
        d = [' '.join({'OUT': 'VOL_W', 'TOUT': 'OUT'}.get(w, w) for w in l.split()).replace('V(OUT)', 'V(VOL_W)').replace('V(TOUT)', 'V(OUT)').replace('TNOM=25', 'TNOM=27') for l in d]+[f'Vs src 0 {src}', 'Rsrc src IN 1k', 'Rload OUT 0 1Meg']
    elif name == 'Hyper Fuzz':
        import simulate
        d = simulate.new('0', GAIN=maker(s['Gain'])**.5, LEVEL=maker(s['Level'])**.5, BLEND=s['Blend'], TREBLE=s['Treble'], BASS=s['Bass'], OCTAVE=int(s['Octave'] == 'On'))
        d = ['* '+name]+[{'Bin': f'Vs src 0 {src}', 'Rs': 'Rs src IN 1k'}.get(l.split()[0], l) for l in d if not l.startswith('Cload')]
        d.append('.nodeset '+' '.join(f'V(xu{n}.x)=0' for n in (11, 17, 21, 27)))      # else ngspice starts with the op-amps stuck at a rail, and takes a second to come back
    elif name == 'Muff-TS':
        import circuit
        d = circuit.net(dict(RV3=exponent(s['Volume']), RV2=s['Tone'], RV1=exponent(s['Sustain']), RV4=s['TS tone'], RV5=s['Blend'], RV6=s['TS drive'], RV7=s['TS level'], RV8=s['Gate']), gate=s['Gate mod'] == 'On', src=1e3).splitlines()
        d = [f'Vg G 0 {src}' if l.startswith('Vg ') else l for l in d]
    else:
        import circuit
        d = circuit.net(level=exponent(s['Level']), src=1e3); d = (d.splitlines() if isinstance(d, str) else d)
        d = [f'Vg SG 0 {src}' if l.startswith('Vg ') else l for l in d]
    if old.spice.lib is not None: old.spice.lib.ngSpice_Init_Sync(old._feed, None, None, None, None)   # the design has started ngspice itself
    os.chdir(cwd); d = [q for l in d for q in l.splitlines()]
    return [l for l in d if l.split() and l.split()[0].lower() not in ('.op', '.end', '.tran', '.options', '.temp', '.ac')]+['.options reltol=.001 method=trap gmin=1e-12']

def signal(): return feed(SPANS[check.SPAN])[:int(SECONDS*SR)]
def truth(a):
    name, k = a; f = marks((folder(name)/'pedal.txt').read_text(encoding='utf-8'))
    key = f"design_{folder(name).name}_{f['circuit']}_{'_'.join(f'{n}{v}' for n, v in k.items())}".replace(' ', '-')
    for tight, more in ((1e-4, ''), (1e-3, '_loose')):                        # ngspice gives up on a few settings at the tighter tolerance
        try: return old.cached(key+more, signal(), {}, deck=deck(name, k), step=2.5e-6, reltol=tight)
        except Exception as q: failed = repr(q)[:600]
    return failed

def main(names):
    jobs = [(n, k) for n in names for k in TESTS[n]]; u = signal(); f = HERE/'results/designs.json'; out = json.loads(f.read_text()) if f.exists() else {}
    with Pool(7, maxtasksperchild=1) as ex: refs = ex.map(truth, jobs, 1)      # a fresh process each: the designs have modules of the same name
    for n in names: out[folder(n).name] = {}
    for (n, k), ref in zip(jobs, refs):
        d = DESIGNS[n]; what = ', '.join(f'{a} {b}' for a, b in k.items()) or 'starting positions'
        if isinstance(ref, str): print(f'{n:12s} {what}: ngspice failed: {ref}'); continue
        q = {a: list(d['swap'][5] if a == d.get('swap', [None])[0] else d['switch'][4]).index(b) if isinstance(b, str) else b for a, b in settings(n, k).items()}
        runs = [check.play(folder(n)/'pedal.txt', u, f'design{os.getpid()}', **q) for _ in range(3)]; y, s = min(runs, key=lambda r: r[1]['load']); y0, took = ref;   # load: the run least disturbed by other programs
        loud = lambda v: 20*np.log10(np.std(v[SR//3:])+1e-12)
        r = dict(commit=marks((folder(n)/'pedal.txt').read_text(encoding='utf-8'))['commit'], esr=esr(y0, y), band=worst(y0, y), level=loud(y)-loud(u), load=s['load'], stuck=s['stuck'], iterations=s['iterations'], junctions=s['junctions'], ngspice_load=took/SECONDS)
        out[folder(n).name][what] = r
        print(f"{n:12s} {what[:62]:62s} error {100*r['esr']:7.3f} %  worst band {r['band']:5.2f} dB  peak {abs(y).max():5.2f} V (ngspice {abs(y0).max():5.2f})  level {r['level']:+5.1f} dB  load {100*s['load']:4.1f} %  stuck {s['stuck']}")
    f.write_text(json.dumps(out, indent=1))
