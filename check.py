"""Checks the engine against ngspice and against itself. Usage: python check.py idle|grid|devices|opamps|tubes|knobs|rates"""
import json, re, subprocess, sys, time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent; ROOT = HERE.parent; OUT = ROOT/'tmp/pedal-box'; EXE = OUT/'render.exe'
sys.path.insert(0, str(ROOT/'Realtime-Model-v1'))
import pedal as old
from pedal import esr, thirds, mt, SR
from measure import feed, SPANS, worst

BENDER, BOARD = HERE/'pedals/Silicon Bender/pedal.txt', HERE/'pedals/Silicon Bender breadboard/pedal.txt'

def play(file, u, name='x', rate=SR, extra=(), **knobs):
    """Output volts and the program's numbers; the delay of the oversampling is taken out."""
    OUT.mkdir(parents=True, exist_ok=True); a, b = OUT/f'{name}.in', OUT/f'{name}.out'; np.append(u, np.full(32, u[-1])).astype(float).tofile(a)
    r = subprocess.run([str(EXE), str(file), str(a), str(b), str(rate), *(f'{k}={v}' for k, v in knobs.items()), *extra], capture_output=True, text=True)
    if r.returncode: raise RuntimeError(r.stderr)
    s = json.loads(r.stdout.replace('nan', 'NaN')); y = np.fromfile(b); a.unlink(); b.unlink()
    return y[s['latency']:][:len(u)], s

def rest(file, **knobs): return play(file, np.zeros(64), 'rest', extra=['rest'], **knobs)[1]['rest']

def idle():
    """Supply current of the parts that each mode leaves out, worked out with every part connected."""
    text = BENDER.read_text(); sections = re.split(r'(?m)^\.only.*$', text)
    everything = '\n'.join(l for l in text.splitlines() if not l.startswith(('.only', 'IDLE')))+'\nR43 VF BUF_M 100k\nR44 BUF_M 0 100k\nR45 BUF_B BUF_M 1Meg\nQ7 VF BUF_B BUF_E np\nR46 BUF_E 0 22k\n'
    f = OUT/'everything.txt'; OUT.mkdir(parents=True, exist_ok=True); f.write_text(everything); v = {'0': 0, **rest(f, Mode=2)}
    draw = lambda names: sum((v['VF']-v[b])/old.dk.num(q) for a, b, q in re.findall(r'(?m)^R\w+ (VF) (\w+) (\S+)$', '\n'.join(names)))
    mk1, boost, core = draw([sections[1]]), draw([sections[2]]), draw([sections[3]]); buf = v['BUF_M']/100e3+v['BUF_E']/22e3
    for mode, i in (('Mk I', boost+core+buf), ('Mk 1.5', mk1+boost+buf), ('Mk II', mk1+buf)): print(f'{mode}: {1e3*i:.4f} mA left out')
    print('supply', v['VF'])

MODES = ['I', '1.5', 'II']; SETTINGS = {'noon': dict(attack=.5, bias=.5), 'low': dict(attack=0, bias=0), 'full': dict(attack=1, bias=1), 'mixed': dict(attack=.3, bias=.7, inp=.5, tone=.4, level=.6)}
SPAN = 'second chord'

def taper(x): a = (.88/.12)**2; return (a**x-1)/(a-1)                     # the engine's A taper

def truth(a):
    """ngspice's answer for one mode and setting, or for the breadboard. Kept on disk."""
    kind, name, k = a; real = {**k, **{q: taper(k[q]) for q in ('tone', 'level') if q in k}}; u = feed(SPANS[SPAN])
    deck = mt.deck(('neon', kind, real))[0] if kind != 'board' else old.lines(real, 'link')
    return old.cached(f'box_{kind}_{name}', u, real, deck=deck, step=2e-6, reltol=1e-4)

def grid():
    jobs = [(m, n, k) for m in MODES for n, k in SETTINGS.items()]+[('board', n, SETTINGS[n]) for n in ('noon', 'low', 'full')]; u = feed(SPANS[SPAN]); out = {}
    with ProcessPoolExecutor(10) as ex: refs = list(ex.map(truth, jobs))
    for (m, n, k), (y0, took) in zip(jobs, refs):
        kn = dict(Attack=k['attack'], Bias=k['bias'], Level=k.get('level', 1))
        if m != 'board': kn |= dict(Mode=MODES.index(m), Input=k.get('inp', 1), Tone=k.get('tone', 1))
        y, s = play(BOARD if m == 'board' else BENDER, u, 'grid', **kn); r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'])
        out[f'{m}, {n}'] = r; print(f"{m:6s} {n:6s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  stuck {s['stuck']}, {s['junctions']} junctions")
    save('grid', out)

def deck(file, **knobs):
    """The same pedal file as an ngspice deck. A triode becomes two B sources."""
    raw = [re.findall(r'"[^"]*"|[^\s(),]+', l.split(';')[0]) for l in Path(file).read_text().splitlines() if l.strip() and l[0] != '*']; un = lambda q: q.strip('"')
    out, models, value, only = ['* '+Path(file).stem, '.options method=trap'], {}, {}, None
    for w in raw:
        k = w[0].lower()
        if k == '.knob': value[w[1]] = float(w[4])
        elif k == '.switch': value[w[1]] = [un(q) for q in w[5:]].index(un(w[4])); value[w[1]+'?'] = [un(q) for q in w[5:]]
        elif k == '.model': models[w[1]] = (w[2].upper(), w[3:])
    value |= knobs; at = lambda c, names: value[c+'?'][int(value[c])] in [un(q) for q in names]
    for w in raw:
        k, n = w[0][0].upper(), w[0]
        if w[0].lower() == '.only': only = at(w[1], w[2:])
        elif w[0].lower() == '.always': only = None
        elif w[0].lower() == '.in': out.append(f'VS {w[1]} 0 DC 0 EXTERNAL')
        elif w[0].lower() == '.out': name = w[1]
        elif k == '.' or only is False: pass
        elif k == 'P':
            r, x = old.dk.num(w[4]), value[w[6]]; x = {'B': x, 'A': taper(x), 'C': 1-taper(1-x)}[w[5].upper()]
            out += [f'R{n}{e} {a} {b} {max(r*q, .02):.9g}' for e, a, b, q in (('a', w[1], w[2], x), ('b', w[2], w[3], 1-x)) if a != b]
        elif k == 'S':
            if at(w[3], w[4:]): out.append(f'R{n} {w[1]} {w[2]} .001')
        elif k == 'T':
            m = dict(q.lower().split('=') for q in models[w[4]][1]); g = lambda q, d: old.dk.num(m.get(q, str(d))); mu, ex, kg, kp, kvb, gg, cg, xg = (g(*q) for q in (('mu', 100), ('ex', 1.4), ('kg1', 1060), ('kp', 600), ('kvb', 300), ('gg', 6e-4), ('cg', 10), ('xg', 1.3)))
            P, G, K = f'V({w[1]},{w[3]})', f'V({w[2]},{w[3]})', w[3]
            out += [f'BE{n} e{n} 0 V=max({P},0)/{kp}*ln(1+exp(min({kp}*(1/{mu}+{G}/sqrt({kvb}+max({P},0)^2)),200)))', f'B{n} {w[1]} {K} I=2/{kg}*pwr(V(e{n}),{ex})', f'BG{n} {w[2]} {K} I={gg}*pwr(ln(1+exp(min({cg}*{G},200)))/{cg},{xg})',
                    *(f'C{n}{q} {a} {b} {m[q]}' for q, a, b in (('cgk', w[2], K), ('cgp', w[2], w[1]), ('cpk', w[1], K)) if q in m)]
        else: out.append(' '.join(w))
    return out+[f'.model {a} {t}({" ".join(q)})' for a, (t, q) in models.items() if t != 'TRIODE']+([] if name == 'OUT' else [f'EOUT OUT 0 {name} 0 1'])

TESTS = {'jfet': [dict(Gain=1), dict(Gain=.4)], 'tube': [dict(Gain=1), dict(Gain=.5)], 'pnp': [dict(Boost=1)], 'diodes': [dict(Sustain=1), dict(Sustain=.4)]}

def device_truth(a):
    n, k = a; u = feed(SPANS[SPAN]); return old.cached('box_'+n+'_'+'_'.join(map(str, k.values())), u, {}, deck=deck(HERE/f'tests/{n}.txt', **k), step=2e-6, reltol=1e-4)

def devices():
    """JFET, triode, PNP and diode circuits against ngspice with the same equations."""
    jobs = [(n, k) for n, l in TESTS.items() for k in l]; u = feed(SPANS[SPAN]); out = {}
    with ProcessPoolExecutor(7) as ex: refs = list(ex.map(device_truth, jobs))
    for (n, k), (y0, took) in zip(jobs, refs):
        y, s = play(HERE/f'tests/{n}.txt', u, 'dev', **k); r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); out[f'{n}, {list(k.values())[0]}'] = r
        print(f"{n:7s} {str(k):16s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  {s['iterations']:.2f} iterations, worst {s['worst']}, stuck {s['stuck']}, {s['junctions']} junctions")
    save('devices', out)

SOFT = '(({0})>40?({0}):ln(1+exp(min({0},40))))'
TUBES = {'dztriode': dict(g=2.242e-3, mu=103.2, gamma=1.26, c=3.4, gg=6.177e-4, xi=1.314, cg=9.901, ig0=8.025e-8), 'cltriode': dict(mu=100, k=1.73e-6), 'pentode': dict(mu=10.7, ex=1.31, kg1=1672, kg2=4500, kp=41.16, kvb=12.7, rgk=2e4, vg=13, kn=3)}

def tube(w, models):
    """robine-spice's tubes, which ngspice does not have, as B sources with the same formulas."""
    n = w[0]; kind, q = models[w[-1].lower()]; m = {**TUBES[kind], **q}; f = lambda t, **k: t.format(**{a: repr(float(b)) for a, b in m.items()}, **k); K = w[-2]; P, G = f'V({w[1]},{K})', f'V({w[2]},{K})'
    if kind == 'cltriode': return [f'B{n}p {w[1]} {K} I='+f('{k}*pwr(max({mu}*{G}+{P},0),1.5)', P=P, G=G)]
    if kind == 'dztriode': return [f'B{n}c {w[1]} {K} I='+f('{g}*pwr({s}/{c},{gamma})', s=SOFT.format(f('({c}*({P}/{mu}+{G}))', P=P, G=G))), f'B{n}g {w[2]} {K} I=V(g{n})', f'B{n}p {K} {w[1]} I=V(g{n})', f'B{n}i g{n} 0 V='+f('{gg}*pwr({s}/{cg},{xi})+{ig0}', s=SOFT.format(f('({cg}*{G})', G=G)))]
    S = f'V({w[3]},{K})'; arg = f('({kp}*(1/{mu}+{G}/max({S},1e-3)))', G=G, S=S)
    return [f'B{n}g {w[2]} {K} I='+f('{G}<{vg}-{kn}?0:({G}>{vg}+{kn}?({G}-{vg})/{rgk}:pwr({G}-{vg}+{kn},2)/(4*{kn}*{rgk}))', G=G), f'B{n}s {w[3]} {K} I='+f('pwr(max({S}/{mu}+{G},0),{ex})/{kg2}', S=S, G=G),
            f'B{n}e e{n} 0 V='+f('max({S},0)/{kp}*{s}', S=S, s=SOFT.format(arg)), f'B{n}p {w[1]} {K} I='+f('2*pwr(V(e{n}),{ex})/{kg1}*atan(max({P},0)/{kvb})', n=n, P=P)]

def native(cir, **knobs):
    """A robine-spice netlist as an ngspice deck: subcircuits and controlled sources go in as they are, only the pots, the tubes and the input change."""
    raw = [l.split(';')[0].strip() for l in re.sub(r'\n\+', ' ', Path(cir).read_text(encoding='utf-8')).splitlines()[1:]]; raw = [l for l in raw if l and l[0] != '*']
    inp = next(l.split()[1] for l in raw if l.lower().startswith('.input')); out = next(l.split()[1:] for l in raw if l.lower().startswith('.output')); d = ['* '+Path(cir).stem, '.options method=trap']
    knobs = {k.lower(): v for k, v in knobs.items()}; two = lambda x: .2*x if x < .5 else 1.8*x-.8; seen = set()
    models = {}
    for l in raw:
        if q := re.match(r'(?i)\.model\s+(\S+)\s+(\w+triode|pentode)\s*\((.*)\)', l): models[q[1].lower()] = q[2].lower(), {a.lower(): old.dk.num(b) for a, b in (e.split('=') for e in q[3].split())}
    for l in raw:
        w = l.split()
        if w[0].lower() in ('.input', '.output') or (w[0].lower() == '.model' and w[1].lower() in models): continue
        if w[0].lower() == inp.lower(): d.append(f'VS {w[1]} {w[2]} DC 0 EXTERNAL')
        elif w[0][0] in 'Pp':
            q = dict(e.lower().split('=') for e in w[5:]); name = q.get('gang', w[0][1:].lower()); seen.add(name); x = knobs.get(name, float(q.get('pos', .5))); x = {'l': x, 'b': x, 'a': two(x), 'c': 1-two(1-x)}[{'log': 'a', 'audio': 'a', 'antilog': 'c', 'revlog': 'c'}.get(q.get('taper', 'lin'), q.get('taper', 'lin')[0])]
            d += [f'R{w[0]}{e} {a} {b} {max(old.dk.num(w[4])*r, .02):.9g}' for e, a, b, r in (('a', w[3], w[2], x), ('b', w[2], w[1], 1-x)) if a != b]
        elif w[0][0] in 'Uu': d += tube(w, models)
        elif w[0][0] in 'Ll': d += [f'R{w[0]}s {w[1]} {w[0]}_s .001', f'{w[0]} {w[0]}_s {w[2]} {w[3]}']   # ngspice finds no resting point when a coil sits straight across an ideal transformer
        else: d.append(l)
    assert set(knobs) <= seen, (knobs, seen)
    return d+([] if [o.lower() for o in out] == ['out'] else [f'EOUT OUT 0 {out[0]} {out[1] if len(out) > 1 else 0} 1'])

OPAMPS = {'Tube Screamer TS9': [dict(), dict(Drive=1, Tone=.8)], 'Boss SD-1': [dict(), dict(Drive=1)], 'Pro Co Rat': [dict(), dict(Distortion=1, Tone=.8)], 'Klon Centaur': [dict(), dict(Gain=1), dict(Gain=.1, Treble=.8)],
          'MXR Distortion+': [dict(), dict(Drive=1)], 'Marshall Blues Breaker': [dict(), dict(Drive=1)], 'MXR Phase 90': [dict()], 'Orange Squeezer': [dict(), dict(R5=.2)]}

netlist = lambda n: next((HERE/'pedals'/n).glob('*.cir'))

def opamp_truth(a):
    n, k = a; u = feed(SPANS[SPAN]); f = netlist(n); d = native(f, **k)
    if n == 'MXR Phase 90': d[1] = '.options method=gear'                # with trap ngspice stops at 0.8 s, when the sweep turns around: timestep too small
    return old.cached('box_op_'+f.stem+'_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, {}, deck=d, step=2e-6, reltol=1e-4)

def opamps():
    """The op-amp pedals from robine-spice's files against ngspice reading the same files."""
    jobs = [(n, k) for n, l in OPAMPS.items() for k in l]; u = feed(SPANS[SPAN]); out = {}
    with ProcessPoolExecutor(7) as ex: refs = list(ex.map(opamp_truth, jobs))
    for (n, k), (y0, took) in zip(jobs, refs):
        y, s = play(netlist(n), u, 'op', **k); r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); out[f'{n}, {k or "start"}'] = r
        print(f"{n:22s} {str(k or 'start'):32s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  {s['iterations']:.2f} iterations, worst {s['worst']}, stuck {s['stuck']}, {s['junctions']} junctions")
    save('opamps', out)

TUBED = {'Dunlop Cry Baby': [dict(), dict(Filter=0), dict(Filter=1)], 'Fulltone OCD': [dict(), dict(Drive=1, Tone=.9)], 'MOSFET Overdrive': [dict(), dict(Gain=1)], 'Bassman Preamp': [dict(), dict(Volume=1, Treble=.8, Bass=.2)],
         'JCM800 Preamp': [dict(), dict(Gain=1, Treble=.8), dict(Gain=.2, Bass1=.9)], 'JCM2000 Preamp': [dict(), dict(Gain=1, Middle=.1)], 'Rockerverb Preamp': [dict(), dict(Gain=1, Treble=.8)],
         'Fender 5E3': [dict(), dict(Volume=1), dict(Volume=.2, Tone=.3)], 'Dumble ODS': [dict(), dict(Channel=1, Drive=.8, ODLevel=.4), dict(Volume=.9, CleanMaster=.8, Presence=1)], 'Vox AC30': [dict(), dict(Volume=1, Cut=.9), dict(Volume=.2)], 'Marshall JCM800': [dict(), dict(Gain=1, Presence=1), dict(Master=.2)]}

def tube_feed(n):                                                            # whole amps take ngspice over a minute for each second, so they play the chord alone
    u = feed(SPANS[SPAN]); return u[int(1.1*SR):int(1.9*SR)] if n in ('Fender 5E3', 'Dumble ODS', 'Vox AC30', 'Marshall JCM800') else u[SR:2*SR]

SHUNT = [('Marshall JCM800', 0), ('Marshall JCM800', 1), ('Marshall JCM800', 2), ('Fender 5E3', 2), ('Dumble ODS', 1), ('Dumble ODS', 2), ('Vox AC30', 1)]   # here ngspice stops (timestep too small) without 0.1 pF from each node to ground

def tube_truth(a):
    n, k = a; f = netlist(n); d = native(f, **k)
    if (n, TUBED[n].index(k)) in SHUNT: d[1] = '.options reltol=.001 method=trap cshunt=1e-13'
    return old.cached('box_tube_'+f.stem+'_'+'_'.join(f'{q}{v}' for q, v in k.items()), tube_feed(n), {}, deck=d, step=2e-6, reltol=1e-4)

def tubes():
    """The pedals and amps with tubes, MOSFETs and coils from robine-spice's files against ngspice reading the same files. About three minutes the first time."""
    jobs = [(n, k) for n, l in TUBED.items() for k in l]; out = {}
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(tube_truth, jobs[::-1]))[::-1]
    for (n, k), (y0, took) in zip(jobs, refs):
        u = tube_feed(n); y, s = play(netlist(n), u, 'tube', **k)
        r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); out[f'{n}, {k or "start"}'] = r
        print(f"{n:18s} {str(k or 'start'):48s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  {s['iterations']:.2f} iterations, worst {s['worst']}, stuck {s['stuck']}, {s['junctions']} junctions")
    save('tubes', out)

def knobs():
    """A knob turned from 0 to 1 over 3 s. Around three moments the sound must be that of the same knob standing still there."""
    u = feed(SPANS[SPAN]); n = len(u); out = {}; w = int(.02*SR)
    for knob in ('Attack', 'Bias', 'Tone', 'Level', 'Input'):
        y, s = play(BENDER, u, 'move', extra=[f'move={knob}:0:1']); r = []
        for at in (.3, .55, .8):
            c = int(at*n); still, _ = play(BENDER, u, 'move', **{knob: at}); a, b = still[c-w:c+w], y[c-w:c+w]; r.append(float(((a-b)**2).sum()/(a**2).sum()))
        out[knob] = dict(esr=r, stuck=s['stuck'], knob_us=s['knob_us'], load=s['load'])
        print(f"{knob:7s} moving against still, ESR {' '.join(f'{x:.1e}' for x in r)}  stuck {s['stuck']}  one move {s['knob_us']:.1f} us")
    save('knobs', out)

def rates():
    """The same three seconds at other sample rates, brought back to 48 kHz and compared below 16 kHz."""
    from scipy.signal import resample, firwin, fftconvolve
    u = feed(SPANS[SPAN]); u = u[:len(u)//480*480]*np.minimum(1, np.minimum(np.arange(len(u)//480*480), np.arange(len(u)//480*480)[::-1])/480); f = firwin(801, 16000, fs=SR); low = lambda q: fftconvolve(q, f, 'same')[4800:-4800]; y0, s0 = play(BENDER, u, 'rate'); out = {}
    for rate in (44100, 88200, 96000, 192000):
        y, s = play(BENDER, resample(u, len(u)*rate//SR), 'rate', rate); r = esr(low(y0), low(resample(y, len(u)))); out[rate] = dict(esr=r, load=s['load'], over=s['over'], latency=s['latency'], stuck=s['stuck'])
        print(f"{rate:6d} Hz  oversampling {s['over']}  ESR against 48 kHz {r:.1e}  load {100*s['load']:.1f} %  delay {s['latency']} samples  stuck {s['stuck']}")
    save('rates', out)

def save(name, x): (HERE/'results').mkdir(exist_ok=True); (HERE/'results'/f'{name}.json').write_text(json.dumps(x, indent=1))

if __name__ == '__main__': globals()[sys.argv[1]]()
