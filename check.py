"""Checks the engine against ngspice and against itself. Usage: python check.py idle|grid|devices|opamps|tubes|delays|coils|chips|jazz|vibe|mutron|porpoise|insurgent|dream|logic|knobs|rates|pickup|live|loud"""
import hashlib, json, re, subprocess, sys, time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path
import numpy as np
from build import HERE, OUT, PCBSTUFF, where

EXE = OUT/'render.exe'
sys.path.insert(0, str(PCBSTUFF/'Realtime-Model-v1'))
import pedal as old
from pedal import esr, thirds, mt, SR
from measure import feed, SPANS, worst

BENDER, BOARD = where('Silicon Bender')/'pedal.txt', where('Silicon Bender breadboard')/'pedal.txt'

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
def maker(x): return np.interp(x, [.05, .178, .22, .6, .644, .681, .71, .9, .92, .95], [0, .022, .035, .225, .271, .323, .38, .95, .98, 1])   # and its 15A

def truth(a):
    """ngspice's answer for one mode and setting, or for the breadboard. Kept on disk."""
    kind, name, k = a; real = {**k, **{q: maker(k[q]) for q in ('tone', 'level') if q in k}}; u = feed(SPANS[SPAN])
    deck = mt.deck(('neon', kind, real))[0] if kind != 'board' else old.lines(real, 'link')
    return old.cached(f'box_{kind}_{name}_15', u, real, deck=deck, step=2e-6, reltol=1e-4)

def grid():
    jobs = [(m, n, k) for m in MODES for n, k in SETTINGS.items()]+[('board', n, SETTINGS[n]) for n in ('noon', 'low', 'full')]; u = feed(SPANS[SPAN]); out = {}
    with ProcessPoolExecutor(10) as ex: refs = list(ex.map(truth, jobs))
    for (m, n, k), (y0, took) in zip(jobs, refs):
        kn = dict(Attack=k['attack'], Bias=k['bias'], Level=k.get('level', 1))
        if m != 'board': kn |= dict(Mode=MODES.index(m), Input=k.get('inp', 1), Tone=k.get('tone', 1))
        y, s = play(BOARD if m == 'board' else BENDER, u, 'grid', **kn); r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'])
        out[f'{m}, {n}'] = r; print(f"{m:6s} {n:6s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  stuck {s['stuck']}, {s['junctions']} junctions")
    save('grid', out)

def line(w, seconds):
    """An ideal delay line for ngspice: a transmission line between matched ends."""
    n = w[0]; return [f'E{n}i {n}i 0 {w[3]} {w[4]} 2', f'R{n}i {n}i {n}a 1k', f'T{n} {n}a 0 {n}b 0 Z0=1k TD={seconds:.12g}', f'R{n}b {n}b 0 1k', f'E{n}o {w[1]} {w[2]} {n}b 0 1']

def buckets(w, stages, seconds, step):
    """A bucket brigade bucket by bucket: every stage a switch, a capacitor and a follower, the odd ones on one clock and the even ones on its opposite."""
    n = w[0]; T = 2*seconds/stages; out = [f'V{n}{p} {n}k{p} 0 PULSE(0 1 {T*(1-p/2)-T/2-step:.12g} 1n 1n {T/2-2e-8:.12g} {T:.12g})' for p in (0, 1)]+[f'.model {n}s SW(VT=.5 VH=0 RON=100 ROFF=1e12)', f'E{n}0 {n}f0 0 {w[3]} {w[4]} 1']
    for k in range(1, stages+3): out += [f'S{n}{k} {n}f{k-1} {n}c{k} {n}k{(k+1)%2} 0 {n}s', f'C{n}{k} {n}c{k} 0 100p', f'E{n}{k} {n}f{k} 0 {n}c{k} 0 1']
    return out+[f'E{n}o {w[1]} {w[2]} {n}f{stages+2} 0 1']

def cell(w, models):
    """The light-emitting diode and photocells of a VTL5C3 with the engine's equations; conductances in microsiemens."""
    n = w[0]; I = f'max(I(V{n}),1e-12)'; loss = lambda g: f'({g}*{g}*1.18e-2/(1+1.18e7*.0024*1e-6*{g}))'
    out = [f'V{n} {n}a {n}k 0', f'D{n} {w[1]} {n}a {n}d', f'R{n}s {n}k {w[2]} 1e-3', f'.model {n}d D(IS=1.5e-28 N=1)']; m = {a.lower(): float(b) for a, b in (q.split('=') for q in models[w[-1]][1])}
    for k in range(1, len(w)//2-1):
        a, b, q, s = w[2*k+1], w[2*k+2], n if k == 1 else f'{n}{k}', m.get(f's{k}', 1)
        out += [f'B{q}s {q}s 0 V=.1+{s*1e6:.12g}/({m.get("ra", 17740):g}*pwr({I}*1e3,-1.673)+{m.get("rb", 12540):g}*pwr({I}*1e3,-.723))'.replace('+1000000/', '+1e6/'),
                f'C{q}l {q}l 0 1u', f'B{q}l 0 {q}l I=1e-6/.00165*({loss(f"V({q}s)")}-V({q}l))', f'C{q}g {q}g 0 1u', f'R{q}g {q}g 0 1e10', f'B{q}g 0 {q}g I=1e-3*(V({q}l)-{loss(f"V({q}g)")})', f'B{q}c {a} {b} I=V({a},{b})*V({q}g)*1e-6']
    return out

def lamp(w, models):
    """A filament and its photocells with the engine's equations: the temperature, 1 at the rating, is the voltage of a capacitor. Conductances in microsiemens."""
    n = w[0]; m = {a.lower(): old.dk.num(b) for a, b in (q.split('=') for q in models[w[-1]][1])}; g = lambda q, d: m.get(q, d); V, I, T = g('volts', 28), g('amps', .04), g('temp', 2200); R = V/I; W = V*I; r = 300/T; X = f'max(V({n}t),{.99*r:.12g})'; P = f'V({w[1]},{w[2]})'
    power = np.log(R/g('cold', R/6.5))/np.log(T/300); c = g('lead', .1); C = T*g('heat', 2.6e-5*W/1.12*(I/.04)**(2/3)); rise, tau, lag = g('rise', 1.18e7), g('tau', .0024), g('lag', .00165); loss = lambda q: f'({q}*abs({q})*{rise*1e-9:.12g}/(1+{rise*tau*1e-6:.12g}*abs({q})))'   # abs: a conductance below zero must not count as an answer too
    out = [f'B{n} {w[1]} {w[2]} I={P}*pwr({X},{-power:.12g})/{R:.12g}', f'C{n}t {n}t 0 {C:.12g}', f'B{n}t 0 {n}t I={P}*{P}*pwr({X},{-power:.12g})/{R:.12g}-{W:.12g}*({1-c:g}*({X}*{X}*{X}*{X}-{r**4:.12g})+{c:g}*({X}-{r:.12g}))', f'.nodeset V({n}t)={(.25+r**4)**.25:.12g}']; dark = 1e6/g('dark', 1e7)
    for k in range(1, len(w)//2-1):
        a, b, q = w[2*k+1], w[2*k+2], f'{n}{k}'; lit = 1e6*g(f's{k}', 1)/g('ohms', 5000); boost = g('gamma', .7)*23980/T; start = dark+lit*np.exp(boost*(1-1/.71)); out += [f'B{q}s {q}s 0 V={dark:.12g}+{lit:.12g}*exp({boost:.12g}*(1-1/{X}))',
            f'C{q}l {q}l 0 1u', f'B{q}l 0 {q}l I={1e-6/lag:.12g}*({loss(f"V({q}s)")}-V({q}l))', f'C{q}g {q}g 0 1u', f'R{q}g {q}g 0 1e10', f'B{q}g 0 {q}g I=1e-3*(V({q}l)-{loss(f"V({q}g)")})', f'.nodeset V({q}s)={start:.12g} V({q}g)={start:.12g}', f'R{q}c {a} {b} {1e6/dark:.12g}', f'B{q}c {a} {b} I=V({a},{b})*(V({q}g)-{dark:.12g})*1e-6']
    return out

def ota(w, models):
    """An LM13700 with the engine's equations: junctions as diodes, the currents of the pair and its mirrors as B sources."""
    n = w[0]; m = {a.lower(): old.dk.num(b) for a, b in (q.split('=') for q in models[w[-1]][1])}; g = lambda q, d: m.get(q, d); IS = g('is', 4e-16); VT = 8.617333262e-5*300.15; two = f'.model {n}m D(IS={IS:g} N=2)'
    if len(w) == 5: b = 1/g('bb', 74)**2; return [f'B{n}b {w[1]} {w[2]} I={b:.12g}*I(V{n})', f'B{n}c {w[3]} {w[2]} I={1-b:.12g}*I(V{n})', f'E{n} {n}i 0 {w[1]} {w[2]} 1', f'V{n} {n}i {n}d 0', f'D{n} {n}d 0 {n}m area={b**-.25:.12g}', two, f'R{n} {w[1]} {w[2]} 2e10']
    out, plus, minus, bias, high, low = w[1:7]; h = .5/g('bf', 125); v = VT*np.log(5e-4/IS); A = f'I(V{n})'; O = f'I(V{n})*tanh(V({plus},{minus})/{2*VT:.12g})'
    return [f'V{n} {bias} {n}a 0', f'D{n} {n}a {low} {n}m', two, f'.model {n}n D(IS={IS:g} N=1)', f'B{n}h {high} {low} I=2*{A}', f'B{n}p {plus} {low} I={h:g}*{A}', f'B{n}q {minus} {low} I={h:g}*{A}', f'B{n}o {low} {out} I={O}', f'B{n}r {plus} {minus} I={h:g}*{O}',
            f'V{n}h {high} {n}h {v+g("high", .8):.12g}', f'D{n}h {out} {n}h {n}n', f'V{n}l {n}l {low} {v+g("low", .6):.12g}', f'D{n}l {n}l {out} {n}n', f'R{n}h {high} {out} 2e10', f'R{n}l {low} {out} 2e10', f'R{n}b {bias} {low} 2e10', *([f'{e}{n}{q} {w[7]} {to} {v}' for q, to in (('p', plus), ('q', minus)) for e, v in (('D', n+'n'), ('R', 2e10))] if len(w) == 9 else [])]

def nand(w, models):
    """A NAND gate with Schmitt trigger inputs: four switches with hysteresis between 0 and 1 V, and a source that stretches this to the supply."""
    n, out, a, b, high, low = w[:6]; m = {q.split('=')[0].lower(): float(q.split('=')[1]) for q in models[w[-1]][1]}; vp, vn = m.get('vp', .59), m.get('vn', .39)
    return [f'B{n}{q} {n}{q} 0 V=V({p},{low})/V({high},{low})' for q, p in (('a', a), ('b', b))]+[f'S{n}{q}u {n}y {n}one 0 {n}{q} {n}up ON' for q in 'ab']+[f'S{n}ad {n}y {n}m {n}a 0 {n}dn OFF', f'S{n}bd {n}m 0 {n}b 0 {n}dn OFF', f'V{n} {n}one 0 1',
            f'.model {n}dn SW(VT={(vp+vn)/2:.6g} VH={(vp-vn)/2:.6g} RON=1 ROFF=1e9)', f'.model {n}up SW(VT={-(vp+vn)/2:.6g} VH={(vp-vn)/2:.6g} RON=1 ROFF=1e9)', f'B{n}o {out} {low} V=V({n}y)*V({high},{low})']

def core(w, coils, models):
    """Coils on a core that saturates: a perfect transformer behind each leakage, and a coil and a B source at the node that stands for the core.
    Hysteresis: a spring is a coil, dry friction a current limiter, and every pair in series sits across the magnetising coil."""
    n, names, k = w[0], [q for q in w[1:] if q[0] in 'lL'], old.dk.num(w[-2]); m = {a.lower(): old.dk.num(b) for a, b in (q.split('=') for q in models[w[-1]][1])}; first = coils[names[0]][2]
    knee = (m['flux'] if 'flux' in m else 2**.5*m['volts']/(2*np.pi*m['hertz']))/(abs(k)*first); out = [f'L{n}m {n}c {n}m {abs(k)*first:.12g}', f'V{n}m {n}m 0 0']   # counted in turns of the first coil
    for j, c in enumerate(names):
        a, b, L = coils[c]; r = (L/first)**.5*(-1 if k < 0 and j else 1); out += [f'V{c}s {a} {c}r 0', f'R{c}s {c}r {c}x .001', f'L{c}s {c}x {c}y {max(1-abs(k), 1e-9)*L:.12g}', f'E{c}s {c}y {b} {n}c 0 {r:.12g}', f'F{c}s 0 {n}c V{c}s {r:.12g}']
    s = f'(I(V{n}m)/{knee:.12g})'; p = m.get('power', 7)-1; h = m.get('hyst', 0); x = np.r_[0, np.geomspace(1e-3, 1, 16)]; y = h*x**(m.get('steinmetz', 1.6)-1)*(x > 0); e = -np.diff(np.r_[np.diff(y)/np.diff(x), 0])
    for j in range(16 if h else 0): out += [f'L{n}h{j} {n}c {n}h{j} {abs(k)*first/e[j]:.12g}', f'B{n}h{j} {n}h{j} 0 I={knee*e[j]*x[j+1]:.12g}*tanh(V({n}h{j})/{SLIP:g})', f'C{n}h{j} {n}h{j} 0 {STRAY:g}']
    return out+[f'B{n}m {n}c 0 I={knee:.12g}*{s}*(pwr(abs({s}),{p:g})/(1+{m.get("air", .001):g}*pwr(abs({s}),{p:g}))-{h:g})']
SLIP, STRAY = 3e-4, 2e-12   # volts at which ngspice's dry friction slips, and the farads without which it gives up. Pedal Box differs from it by 4e-5, 4e-6, 1e-7, 1e-8 at 40, 10, 2, .5 pF

def wave(w):
    """An oscillator that follows a current, as V1 a b SIN(…) BY=V2: a capacitor of 1 F counts its turns. A pulse must be high for half of them, and its edges are a little round."""
    n, x = w[0], [old.dk.num(q) for q in w[4:-1]]; sine = w[3].upper() == 'SIN'; turn = f'sin(6.283185307*V({n}p))'
    if not sine: assert abs(x[5]/x[6]-.5) < 1e-3
    return [f'B{n}p 0 {n}p I=abs(I({w[-1][3:]}))*{x[2] if sine else 1/x[6]:.12g}', f'C{n}p {n}p 0 1', f'.ic V({n}p)=0', f'B{n} {w[1]} {w[2]} V='+(f'{x[0]:.12g}+{x[1]:.12g}*{turn}' if sine else f'{(x[0]+x[1])/2:.12g}+{(x[1]-x[0])/2:.12g}*tanh(200*{turn})')]

def deck(file, **knobs):
    """The same pedal file as an ngspice deck. A triode becomes two B sources."""
    raw = [re.findall(r'"[^"]*"|[^\s(),]+', l.split(';')[0]) for l in Path(file).read_text().splitlines() if l.strip() and l[0] != '*']; un = lambda q: q.strip('"')
    out, models, value, only = ['* '+Path(file).stem, '.options method=trap'], {}, {}, None
    for w in raw:
        k = w[0].lower()
        if k == '.knob': value[un(w[1])] = float(w[4])
        elif k == '.dip': value[un(w[1])] = ['Off', 'On'].index(un(w[4])); value[un(w[1])+'?'] = ['Off', 'On']
        elif k == '.switch': value[un(w[1])] = [un(q) for q in w[5:]].index(un(w[4])); value[un(w[1])+'?'] = [un(q) for q in w[5:]]
        elif k == '.model': models[w[1]] = (w[2].upper(), w[3:])
    tubes = {a.lower(): (t.lower(), {b.split('=')[0].lower(): old.dk.num(b.split('=')[1]) for b in q}) for a, (t, q) in models.items() if t in ('DZTRIODE', 'CLTRIODE', 'PENTODE')}
    coils = {w[0]: (w[1], w[2], old.dk.num(w[3])) for w in raw if w[0][0] in 'lL'}; cored = {c for w in raw if w[0][0] in 'kK' and w[-1] in models for c in w[1:-2]}
    value |= knobs; at = lambda c, names: value[un(c)+'?'][int(value[un(c)])] in [un(q) for q in names]
    for w in raw:
        k, n = w[0][0].upper(), w[0]
        if w[0].lower() == '.only': only = at(w[1], w[2:])
        elif w[0].lower() == '.always': only = None
        elif w[0].lower() == '.in': out.append(f'VS {w[1]} 0 DC 0 EXTERNAL')
        elif w[0].lower() == '.out': name = w[1]
        elif w[0].lower() in ('.subckt', '.ends'): out.append(' '.join(w))
        elif k == '.' or only is False: pass
        elif k == 'V' and w[-1].upper().startswith('BY='): out += wave(w)
        elif k == 'V' and w[3].upper() == 'SIN':
            q = dict(e.lower().split('=') for e in w if '=' in e); a = [e for e in w[4:] if '=' not in e]; a[2] = f"{old.dk.num(q['min'])*(old.dk.num(q['max'])/old.dk.num(q['min']))**next(v for c, v in value.items() if c.lower() == q['gang']):.12g}" if 'gang' in q else a[2]; out.append(f"{n} {w[1]} {w[2]} SIN({' '.join(a)})")
        elif k == 'P':
            r, x = old.dk.num(w[4]), value[un(w[6])]; x = {'B': x, 'A': taper(x), 'C': 1-taper(1-x), '15A': maker(x), '15C': 1-maker(1-x)}[w[5].upper()]
            out += [f'R{n}{e} {a} {b} {max(r*q, .02):.9g}' for e, a, b, q in (('a', w[1], w[2], x), ('b', w[2], w[3], 1-x)) if a != b]
        elif k == 'S':
            if at(w[3], w[4:]): out.append(f'R{n} {w[1]} {w[2]} .001')
        elif k == 'T':
            m = dict(q.lower().split('=') for q in models[w[4]][1]); g = lambda q, d: old.dk.num(m.get(q, str(d))); mu, ex, kg, kp, kvb, gg, cg, xg = (g(*q) for q in (('mu', 100), ('ex', 1.4), ('kg1', 1060), ('kp', 600), ('kvb', 300), ('gg', 6e-4), ('cg', 10), ('xg', 1.3)))
            P, G, K = f'V({w[1]},{w[3]})', f'V({w[2]},{w[3]})', w[3]
            out += [f'BE{n} e{n} 0 V=max({P},0)/{kp}*ln(1+exp(min({kp}*(1/{mu}+{G}/sqrt({kvb}+max({P},0)^2)),200)))', f'B{n} {w[1]} {K} I=2/{kg}*pwr(V(e{n}),{ex})', f'BG{n} {w[2]} {K} I={gg}*pwr(ln(1+exp(min({cg}*{G},200)))/{cg},{xg})',
                    *(f'C{n}{q} {a} {b} {m[q]}' for q, a, b in (('cgk', w[2], K), ('cgp', w[2], w[1]), ('cpk', w[1], K)) if q in m)]
        elif k == 'U': out += tube(w, tubes)
        elif k == 'A' and w[5].lower().startswith('delay='): out += line(w, old.dk.num(w[5].split('=')[1]))
        elif k == 'A' and models[w[5]][0] == 'SPRING': out.append(f'V{n} {w[1]} {w[2]} 0')
        elif k == 'L' and tubes and n not in cored: out += [f'R{n}s {w[1]} {n}_s .001', f'{n} {n}_s {w[2]} {w[3]}']   # as in native()
        elif k == 'A': m, q = models[w[5]][1], old.dk.num(w[6].split('=')[1]); out += buckets(w, int(m[0].split('=')[1]), q, 1/(4*SR))
        elif k == 'O': out += lamp(w, models) if models[w[-1]][0] == 'LAMP' else cell(w, models)
        elif k == 'Y': out += ota(w, models)
        elif k == 'N' and models.get(w[-1], [0])[0] == 'NAND': out += nand(w, models)
        elif k == 'N': out.append(f'V{n} {w[1]} 0 0')                       # logic stands still: check.py logic has its own reference
        elif k == 'K': out += core(w, coils, models) if w[-1] in models else [f'{n}{a}{b} {w[a]} {w[b]} {w[-1]}' for a in range(1, len(w)-1) for b in range(1, a)]
        elif n in cored: pass
        else: out.append(' '.join(w))
    return out+[f'.model {a} {t}({" ".join(q)})' for a, (t, q) in models.items() if t not in ('TRIODE', 'DZTRIODE', 'CLTRIODE', 'PENTODE', 'BBD', 'SPRING', 'OPTO', 'LAMP', 'CORE', 'OTA', 'COUNTER', 'VCO', 'PHASE', 'NAND')]+([] if name == 'OUT' else [f'EOUT OUT 0 {name} 0 1'])

DIPS = [f'{g} {k}' for g in ('Input', 'Clip 1', 'Clip 2') for k in ('Input', 'Depth', 'Comp', 'Range', 'Gain')]+['Tone High R', 'Tone High C', 'Tone Depth', 'Tone Low R', 'Tone Low C']   # the Muffin Factory's
TESTS = {'jfet': [dict(Gain=1), dict(Gain=.4)], 'tube': [dict(Gain=1), dict(Gain=.5)], 'pnp': [dict(Boost=1)], 'diodes': [dict(Sustain=1), dict(Sustain=.4)], 'lm13700': [dict(Drive=1), dict(Drive=.6, Gain=1), dict(Drive=1, Gain=.3)],
         'Figment Preamp': [dict(Volume=.5), dict(Volume=1, Treble=.8, Mid=.2, Bass=.9), dict(Volume=.2, Treble=.1, Mid=1, Bass=.1)],
         'Mofeta': [dict(Brite=.5), dict(Brite=1, Normal=1, Bass=1, Mid=1, Treble=1, Master=1), dict(Brite=.8, Normal=0, Bass=.2, Mid=.3, Treble=.9, Master=.3),
                    {'Brite': 0, 'Normal': .3, 'Mid': 0, 'Bias 1': .5, 'Bias 2': .5, 'Bias 3': .5}],
         'Kewpie Fuzz': [dict(Sustain=1), {'Sustain': .7, 'Mode': 0, 'Doping': 0, '1979': 0}],   # 0 is On
         'Desolate Fuzz': [dict(Onset=1), dict(Onset=.6, Crush=0, Gain=0), dict(Onset=.3, Crush=0, Treble=1)],
         'Beatle Juice Fuzz': [dict(Bias=.5), dict(Bias=0, Tone=1, Volume=1), dict(Bias=1, Tone=0, Volume=.3)],
         'Muffin Factory': [dict(Sustain=1), {'Sustain': .8, **dict.fromkeys(['Stage 1 Transistor', 'Stage 2 Transistor', 'Stage 1 Clipping', 'Stage 2 Clipping'], 0)}, {'Sustain': .6, **dict.fromkeys(DIPS, 1)}, {'Sustain': .3, 'Tone Section': 0, 'Stage 1 Clipping': 1, 'Stage 2 Clipping': 1, 'Stage 1 Transistor': 0, **dict.fromkeys(DIPS[::2], 1)}],
         'Nein Fuzz': [dict(Fuzz=.7), dict(Fuzz=1, Input=1, Bias=.2, Volume=1), dict(Fuzz=.3, Input=.4, Bias=.6), dict(Fuzz=.9, Input=.8, Bias=1), dict(Fuzz=0, Input=0, Bias=0)],
         'Blender': [dict(Sustain=1), dict(Sustain=.7, Boost=0), dict(Sustain=.4, Level=1, Tone=1, Blend=.5), dict(Sustain=0, Level=.8, Tone=0, Blend=.8, Boost=0), dict(Sustain=.9, Blend=0)],
         'FZ-2': [dict(Gain=.5), dict(Gain=1, Mode=1), dict(Gain=.7, Mode=2, Bass=.2, Treble=.8), dict(Gain=1, Mode=2, Bass=1, Treble=1, Level=0), dict(Gain=.3, Bass=1, Treble=1, Level=1, Balance=1), dict(Gain=0, Mode=1, Bass=0, Treble=0, Level=.8, Balance=0)],
         'Fuzz Face': [dict(Fuzz=1), dict(Fuzz=.5), dict(Fuzz=0, Volume=1)],
         **{'Big Muff '+n: [dict(Sustain=1), dict(Sustain=.3, Tone=1, Volume=1), dict(Sustain=0, Tone=0)] for n in ('Triangle', "Ram's Head", 'Green Russian')},
         'Fuzz Factory': [dict(Volume=.3), dict(Volume=1, Gate=.75, Comp=0, Drive=0), dict(Volume=1, Gate=0, Comp=.25, Stab=.3), dict(Volume=1, Gate=0, Comp=1, Stab=.65)],   # the last two squeal
         'Special Porpoise': [dict(Volume=.8), dict(Volume=1, Space=0), dict(Volume=.9, Space=1)],   # where it is silent; the rest is in porpoise()
         'Pyrocumulus Fuzz': [dict(Sustain=.5), dict(Sustain=1, Volume=1), dict(Sustain=.7, Treble=1, Bass=1), dict(Sustain=.3, Treble=0, Bass=0, Volume=.8), dict(Sustain=0, Treble=.8, Bass=.2, Volume=1)],
         'Scythe': [dict(Fuzz=.7), dict(Fuzz=1, Tone=1, Level=1), dict(Fuzz=.3, Tone=0), dict(Fuzz=0, Tone=.2, Level=.8)],
         'Woolly Mammoth': [dict(Pinch=.5), dict(Pinch=0, Wool=1, EQ=1, Output=1), dict(Pinch=1, Wool=1, EQ=0), dict(Pinch=.8, Wool=0, EQ=.3)],
         'Ungula': [dict(Fuzz=.7), dict(Fuzz=1, Tone=1, Shift=1, Level=1), dict(Fuzz=.3, Tone=0, Shift=0), dict(Fuzz=0, Tone=.8, Shift=.2, Level=.8)],
         'War Scythe': [{'Scythe Fuzz': .7, 'Scythe': 0, 'Squidward': 0, 'Ungula': 1}, {'Scythe Fuzz': 1, 'Scythe': 0, 'Scythe Level': 1, 'Ungula Tone': 1, 'Ungula Shift': 1}, {'Scythe Fuzz': .5, 'Scythe': 0, 'Squidward': 0, 'Ungula Fuzz': .7},
                        {'Ungula Fuzz': .9, 'Squidward': 0, 'Ungula Tone': .1}, {'Ungula Fuzz': .3, 'Squidward': 0, 'Ungula': 1}, {'Scythe Fuzz': .95, 'Scythe': 0, 'Scythe Level': 1, 'Squidward': 0, 'Ungula Fuzz': 1}]}
tested = lambda n: q if (q := HERE/f'tests/{n}.txt').exists() else where(n)/'pedal.txt'

def device_truth(a):
    n, k = a; u = feed(SPANS[SPAN]); d = deck(tested(n), **k); d[1] += {'Desolate Fuzz': ' rshunt=1e12', 'Muffin Factory': ' rshunt=2e13'}.get(n, '')   # capacitors at open switches; 2e13 also puts the Muffin's LEDs, which hardly leak, at the engine's own rest voltage
    return kept('box_'+n+'_'+'_'.join(map(str, k.values())), u, d, step=2e-6, reltol=1e-4)

def devices():
    """JFET, triode, PNP and diode circuits, and a pedal with JFETs, against ngspice with the same equations."""
    jobs = [(n, k) for n, l in TESTS.items() for k in l]; u = feed(SPANS[SPAN]); out = {}
    with ProcessPoolExecutor(7) as ex: refs = list(ex.map(device_truth, jobs))
    for (n, k), (y0, took) in zip(jobs, refs):
        y, s = play(tested(n), u, 'dev', **k); r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); out[f'{n}, {list(k.values())[0]}'] = r
        print(f"{n:7s} {str(k):16s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  {s['iterations']:.2f} iterations, worst {s['worst']}, stuck {s['stuck']}, {s['junctions']} junctions")
    save('devices', out)

SOFT = '(({0})>40?({0}):ln(1+exp(min({0},40))))'
TUBES = {'dztriode': dict(g=2.242e-3, mu=103.2, gamma=1.26, c=3.4, gg=6.177e-4, xi=1.314, cg=9.901, ig0=8.025e-8), 'cltriode': dict(mu=100, k=1.73e-6), 'pentode': dict(mu=10.7, ex=1.31, kg1=1672, kg2=4500, kp=41.16, kvb=12.7, rgk=2e4, vg=13, kn=3, vs1=0, vs2=0)}

def tube(w, models):
    """robine-spice's tubes, which ngspice does not have, as B sources with the same formulas."""
    n = w[0]; kind, q = models[w[-1].lower()]; m = {**TUBES[kind], **q}; f = lambda t, **k: t.format(**{a: repr(float(b)) for a, b in m.items()}, **k); K = w[-2]; P, G = f'V({w[1]},{K})', f'V({w[2]},{K})'
    if kind == 'cltriode': return [f'B{n}p {w[1]} {K} I='+f('{k}*pwr(max({mu}*{G}+{P},0),1.5)', P=P, G=G)]
    if kind == 'dztriode': return [f'B{n}c {w[1]} {K} I='+f('{g}*pwr({s}/{c},{gamma})', s=SOFT.format(f('({c}*({P}/{mu}+{G}))', P=P, G=G))), f'B{n}g {w[2]} {K} I=V(g{n})', f'B{n}p {K} {w[1]} I=V(g{n})', f'B{n}i g{n} 0 V='+f('{gg}*pwr({s}/{cg},{xi})+{ig0}', s=SOFT.format(f('({cg}*{G})', G=G)))]
    S = f'V({w[3]},{K})'; arg = f('({kp}*(1/{mu}+{G}/max({S},{low})))', G=G, S=S, low='5' if w[1].lower() == w[3].lower() else '1e-3')   # below 5 V the engine lets the current fall to nothing with the screen. Only a tube wired as a triode gets there
    a, b = (1/m[q] if m[q] else 0 for q in ('vs1', 'vs2')); near = f('+pi*pwr(V(e{n}),{ex})/{kg1}', n=n)+f'/(1+max({P},0)*({a!r}+{b*b!r}*max({P},0)))' if a or b else ''   # what the plate turns away
    return [f'B{n}g {w[2]} {K} I='+f('{G}<{vg}-{kn}?0:({G}>{vg}+{kn}?({G}-{vg})/{rgk}:pwr({G}-{vg}+{kn},2)/(4*{kn}*{rgk}))', G=G), f'B{n}s {w[3]} {K} I='+f('pwr(max({S}/{mu}+{G},0),{ex})/{kg2}', S=S, G=G)+near,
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
        elif w[0][0] in 'Aa':                                              # a swept line stands still here: ngspice cannot move one
            q = dict(e.lower().split('=') for e in w[5:]); t = q.get('delay'); lo, hi = (old.dk.num(q.get(e, t or '0')) for e in ('min', 'max')); name = q.get('gang', w[0][1:].lower())
            if t is None: seen.add(name)
            d += line(w, lo*(hi/lo)**knobs.get(name, float(q.get('pos', .5))))
        elif w[0][0] in 'Vv' and 'min=' in l.lower():
            q = dict(e.lower().split('=') for e in re.findall(r'\w+=\S+', l)); a = re.search(r'\((.*?)\)', l)[1].split(); name = q.get('gang', w[0][1:].lower()); seen.add(name)
            if 'pos' in q or name in knobs: lo, hi = old.dk.num(q['min']), old.dk.num(q['max']); a[2] = f"{lo*(hi/lo)**knobs.get(name, float(q.get('pos', .5))):.12g}"
            d.append(f"{w[0]} {w[1]} {w[2]} SIN({' '.join(a)})")
        elif w[0][0] in 'Ll': d += [f'R{w[0]}s {w[1]} {w[0]}_s .001', f'{w[0]} {w[0]}_s {w[2]} {w[3]}']   # ngspice finds no resting point when a coil sits straight across an ideal transformer
        else: d.append(l)
    assert set(knobs) <= seen, (knobs, seen)
    return d+([] if [o.lower() for o in out] == ['out'] else [f'EOUT OUT 0 {out[0]} {out[1] if len(out) > 1 else 0} 1'])

OPAMPS = {'TS9': [dict(), dict(Drive=1, Tone=.8)], 'SD-1': [dict(), dict(Drive=1)], 'Rat': [dict(), dict(Distortion=1, Tone=.8)], 'Centaur': [dict(), dict(Gain=1), dict(Gain=.1, Treble=.8)],
          'Distortion+': [dict(), dict(Drive=1)], 'Blues Breaker': [dict(), dict(Drive=1)], 'Phase 90': [dict()], 'Orange Squeezer': [dict(), dict(R5=.2)],
          'TTTSNB Preamp': [dict(), {'Volume 1': 1, 'Lead Drive': 1, 'C-Bright': 0, 'B-Shift': 0, 'T-Shift': 0}, {'Volume 1': .6, 'Lead Drive': .6, 'Bass': .8, 'T-Shift': 1, 'B-Shift': 1, 'C-Bright': 1, 'L-Bright': 1}],
          'TTTSNB EQ': [dict(), {'Low': .8, 'Low freq': .2, 'Mid': .7, 'High': .8, '80 Hz': .8, '750 Hz': .1, '6.6 kHz': .8}, {'EQF-1': 1, '240 Hz': 1, '2.2 kHz': 0}],
          'TTTSNB': [dict(), {'Volume 1': 1, 'Lead Drive': 1, 'Low boost': .8, 'Low freq': .2, 'Mid cut': .7, 'High boost': .8}, {'T-Shift': 1, 'B-Shift': 1, 'C-Bright': 1, 'L-Bright': 1, 'EQF-1': 1, 'Graphic': 1}],
          'IVP': [dict(), {'Pregain': .8, 'Tube drive': 1}, {'Low': .9, 'Low freq': .2, 'Low-mid': .2, 'High-mid': .8, 'High-mid freq': .7, 'High': .9, 'Bass': .2, 'Treble': .8, 'Tube drive': .8}, dict(Input=0), dict(Channel=0), {'Channel': 0, 'Clean drive': 1, 'Master': 1}],
          'Flock': [dict(Base=1, Oct1=0, Oct2=0, Master=.5), dict(Base=.5, Oct1=0, Oct2=0, Master=1)],   # the part without logic
          'OC-2': [{'Oct 1': 0, 'Oct 2': 0}, {'Oct 1': 0, 'Oct 2': 0, 'Direct': 1}],   # the same
          'Protolith': [dict(), dict(Drive=1, Tone=.8), dict(Drive=0, Volume=1), dict(Drive=1, Volume=1, Tone=0)],
          'Bass Balls': [dict(), dict(Fuzz=0, Sensitivity=1), dict(Sensitivity=.8, Low=.8, High=.3), dict(Fuzz=0, Sensitivity=.3, Low=1, High=1)],
          'B3K': [dict(), dict(Drive=1, Blend=1, Level=1, Attack=0, Grunt=0), dict(Drive=.2, Blend=.5, Attack=2, Grunt=2), dict(Drive=1, Blend=1, Attack=2, Grunt=1), dict(Drive=0, Blend=1, Grunt=0)],
          'Bass Driver': [dict(), dict(Drive=1, Blend=1, Level=1, Presence=1), dict(Drive=0, Blend=.5, Bass=1, Treble=1, Presence=0), dict(Drive=.8, Blend=1, Bass=0, Treble=0, Presence=.8), dict(Drive=.5, Blend=1, Level=.7, Presence=1, Treble=.8)]}

netlist = lambda n: next(where(n).glob('*.cir'), where(n)/'pedal.txt')

def opamp_truth(a):
    n, k = a; u = feed(SPANS[SPAN]); f = netlist(n); d = native(f, **k) if f.suffix == '.cir' else deck(f, **k)
    if n == 'Phase 90': d[1] = '.options method=gear'                # with trap ngspice stops at 0.8 s, when the sweep turns around: timestep too small
    if n.startswith('TTTSNB') or n in ('B3K', 'Bass Balls'): d[1] += ' rshunt=1e12'                     # a capacitor at an open switch
    if n == 'Flock': d.append('.nodeset v(square)=1.45 v(minus2)=5.2 v(vcc)=8.8 v(vref)=4.4')   # its Schmitt trigger has two resting points
    tag = '_'.join(f'{q}{v}' for q, v in k.items()); how = dict(step=2e-6, reltol=1e-4)
    return old.cached(f'box_op_{f.stem}_{tag}', u, {}, deck=d, **how) if f.suffix == '.cir' else kept(f'box_op_{n}_{tag}', u, d, **how)   # our own netlists change

def opamps():
    """The op-amp pedals against ngspice reading the same files."""
    jobs = [(n, k) for n, l in OPAMPS.items() for k in l]; u = feed(SPANS[SPAN]); out = {}
    with ProcessPoolExecutor(7) as ex: refs = list(ex.map(opamp_truth, jobs))
    for (n, k), (y0, took) in zip(jobs, refs):
        y, s = play(netlist(n), u, 'op', **k); r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); out[f'{n}, {k or "start"}'] = r
        print(f"{n:22s} {str(k or 'start'):32s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  {s['iterations']:.2f} iterations, worst {s['worst']}, stuck {s['stuck']}, {s['junctions']} junctions")
    save('opamps', out)

TUBED = {'Cry Baby': [dict(), dict(Filter=0), dict(Filter=1)], 'OCD': [dict(), dict(Drive=1, Tone=.9)], 'MOSFET Overdrive': [dict(), dict(Gain=1)], 'Bassman Preamp': [dict(), dict(Volume=1, Treble=.8, Bass=.2)],
         'JCM800 Preamp': [dict(), dict(Gain=1, Treble=.8), dict(Gain=.2, Bass1=.9)], 'JCM2000 Preamp': [dict(), dict(Gain=1, Middle=.1)], 'Rockerverb Preamp': [dict(), dict(Gain=1, Treble=.8)],
         '5E3': [dict(), dict(Volume=1), dict(Volume=.2, Tone=.3)], 'ODS': [dict(), dict(Channel=1, Drive=.8, ODLevel=.4), dict(Volume=.9, CleanMaster=.8, Presence=1)], 'AC30': [dict(), dict(Volume=1, Cut=.9), dict(Volume=.2)], 'JCM800': [dict(), dict(Gain=1, Presence=1), dict(Master=.2)],
         'Rockerverb 50': [dict(Springs=0), dict(), dict(Springs=0, Gain=1, Volume=1, Treble=.8), {'Channel': 0, 'Springs': 0, 'Clean volume': .9, 'Feedback': 0}, dict(Channel=0)],
         'BE-100': [dict(), dict(Gain=1, Fat=1, C45=1, Master=.8), dict(Channel=2), dict(Channel=2, Gain=1, Sat=1, Voice=2, Treble=.8), {'Channel': 0}, {'Channel': 0, 'Clean volume': 1, 'Clean treble': .9, 'Bright': 2, 'Presence': 1}],
         '1959 Super Lead': [dict(), {'Volume I': 1, 'Presence': 1, 'Treble': .8}, {'Input': 2, 'Volume I': .7, 'Volume II': .7}, {'Volume I': .2}],
         'JCM800 2204': [dict(), dict(Gain=1, Master=1, Presence=1), dict(Master=.2), dict(Input=0, Master=1)],
         '100W Power Amp': [dict(), dict(Preamp=1, Presence=1), dict(Volume=.3), dict(Preamp=8, Presence=0)],
         'Dual Rectifier Power Amp': [dict(), dict(Preamp=1, Mode=1, Presence=1), dict(Rectifier=1), dict(Preamp=8, Mode=2, Presence=0)],
         'Twin Reverb Power Amp': [dict(), dict(Preamp=1), dict(Volume=.3), dict(Preamp=8)],
         'VH4 Power Amp': [dict(), dict(Preamp=1, Presence=1, Depth=1), dict(Master=.3), dict(Preamp=8, Presence=0, Depth=0), dict(Tubes=1), dict(Tubes=2)],
         '1962 Bluesbreaker': [dict(), {'Volume I': 1, 'Presence': 1, 'Treble': .8}, {'Input': 1, 'Volume II': .8}, dict(Tremolo=1), {'Input': 2, 'Volume I': .8, 'Tremolo': 1, 'Speed': 1, 'Intensity': 1}],
         'AC30-6 Top Boost': [dict(), dict(Brilliant=1, Treble=.8, Cut=0), dict(Input=2, Normal=.8, Brilliant=.8), dict(Input=0, Normal=1, Cut=1)],
         'SLO-100': [dict(), {'OD gain': 1, 'OD master': 1, 'Presence': 1}, {'Channel': 0, 'Normal gain': .6, 'Normal master': .8}, {'Channel': 0, 'Crunch': 1, 'Bright': 1, 'Normal gain': 1}],
         'Dual Rectifier': [dict(), {'Mode': 0, 'Orange gain': .8, 'Orange master': .8}, {'Mode': 1}, {'Mode': 2, 'Orange gain': 1, 'Orange master': .8}, {'Mode': 3, 'Rectifier': 1, 'Red gain': 1, 'Red master': .8}],
         'Mark IIC+': [dict(), {'Volume': 1, 'Lead drive': 1, 'Lead master': 1, 'Master': 1}, {'Channel': 0, 'Volume': .7, 'Master': .8}, {'Power': 0, 'EQ': 0}, {'Bright': 1, 'Treble shift': 0, 'Bass shift': 1, 'Deep': 1, 'Lead bright': 1, '60 Hz': 1, '750 Hz': 0}],
         'DR103': [dict(), {'Input': 2, 'Normal volume': .8, 'Brilliant volume': .8, 'Master volume': 1, 'Presence': 1}, {'Input': 0, 'Normal volume': 1, 'Bass': 1, 'Middle': 0}],
         'OR120': [dict(), {'Volume': 1, 'Boost': 1, 'Treble': .8}, {'FAC': 3, 'Volume': .8}, {'Input': 0, 'Volume': .7, 'Bass': .9}],
         '5150': [dict(), {'Lead pre': 1, 'Lead post': .8, 'Presence': 1, 'Resonance': 1}, {'Channel': 0, 'Rhythm pre': .6, 'Rhythm post': .8}, {'Channel': 0, 'Crunch': 1, 'Rhythm pre': 1, 'Rhythm post': .8}],
         'Deluxe Reverb': [dict(), dict(Springs=0, Volume=.8, Treble=.8), {'Channel': 0, 'Springs': 0, 'Normal volume': .8}, dict(Springs=0, Tremolo=1, Speed=1, Intensity=1)],
         'Twin Reverb': [dict(), dict(Springs=0, Volume=1, Bright=1, Treble=.8), {'Channel': 0, 'Springs': 0, 'Normal volume': .7, 'Normal bright': 1, 'Normal middle': 0}, dict(Springs=0, Tremolo=1, Volume=.7)],
         'Princeton Reverb': [dict(), dict(Springs=0, Volume=1), dict(Springs=0, Tremolo=1, Speed=1, Intensity=1)],
         'Bassman 5F6-A': [dict(), {'Volume bright': .8, 'Presence': 1, 'Treble': .8}, {'Input': 1, 'Volume normal': 1, 'Middle': 0}, {'Input': 2, 'Volume bright': .7, 'Volume normal': .7}],
         'Champ 5F1': [dict(), dict(Volume=1), dict(Volume=.2)],
         'Express': [dict(), dict(Tubes=1), dict(Volume=1, Treble=.8, Presence=1), dict(Tubes=1, Volume=1, Bright=2), dict(Volume=.15)],
         'B-15N': [dict(), {'Volume': 1, 'Ultra high': 1, 'Treble': .8}, {'Input': 1, 'Ultra low': 1, 'Volume': .7, 'Bass': .9}, {'Volume': .15}],
         'SVT': [dict(), {'Bass select': 2, 'Volume I': .6, 'Range': 0, 'Midrange': 0}, {'Input': 1, 'Jack': 1, 'Ultra low II': 1, 'Volume II': .7}, {'Input': 2, 'Bass select': 0, 'Ultra high II': 1},
                 {'Volume I': .7, 'Ultra high I': 1, 'Treble I': .8, 'Range': 2, 'Midrange': 1}],
         '1992 Super Bass': [dict(), {'Input': 1, 'Volume II': .8, 'Treble': .8, 'Middle': 1}, {'Input': 2, 'Volume I': 1, 'Volume II': .6, 'Bass': 1, 'Presence': 1}, {'Volume I': .15}],
         'DR201': [dict(), {'Input': 1, 'Brilliant volume': .8, 'Master volume': .7, 'Treble': .8}, {'Input': 2, 'Normal volume': 1, 'Brilliant volume': 1, 'Master volume': 1, 'Presence': 1}],
         '800RB': [dict(), {'Boost': 1, 'Boost level': .8, 'Treble': .8, 'Bass': .8, 'Contour': 1, 'Hi-boost': 1}, {'Output': 1, 'Volume': .8, 'Lo-cut': 1, 'Lo-mid': 0, 'Hi-mid': 1}, {'Output': 2, 'Biamp': 1, 'Volume': .7, 'Crossover': .8}, {'Output': 2, 'Volume': 1, 'Boost': 1, 'Boost level': 1, '-10 dB': 1, 'Bass': 1, 'Master 100 W': .7}],
         'Bass 400': [dict(), {'Input': 1, 'Volume 2': .7, 'Bright 2': 1, 'Bass shift': 0, 'Treble': .8, 'Treble shift': 1, 'EQ': 0}, {'Input': 2, 'Tubes': 1, 'Volume 1': .6, 'Volume 2': .6, 'Master': .6, '34 Hz': .8, '107 Hz': .7, '723 Hz': .1, '4 kHz': .8}, {'Volume 1': 1, 'Bright 1': 1, 'Master': 1}, {'Master': .7, '34 Hz': 1, '107 Hz': 0, '255 Hz': 1, '723 Hz': 0, '1.6 kHz': 1, '4 kHz': 0}],
         '360-361': [dict(), {'Bright': 1, 'Volume': .8, 'Treble': .8}, {'Variamp range': 0, 'Variamp effect': 1}, {'Fuzz': 1}, {'Fuzz': 1, 'Fuzz attack': 1, 'Fuzz gain': 1}],
         'Model T': [dict(), dict(Brite=1, Normal=1, Bass=1, Mid=1, Treble=1, Volume=1, Presence=1), dict(Volume=.15, Presence=0)]}

def tube_feed(n):                                                            # whole amps take ngspice over a minute for each second, so they play the chord alone
    u = feed(SPANS[SPAN]); return u[int(1.1*SR):int(1.9*SR)] if n in ('5E3', 'ODS', 'AC30', 'JCM800', 'Rockerverb 50', 'Model T', 'BE-100', 'Express', '1959 Super Lead', 'JCM800 2204', '1962 Bluesbreaker', '100W Power Amp', 'Dual Rectifier Power Amp', 'Twin Reverb Power Amp', 'VH4 Power Amp', 'AC30-6 Top Boost', 'SLO-100', 'Dual Rectifier', 'Mark IIC+', 'DR103', 'OR120', '5150', 'B-15N', 'SVT', '1992 Super Bass', 'DR201', '360-361', 'Bass 400', '800RB', 'Deluxe Reverb', 'Twin Reverb', 'Princeton Reverb', 'Bassman 5F6-A', 'Champ 5F1') else u[SR:2*SR]

SHUNT = [('JCM800', 0), ('JCM800', 1), ('JCM800', 2), ('5E3', 1), ('5E3', 2), ('ODS', 1), ('ODS', 2), ('AC30', 1), ('Rockerverb 50', 1), ('Rockerverb 50', 2), ('Rockerverb 50', 3), ('Rockerverb 50', 4), ('BE-100', 1), *((n, i) for n, l in (('Express', 5), ('1959 Super Lead', 4), ('JCM800 2204', 4), ('1962 Bluesbreaker', 5), ('100W Power Amp', 4), ('Dual Rectifier Power Amp', 4), ('Twin Reverb Power Amp', 4), ('VH4 Power Amp', 6)) for i in range(l))]   # here ngspice stops (timestep too small) without 0.1 pF from each node to ground

def kept(tag, u, deck, **kw):
    """ngspice's answer, kept on disk until the netlist changes."""
    return old.cached(f'{tag}_{hashlib.sha256(chr(10).join(deck).encode()).hexdigest()[:10]}', u, {}, deck=deck, **kw)

def load(n):
    """The whole amps are compared with the resistor as their load."""
    return dict(Load=1) if re.search(r'(?m)^\.switch Load ', netlist(n).read_text(encoding='utf-8')) else {}

def still(n):
    """The pedal's file with a silent spring tank, because ngspice has none: the tank's driver and everything after it are compared, the springs are not."""
    f = netlist(n); s = f.read_text(encoding='utf-8'); t = re.sub(r'(?m)^(\.model \S+ SPRING .*\bGAIN=)\S+', r'\g<1>0', s)
    if t == s: return f
    OUT.mkdir(parents=True, exist_ok=True); g = OUT/f'still {n}.txt'; g.write_text(t, encoding='utf-8'); return g

GEAR = 'AC30-6 Top Boost', 'SLO-100', 'Dual Rectifier', 'Mark IIC+', 'Deluxe Reverb', 'Twin Reverb', 'Princeton Reverb', 'Bassman 5F6-A', 'Champ 5F1', 'DR103', 'OR120', '5150', 'B-15N', 'SVT', '1992 Super Bass', 'DR201', '360-361', 'Bass 400', '800RB'   # with trap ngspice stops at the AC30 with everything full, and takes over 40 minutes for some settings that take 3 so

def tube_truth(a):
    n, k = a; f = netlist(n); d = native(f, **k) if f.suffix == '.cir' else deck(f, **k, **load(n))
    if (n, TUBED[n].index(k)) in SHUNT: d[1] = '.options reltol=.001 method=trap cshunt=1e-13' if n != 'Rockerverb 50' else '.options reltol=1e-4 abstol=1e-9 vntol=1e-6 itl4=200 method=gear cshunt=1e-13'   # that one stops with trap even so
    if n == 'Rockerverb 50' and k == {'Channel': 0}: d[1] = d[1].replace('reltol=1e-4', 'reltol=2e-4')   # and here with 1e-4
    if (n, TUBED[n].index(k)) in [('100W Power Amp', 1), ('Express', 0), ('JCM800 2204', 1), ('VH4 Power Amp', 5)]: d[1] = '.options reltol=1e-4 abstol=1e-9 vntol=1e-6 itl4=200 method=gear cshunt=1e-13'   # trap crawls here
    if n in GEAR: d[1] = '.options reltol=1e-4 abstol=1e-9 vntol=1e-6 itl4=200 method=gear cshunt=1e-13'
    if 'FAC' in k or n == '800RB': d[1] += ' rshunt=1e12'               # the OR120's bass cut and the 800RB's coupling: nodes with capacitors only
    return kept('box_tube_'+(f.stem if f.suffix == '.cir' else n)+'_'+'_'.join(f'{q}{v}' for q, v in k.items()), tube_feed(n), d, step=2e-6, reltol=1e-4)

def preamps():
    """Each power amp has to know the volts of each preamp that its switch names."""
    names = ['JCM800 Preamp', 'JCM2000 Preamp', 'Rockerverb Preamp', 'Bassman Preamp', 'Figment Preamp', 'Mofeta', 'IVP', 'TTTSNB Preamp']
    have = {n: [5*float(g) for g in re.findall(r'(?m)^E1 m 0 in 0 (\S+)', (where(n)/'pedal.txt').read_text())] for n in ('100W Power Amp', 'Dual Rectifier Power Amp', 'Twin Reverb Power Amp', 'VH4 Power Amp')}
    want = [float(re.search(r'(?m)^\.volts \S+ (\S+)', (where(n)/'pedal.txt').read_text(encoding='utf-8'))[1]) for n in names]+[5.]
    for n, h in have.items(): assert np.allclose(h, want), f'{n}: Preamp has {h} volts, the preamps {want}'
    volts = {n: re.search(r'(?m)^\.volts.*', (where(n)/'pedal.txt').read_text(encoding='utf-8'))[0].split() for n in ('TTTSNB', 'TTTSNB Preamp')}; assert volts['TTTSNB'] == volts['TTTSNB Preamp'], volts   # one position of the switch serves both

def tubes():
    """The pedals and amps with tubes, MOSFETs and coils from robine-spice's files against ngspice reading the same files. About eight minutes the first time."""
    jobs = [(n, k) for n, l in TUBED.items() for k in l]; out = {}; preamps()
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(tube_truth, jobs[::-1]))[::-1]
    for (n, k), (y0, took) in zip(jobs, refs):
        u = tube_feed(n); y, s = play(still(n), u, 'tube', **k, **load(n))
        r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); out[f'{n}, {k or "start"}'] = r
        print(f"{n:18s} {str(k or 'start'):48s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  {s['iterations']:.2f} iterations, worst {s['worst']}, stuck {s['stuck']}, {s['junctions']} junctions")
    save('tubes', out)

DELAYS = {'robine-analog-delay': [dict(), dict(Time=0, Repeat=.8)], 'robine-chorus': [dict(Depth=0)], 'robine-tape-echo': [dict(Age=0)], 'robine-tremolo': [dict(), dict(Speed=1, Depth=1)], 'robine-plate-reverb': [dict()], 'robine-room-reverb': [dict()]}

def delay_truth(a):
    n, k, u = a
    if n in ('chip', 'opto', 'opto2', 'lamp'): return (kept if n in ('opto2', 'lamp') else lambda *a, **kw: old.cached(*a[:2], {}, deck=a[2], **kw))(f'box_{n}_'+'_'.join(map(str, k.values())), u, deck(HERE/f'tests/{n}.txt', **k), step=5e-6 if n == 'chip' else 2e-6, reltol=1e-4)
    return old.cached('box_delay_'+n+'_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, {}, deck=native(next((HERE/'pedals').glob(f'*/*/{n}.cir')), **k), step=4e-6, reltol=1e-4)

def delays():
    """Delay lines, oscillators, a bucket brigade, photocells and a lamp with two of them against ngspice. The brigade is built there from switches and capacitors."""
    from scipy.signal import resample_poly
    guitar = feed(SPANS[SPAN]); jobs = [(n, k, guitar[int(1.1*SR):int(2.3*SR)]) for n, l in DELAYS.items() for k in l]+[('chip', {}, guitar[int(1.1*SR):int(1.8*SR)])]+[('opto', dict(Light=x), guitar[int(1.1*SR):int(2.3*SR)]) for x in (1, .6)]+[('opto2', dict(Light=x), guitar[int(1.1*SR):int(2.3*SR)]) for x in (1, .6)]+[('lamp', dict(Drive=x), guitar[int(1.1*SR):int(2.3*SR)]) for x in (.5, .3)]; out = {}
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(delay_truth, jobs))
    for (n, k, u), (y0, took) in zip(jobs, refs):
        if n == 'chip': y, s = play(HERE/'tests/chip.txt', resample_poly(u, 4, 1), 'delay', 4*SR); y = resample_poly(y, 1, 4)   # one solve for each sample, so that both clocks tick at the same moments
        else: y, s = play(HERE/f'tests/{n}.txt' if n in ('opto', 'opto2', 'lamp') else next((HERE/'pedals').glob(f'*/*/{n}.cir')), u, 'delay', **k)
        r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); out[f'{n}, {k or "start"}'] = r
        print(f"{n:22s} {str(k or 'start'):28s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  worst {s['worst']}, stuck {s['stuck']}")
    save('delays', out)

def flanged(part):
    """The Boss BF-2 in two halves that ngspice can solve: its sound path round an ideal delay, and its sweep with 1 V out for 10 uA into the clock."""
    s = (where('BF-2')/'pedal.txt').read_text(encoding='utf-8'); a, b = s.index('* Sweep'), s.index('.subckt NJM4558'); f = OUT/f'flanger {part}.txt'
    if part == 'sound': s = (s[:a]+s[b:]).replace('MN3207 BY=VCLOCK', 'DELAY=3m')
    else: s = s[:s.index('VCC VC 0')].replace('.out OUT', '.out CLOCK')+'VDD VD 0 5.6\nRIN SRC 0 1Meg\n'+s[a:]+'\nFCLOCK 0 CLOCK VCLOCK 1e5\nRCLOCK CLOCK 0 1\n'
    f.write_text(s, encoding='utf-8'); return f

def flanger_truth(a):
    part, k, u = a; return kept(f'box_flanger_{part}_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, deck(OUT/f'flanger {part}.txt', **k)+['.options minbreak=1e-8' if part == 'sound' else '.nodeset v(sqr)=5 v(tri)=2.6'], step=2e-6 if part == 'sound' else 1e-5, reltol=1e-4)

def flanger():
    """The Boss BF-2 against ngspice, sound path and sweep apart, then whole: how far its delay goes and that Res at full does not whistle."""
    OUT.mkdir(parents=True, exist_ok=True); u = feed(SPANS[SPAN]); z = np.zeros(4*SR); out = {}; files = {p: flanged(p) for p in ('sound', 'sweep')}
    jobs = [('sound', k, u) for k in (dict(Res=0), dict(Res=.701), dict(Res=1))]+[('sweep', k, z) for k in (dict(Manual=.5, Depth=.7, Rate=.701), dict(Manual=.2, Depth=1, Rate=.818), dict(Manual=.8, Depth=.5, Rate=.896))]
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(flanger_truth, jobs))
    for (part, k, x), (y0, _) in zip(jobs, refs):
        y, s = play(files[part], x, 'flanger', **k); r = dict(stuck=s['stuck'])
        if part == 'sound': r |= dict(esr=esr(y0, y), band=worst(y0, y)); more = f"ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB"
        else:                                                             # the sweep may start up or down, so its ends and its time are compared
            rise = lambda q: np.flatnonzero(np.diff(np.sign(q-(q.max()+q.min())/2)) > 0); r['microamps, seconds'] = [[float(10*q.min()), float(10*q.max()), float(np.diff(rise(q)).mean()/SR)] for q in (abs(y[SR:]), abs(y0[SR:]))]; more = '{:.2f} to {:.2f} uA in {:.4f} s (ngspice {:.2f} to {:.2f} in {:.4f})'.format(*sum(r['microamps, seconds'], []))
        out[f'{part}, {k}'] = r; print(f"{part}  {str(k):42s} {more}  stuck {s['stuck']}")
    chip = dict(q.split('=') for q in re.search(r'\.model MN3207 BBD (.*)', (where('BF-2')/'pedal.txt').read_text(encoding='utf-8'))[1].split()); base, scale = (old.dk.num(chip[q]) for q in ('BASE', 'SCALE'))
    for k in (dict(Manual=0, Depth=0), dict(Manual=.5, Depth=0), dict(Manual=1, Depth=0), dict(Depth=1, Rate=0), dict(Depth=1, Rate=.5), dict(Depth=1, Rate=1)):
        y, _ = play(files['sweep'], np.zeros(45*SR if k.get('Rate') == 0 else 8*SR), 'flanger', **k); i = np.sort(abs(y[-(len(y)*5)//8:]))*1e-5; r = [1000*(base+scale/q) for q in (i[-1], i[0])]; out[f'delay in ms, {k}'] = r; print(f'delay {str(k):42s} {r[0]:.2f} to {r[1]:.2f} ms')
    knock = np.zeros(4*SR); knock[SR//2:SR//2+20] = .05
    for m in (0, .25, .5, .75, 1):
        y, s = play(where('BF-2')/'pedal.txt', knock, 'flanger', Res=1, Manual=m, Depth=0); r = float(np.sqrt((y[-SR//2:]**2).mean())); out[f'left ringing, Manual={m}'] = r; print(f'Res 1, Manual {m}: {r:.1e} V left 3 s after a knock, stuck {s["stuck"]}')
    save('flanger', out)

def dreamt(part):
    """The Echo Dream 2 in two halves that ngspice can solve: its sound path round an ideal delay of 150 ms, and its sweep, with 1 V out for 1 mA out of pin 6 of the PT2399."""
    s = (where('Echo Dream 2')/'pedal.txt').read_text(encoding='utf-8'); a, b = s.index('* XR2206'), s.index('* MC33172'); f = OUT/f'dream {part}.txt'
    if part == 'sound': s = (s[:a]+'R25 LFO 0 680\n'+s[b:]).replace('PT2399 BY=V6', 'DELAY=150m')
    else: s = s[:s.index('* Input buffer')].replace('.out OUT', '.out CLOCK')+'RIN SRC 0 1Meg\nV6 P6 0 2.5\nPTIME LFO P6 P6 100k 15A "Delay Time"\nFCLOCK CLOCK 0 V6 1000\nRCLOCK CLOCK 0 1\n'+s[a:b]+'.model limit D IS=1e-14 N=1\n'
    f.write_text(s, encoding='utf-8'); return f

def dream_truth(a):
    part, k, u = a; d = deck(OUT/f'dream {part}.txt', **k); d[1] = '.options reltol=1e-4 abstol=1e-10 vntol=1e-7 method=trap'   # by its own tolerances ngspice never gets past the start with Fuzz at 0
    return kept(f'box_dream_{part}_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, d, step=4e-6 if part == 'sound' else 2e-5, reltol=1e-4)

def dream():
    """The Echo Dream 2 against ngspice, sound path and sweep apart, then whole: how long its delay is and how loud it gets with Feedback up."""
    OUT.mkdir(parents=True, exist_ok=True); u = feed(SPANS[SPAN])[:2*SR]; z = np.zeros(3*SR); out = {}; files = {p: dreamt(p) for p in ('sound', 'sweep')}
    jobs = [('sound', k, u) for k in ({'Fuzz': 0}, {'Fuzz': .5, 'Feedback': .6}, {'Fuzz': 1, 'Delay Amount': 1, 'Loud': 1}, {'Fuzz': 1, 'Fuzz bypass': 0, 'Dry': 1, 'Delay Amount': 1})]+[('sweep', k, z) for k in ({'Speed': .9, 'Depth': 1}, {'Speed': 1, 'Depth': .5, 'Delay Time': .2}, {'Speed': .9, 'Depth': 1, 'Waveform': 1}, {'Speed': 1, 'Depth': .7, 'Waveform': 1, 'Delay Time': .1})]
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(dream_truth, jobs))
    for (part, k, x), (y0, _) in zip(jobs, refs):
        y, s = play(files[part], x, 'dream', **k); r = dict(stuck=s['stuck'], worst_iterations=s['worst'])
        if part == 'sound': r |= dict(esr=esr(y0, y), band=worst(y0, y)); more = f"ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})"
        else:
            rise = lambda q: np.flatnonzero(np.diff(np.sign(q-(q.max()+q.min())/2)) > 0); r['milliamps, hertz'] = [[float(q.min()), float(q.max()), float(SR/np.diff(rise(q)).mean())] for q in (-y[SR:], -y0[SR:])]; more = '{:.4f} to {:.4f} mA at {:.3f} Hz (ngspice {:.4f} to {:.4f} at {:.3f})'.format(*sum(r['milliamps, hertz'], []))
        out[f'{part}, {k}'] = r; print(f"{part}  {str(k):72s} {more}  worst {s['worst']}, stuck {s['stuck']}")
    f = where('Echo Dream 2')/'pedal.txt'; knock = np.zeros(4*SR); knock[SR//2:SR//2+48] = .2; wet = {'Dry': 1, 'Fuzz': 0}; times = (0, .25, .5, .75, 1); rings = ({'Feedback': .5}, {'Feedback': .7}, {'Feedback': 1}, {'Feed': 0})
    with ThreadPoolExecutor(6) as ex:
        late = [ex.submit(play, f, knock, f'dream{x}', **wet, **{'Delay Time': x, 'Depth': 0, 'Feedback': 0, 'Delay Amount': 1}) for x in times]
        long = [ex.submit(play, f, np.r_[knock, np.zeros(16*SR)], f'dream ring{i}', **wet, **{'Delay Time': .3, 'Depth': .4, 'Loud': 1, **k}) for i, k in enumerate(rings)]
    for x, q in zip(times, late): ms = 1000*(np.argmax(abs(q.result()[0]))-SR//2)/SR; out[f'delay in ms, Delay Time={x}'] = float(ms); print(f'Delay Time {x}: {ms:.0f} ms')
    for k, q in zip(rings, long): y, s = q.result(); r = float(np.sqrt((y[-2*SR:]**2).mean())); out[f'left ringing, {k}'] = r; print(f"{k}: {r:.1e} V left 18 s after a knock, load {100*s['load']:.1f} %, stuck {s['stuck']}")
    save('dream', out)

def chips():
    """The bucket brigades, the PT2399, the photocell, the LM13700 and the XR2206 alone against numbers from their datasheets."""
    R = 4*SR; t = np.arange(R)/R; out = {}; tone = lambda f, v: v*2**.5*np.sin(2*np.pi*f*t); level = lambda y, f: abs(np.exp(-2j*np.pi*f*t[R//2:])@(y[R//2:]*np.hanning(R-R//2)))*4/(R-R//2)/2**.5
    def show(what, got, sheet): out[what] = [got, sheet]; print(f'{what:44s} {got:10.4g}   sheet {sheet:g}')
    def tones(file, what, fs, v, **k):
        ref = None
        for f, db in fs:
            y, _ = play(HERE/'tests'/file, tone(f, v), 'chip', R, **k); a = 20*np.log10(level(y, f)); ref = a if ref is None else ref
            if db is not None: show(f'{what}, dB at {f} Hz', a-ref, db)
    def thd(file, what, v, sheet, **k): y, _ = play(HERE/'tests'/file, tone(1000, v), 'chip', R, **k); show(f'{what}, % distortion at {v} Vrms', 100*sum(level(y, 1000*h)**2 for h in range(2, 8))**.5/level(y, 1000), sheet)
    def late(file, what, sheet, **k):
        u = np.where(t < .01, np.sin(2*np.pi*500*t)*np.sin(np.pi*t/.01)**2, 0); y, _ = play(HERE/'tests'/file, u, 'chip', R, **k); c = np.fft.irfft(np.fft.rfft(y, 2*R)*np.conj(np.fft.rfft(u, 2*R))); show(f'{what}, delay in ms', 1000*np.argmax(c[:R])/R, sheet)
    k = dict(Delay=float(np.log(12.8/5.12)/np.log(10)))              # clock at 40 kHz
    late('mn3007.txt', 'MN3007 at 40 kHz', 12.8, **k); tones('mn3007.txt', 'MN3007 at 40 kHz', [(500, None), (12000, -3)], .1, **k)
    for v, d in ((.78, .5), (1.5, 2.5)): thd('mn3007.txt', 'MN3007 at 40 kHz', v, d, **k)
    late('mn3207.txt', 'MN3207 at 40 kHz', 12.8, **k); tones('mn3207.txt', 'MN3207 at 40 kHz', [(500, None), (12000, -3)], .1, **k)
    for v, d in ((.25, .4), (.36, 2.5)): thd('mn3207.txt', 'MN3207 at 40 kHz', v, d, **k)
    for r, ms, d in ((.1, 31, .13), (10.6, 151, .41), (17.3, 228, .63), (27.25, 342, 1)): late('pt2399.txt', f'PT2399 with {r}k', ms, Time=r/50); thd('pt2399.txt', f'PT2399 with {r}k', 1, d, Time=r/50)
    tones('pt2399.txt', 'PT2399', [(300, None), (2500, -3), (4500, -10), (10000, -25)], .1, Time=.1)
    ohms = lambda y: 1e5*y/(1-y); mA = {1: 30e3, 5: 5e3, 10: 2.8e3, 35: 1e3}; y, _ = play(HERE/'tests/cell.txt', np.repeat(list(mA), R), 'chip', R); y = ohms(y)
    for n, (i, r) in enumerate(mA.items()): show(f'VTL5C3 at {i} mA, ohm', y[(n+1)*R-10], r)
    y, _ = play(HERE/'tests/cell.txt', np.repeat([0., 40., 0.], R), 'chip', R); y = ohms(y)
    for ms, r in ((2, 2.9e3), (4, 1.35e3)): show(f'VTL5C3, {ms} ms after 40 mA comes on, ohm', y[R+R*ms//1000], r)
    for ms, r in ((10, 14e3), (20, 90e3), (40, 290e3), (100, 900e3)): show(f'VTL5C3, {ms} ms after it goes off, ohm', y[2*R+R*ms//1000], r)
    def ota(mA, **k): y, _ = play(HERE/'tests/ota.txt', np.repeat(np.array(mA, float), 4800), 'chip', R, **k); return y[4799::4800][:len(mA)]
    show('LM13700 at 0.5 mA, transconductance, uS', 1e6*ota([.5])[0], 9600)
    for v in (.005, .5): show(f'LM13700 at {v} mA, most current out, uA', 1e3*ota([v], Input=1)[0], 1000*v)
    for w, v in ((1, 14.2), (2, -14.4)): show(f'LM13700 at 0.5 mA, most volts {"up" if v > 0 else "down"}', ota([.5], Input=w, Measure=1)[0], v)
    for i, v, r in zip((1e-4, 1e-3, .01, .1, 1), ota([1e-4, 1e-3, .01, .1, 1], Measure=2), (.98, 1.1, 1.24, 1.37, 1.49)): show(f'LM13700, bias pin at {i:g} mA, volts', v, r)
    for i, v, r in zip((.1, .5, 1), ota([.1, .5, 1], Measure=3), (.47, 2, 4)): show(f'LM13700, input current at {i:g} mA, uA', 1e6*v, r)
    def xr(mA, **k): return play(HERE/'tests/xr2206.txt', np.full(2*R, mA), 'chip', R, **k)[0]
    for i in (.01, .1, 1): y = xr(i)-6; n = np.flatnonzero((y[:-1] < 0) & (y[1:] >= 0)); x = n-y[n]/(y[n+1]-y[n]); show(f'XR2206 with 1 uF at {i:g} mA, hertz', R*(len(x)-1)/(x[-1]-x[0]), 320*i)
    y = xr(.1); show('XR2206 with 50k on pin 3, volts of peak', (y.max()-y.min())/2, 3); show('XR2206, pin 11 when it is low, volts', float(np.percentile(xr(.1, Pin=1), 25)), .2)
    save('chips', out)

JAZZ = [('SPK1', dict(Effect=1)), ('SPK2', dict(Effect=1)), ('SPK2', dict()), ('SPK2', {'Effect': 1, 'Dist switch': 0, 'Distortion': 1, 'Volume': .5}), ('SPK1', dict(Effect=1, Volume=1, Bright=0)), ('SPK2', dict(Reverb=1, Volume=.6, Treble=.8)), ('SPK2', dict(Reverb=0, Volume=1, Input=1))]

def jazz_file(k):
    """The JC-120 with one speaker as its output, silent springs as in still(), and 4 ms in place of its bucket brigade, which check.py chips checks. 'lfo' is its slow oscillator alone."""
    s = re.sub(r'(?m)^\.face .*$', '.size 180.3 112.2', (where('JC-120')/'pedal.txt').read_text(encoding='utf-8')); s = re.sub(r'(?m)^(\.model \S+ SPRING .*\bGAIN=)\S+', r'\g<1>0', s); a = s.index('* ---- slow oscillator'); b, e = s.index('.always', a), s.index('ESW sq', a); f = OUT/f'jazz {k}.txt'
    if k == 'lfo': s = re.sub(r'(?m)^\.model (?!clamp).*$', '', s[:s.index('* ---- supplies')])+'RSRC SRC 0 1Meg\nV15 v15 0 15\n'+s[a:e]; out = 'lfo'
    else: s = (s[:a]+s[b:]).replace('MN3007 BY=VCLOCK', 'DELAY=4m'); out = JAZZ[k][0]
    OUT.mkdir(parents=True, exist_ok=True); f.write_text(re.sub(r'(?m)^\.out .*$', f'.out {out}', s), encoding='utf-8'); return f

def jazz_truth(a):
    j, k = a; d = deck(jazz_file(j), **k); run = lambda o: kept(f'box_jazz_{j}_{len(k)}', jazz_feed(j, k), [d[0], o, *d[2:]], step=2e-5 if j == 'lfo' else 2e-6, reltol=1e-4)
    if j == 'lfo': return run('.options method=trap')
    gear = '.options reltol=1e-4 abstol=1e-9 vntol=1e-6 itl4=200 method=gear cshunt=1e-13'
    if k.get('Reverb') == 1: return run(gear)   # with trap it stops there
    for o in ('.options reltol=1e-4 method=trap cshunt=1e-13', gear):
        try: return run(o)
        except RuntimeError: pass
    return run(gear.replace('reltol=1e-4', 'reltol=5e-5'))   # the full distortion needs this

def jazz_feed(j, k): return np.zeros(int(SR*(.5 if k else 3.2))) if j == 'lfo' else feed(SPANS[SPAN])[int(1.1*SR):int(1.9*SR)]

def jazz():
    """The Roland JC-120's two speakers and its oscillator against ngspice. About four minutes the first time."""
    jobs = [*((j, k) for j, (_, k) in enumerate(JAZZ)), ('lfo', {}), ('lfo', dict(Effect=2, Speed=1))]; out = {}
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(jazz_truth, jobs))
    for (j, k), (y0, _) in zip(jobs, refs):
        y, s = play(jazz_file(j), jazz_feed(j, k), 'jazz', **k)
        if j == 'lfo':
            def swing(z): z = z[len(z)//3:]; c = np.flatnonzero((z[:-1] < 7.5) & (z[1:] >= 7.5)); return [float(np.diff(c).mean()/SR*1e3), float(z.min()), float(z.max())]
            r = dict(engine=swing(y), ngspice=swing(y0)); print(f'oscillator {str(k or "Chorus"):40s} ms, lowest and highest volts: '+', '.join(f'{q} '+' '.join(f'{x:.2f}' for x in v) for q, v in r.items())); out[f'oscillator, {k or "Chorus"}'] = r; continue
        r = dict(esr=esr(y0, y), band=worst(y0, y), stuck=s['stuck'], worst_iterations=s['worst']); out[f'{JAZZ[j][0]}, {k or "start"}'] = r
        print(f"{JAZZ[j][0]} {str(k or 'start'):76s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  worst {s['worst']}, stuck {s['stuck']}")
    save('jazz', out)

VIBE = [dict(Speed=1, Intensity=1), dict(Speed=.7, Intensity=.7, Mode=1), dict(Speed=.9, Intensity=.4, Volume=1)]
CELL = {0: 1170, 8: 150, 12: 85, 20: 50, 28: 55, 36: 120, 44: 270, 52: 600, 58: 900}   # figure 8 of the paper that pedal.txt names, read by eye: kilohms of the first photocell at Intensity 10 and 4 Hz, 64 samples a sweep

def vibe_truth(a): k, u = a; return kept('box_vibe_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, deck(where('Uni-Vibe')/'pedal.txt', **k), step=4e-6, reltol=1e-4)

def vibe():
    """The Uni-Vibe against ngspice, lamp, photocells and oscillator included, and its first photocell against resistances measured in an original."""
    f = where('Uni-Vibe')/'pedal.txt'; u = feed(SPANS[SPAN]); u = u[:int(2.5*SR)]; out = {}
    with ProcessPoolExecutor(3) as ex: refs = list(ex.map(vibe_truth, [(k, u) for k in VIBE]))
    for k, (y0, took) in zip(VIBE, refs):
        y, s = play(f, u, 'vibe', **k); r = dict(esr=esr(y0, y), band=worst(y0, y), stuck=s['stuck'], worst_iterations=s['worst'], load=s['load'], ngspice_load=took/(len(u)/SR)); out[str(k)] = r
        print(f"{str(k):48s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  worst {s['worst']}, stuck {s['stuck']}")
    g = OUT/'vibe cell.txt'; g.write_text(f.read_text(encoding='utf-8').replace('.out OUT', '.out PRB').replace('K4 BULB', 'K4 PIN PRB BULB\nVPRB PIN 0 1\nRPRB PRB 0 1').replace(' S2=', ' S5=1 S2='), encoding='utf-8')   # a fifth cell like the first, with 1 V across it
    ohms = lambda n, **k: 1/play(g, np.zeros(int(n*SR)), 'vibe', **k)[0]-1
    lo, hi = 0., 1.
    for _ in range(12):                                                       # the knob position for 4 Hz
        at = (lo+hi)/2; r = ohms(4, Speed=at, Intensity=1)[2*SR:]; mid = np.sqrt(r.max()*r.min()); c = np.flatnonzero((r[1:] > mid) & (r[:-1] <= mid)); hz = SR*(len(c)-1)/(c[-1]-c[0])
        if abs(hz-4) < .02: break
        lo, hi = (at, hi) if hz < 4 else (lo, at)
    top = c[0]+np.argmax(r[c[0]:c[1]]); T = SR/hz; got = {int(k): float(r[int(top+k*T/64)]/1e3) for k in CELL}; still = float(ohms(1, Intensity=0)[-1]/1e3)
    out['cell'] = dict(speed=at, hz=hz, kilohms=got, paper=CELL, still=[still, 270]); print(f'first photocell at {hz:.2f} Hz (Speed {at:.2f}), Intensity 1: '+', '.join(f'{got[k]:.0f} ({v})' for k, v in CELL.items())+f' k, Intensity 0: {still:.0f} (270) k; the paper in brackets')
    save('vibe', out)

MUTRON = [dict(), dict(Gain=1, Drive=0, Mode=0), dict(Gain=.65, Peak=1, Range=0, LED=1), dict(Gain=.8, Peak=.2, Drive=0, Range=0, Mode=2)]

def mutron_truth(a): k, u = a; return kept('box_mutron_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, deck(where('Mu-Tron III')/'pedal.txt', **k)+[f'RLEAK{n} {n} 0 1e12' for n in ('R1C', 'R2C', 'E2')], step=4e-6, reltol=1e-4)   # the leaks: a node behind an open switch stops ngspice

def mutron():
    """The Mu-Tron III against ngspice, light and photocells included, and where its filter rests against 1/(2 pi R C)."""
    f = where('Mu-Tron III')/'pedal.txt'; u = feed(SPANS[SPAN]); u = u[:int(1.8*SR)]; out = {}
    with ProcessPoolExecutor(4) as ex: refs = list(ex.map(mutron_truth, [(k, u) for k in MUTRON]))
    for k, (y0, took) in zip(MUTRON, refs):
        y, s = play(f, u, 'mutron', **k); r = dict(esr=esr(y0, y), band=worst(y0, y), stuck=s['stuck'], worst_iterations=s['worst'], load=s['load'], ngspice_load=took/(len(u)/SR)); out[str(k)] = r
        print(f"{str(k or 'start'):60s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  worst {s['worst']}, stuck {s['stuck']}")
    click = np.zeros(SR); click[SR//2] = 1e-5; mA = (3.6*2+.063)/4.7; lit = 1/(1e-7+1/(17740*mA**-1.673+12540*mA**-.723))   # too soft to move the light
    if mA > 6.79/4.7: mA = 6.79/4.7; lit = 1/(1e-7+1/(17740*mA**-1.673+12540*mA**-.723))   # the op-amp stops there
    for drive, name, cell in ((1, 'Up', 1e7), (0, 'Down', lit)):
        for wide, nano in ((0, 1.8), (1, 4.0)):
            y, _ = play(f, click, 'mutron', Drive=drive, Range=wide, Peak=1, Gain=1); y = y[SR//2-8:]-y[SR//2-100]; h = abs(np.fft.rfft(y, 1<<19)); hz = float(np.argmax(h)*SR/(1<<19)); want = 1/(2*np.pi*nano*1e-9/(1/cell+1/220e3))
            out[f'rest, {name}, {("High", "Low")[wide]}'] = [hz, want]; print(f'filter at rest, Drive {name}, Range {("High", "Low")[wide]}: {hz:.0f} Hz, by formula {want:.0f}')
    save('mutron', out)

PORPOISE = [(0, .61, .5), (0, 1, .5), (.05, .392, 1), (.15, .61, .5), (.5, 0, .5), (1, 0, 0), (.75, .61, .5), (1, 1, .5)]   # Gravity, Time, Space: tremolo, slow pulses of a whistle, whistles, growls
def porpoise_truth(a): k, u = a; return kept('box_porpoise_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, deck(where('Special Porpoise')/'pedal.txt', **k), step=1e-6, reltol=1e-5)   # at 4e-6 its own whistles are .8 % sharp

def porpoise():
    """The Special Porpoise left to oscillate after a short note, against ngspice. Two runs drift apart, so not sample by sample: how fast it pulses, the pitch, the level and octave bands. The engine's step makes whistles about 1 % sharp, so the pitch with 2x is there too."""
    f = where('Special Porpoise')/'pedal.txt'; n = np.arange(3*SR); u = .04*np.sin(2*np.pi*110*n/SR)*((n > SR//20) & (n < SR//4)); out = {}; sets = [dict(Gravity=g, Time=t, Space=s, Volume=1) for g, t, s in PORPOISE]
    def top(z, rate, low, high): w = np.abs(np.fft.rfft((z-z.mean())*np.hanning(len(z)), 16*len(z))); hz = np.fft.rfftfreq(16*len(z), 1/rate); return float(hz[np.where((hz > low) & (hz < high), w, 0).argmax()])
    def look(y):
        z = y[SR:]-y[SR:].mean(); k = SR//1000; loud = np.sqrt(np.mean(z[:len(z)//k*k].reshape(-1, k)**2, 1)); p = np.abs(np.fft.rfft(z*np.hanning(len(z))))**2; hz = np.fft.rfftfreq(len(z), 1/SR)
        return dict(depth=float(20*np.log10(np.percentile(loud, 95)/np.percentile(loud, 5))), pulse=top(loud, 1000, 1, 200), tone=top(z, SR, 40, 12e3), rms=float(z.std()), bands=[float(10*np.log10(p[(hz > c/2**.5) & (hz < c*2**.5)].sum()/p.sum())) for c in 31.25*2.**np.arange(10)])
    with ProcessPoolExecutor(8) as ex: refs = list(ex.map(porpoise_truth, [(k, u) for k in sets]))
    for k, (y0, took) in zip(sets, refs):
        y, s = play(f, u, 'porpoise', **k); z = np.interp(np.arange(8*len(u))/8, np.arange(len(u)), u); fine = look(play(f, z, 'porpoise2', rate=8*SR, **k)[0][::8])['tone']; a, b = look(y), look(y0[:len(y)]); band = max(abs(p-q) for p, q in zip(a['bands'], b['bands']) if q > -30); r = f"Gravity {k['Gravity']}, Time {k['Time']}, Space {k['Space']}"   # bands 30 dB below the whole do not count
        out[r] = dict(engine=a, ngspice=b, double_rate_tone=fine, band=band, load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck']); pulse = f"pulses {a['pulse']:.2f} Hz (ngspice {b['pulse']:.2f}), {a['depth']:.0f} dB deep ({b['depth']:.0f}), " if b['depth'] > 6 else 'steady, '
        print(f"{r:36s} {pulse}strongest at {a['tone']:.0f} Hz ({b['tone']:.0f}; {fine:.0f} with 2x), {1e3*a['rms']:.1f} mV ({1e3*b['rms']:.1f}), worst octave band {band:.2f} dB, load {100*s['load']:.1f} %, stuck {s['stuck']}")
    save('porpoise', out)

def rebel_truth(a): k, u = a; return kept('box_insurgent_'+'_'.join(f'{q}{v}' for q, v in k.items()), u, deck(where('Insurgent')/'pedal.txt', **k), step=1e-6, reltol=1e-4)

def insurgent():
    """The Insurgent with a chord struck from near silence, and one a tenth as loud, against ngspice sample by sample: each cycle of the guitar starts its oscillator afresh, so two runs stay together. ngspice's counters stand still, so the octave switch is checked by counting edges."""
    f = where('Insurgent')/'pedal.txt'; g = feed(SPANS['second chord'])[int(1.1*SR):int(1.7*SR)].copy(); g[:480] *= np.linspace(0, 1, 480); out = {}; jobs = [(dict(Volume=1, Flux=x), v*g) for x, v in ((0, 1), (.5, 1), (.8, 1), (.95, 1), (1, 1), (.5, .1))]
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(rebel_truth, jobs))
    for (k, u), (y0, _) in zip(jobs, refs):
        y, s = play(f, u, 'insurgent', **k); y0 = y0[:len(y)]; r = f"Flux {k['Flux']}, chord at {abs(u).max():.2f} V"; out[r] = dict(esr=esr(y0, y), band=worst(y0, y), rms=[float(y.std()), float(y0.std())], stuck=s['stuck'])
        print(f"{r:28s} ESR {out[r]['esr']:.1e}, worst band {out[r]['band']:.2f} dB, {y.std():.3f} V rms ({y0.std():.3f}), stuck {s['stuck']}")
    raw = OUT/'insurgent raw.txt'; raw.write_text(f.read_text(encoding='utf-8').replace('.out OUT', '.out TOP'), encoding='utf-8')
    for flux in (0, .5, .95):
        a, b = (play(raw, g, 'insurgent', 4*SR, Flux=flux, Octave=o)[0] for o in (0, 1)); falls = int(((a[:-1] >= 4.4) & (a[1:] < 4.4)).sum()); turns = int(((b[:-1] < 4.4) != (b[1:] < 4.4)).sum()); out[f'octave {flux}'] = [falls, turns]; print(f'Flux {flux}: the gate falls {falls} times, the output an octave down turns {turns} times'); assert abs(falls-turns) < 2
    save('insurgent', out)

def hertz(volts, ohms, supply=9., vto=1.37, kp=150e-6, swing=.31, farads=100e-9):
    """The oscillator of a 4046 from its formula, read backwards: from the current to the volts on its control pin that it takes."""
    drive = np.geomspace(1e-9, 9, 200000); amps = kp/2*drive**2; over = drive+amps*ohms; soft = 2*1.5*.0259; x = over/soft
    return np.interp(volts, vto+soft*np.where(x > 30, x, np.log(np.expm1(np.minimum(x, 30)))), amps)/(farads*swing*supply)

def loop(edges, n, times, mod, track, supply=9.):
    """The loop of tests/logic.txt from one edge to the next, solved exactly in between: the voltage on the oscillator's control pin at the given times, and when its output rises."""
    from scipy.optimize import brentq
    table = np.linspace(0, supply, 90001); speeds = hertz(table, 1e3+track, supply); spots, weights = np.polynomial.legendre.leggauss(8)
    tau = (100e3+mod)*10e-6; share = 100e3/(100e3+mod); now = cap = phase = 0.; state, count = -1, 0; out = np.zeros(len(times)); rises = []; done = 0; edges = [*edges, times[-1]+1/SR]
    def volts(t):                                                          # the control pin t after the last edge
        return cap+0*t if state == 0 else (e := supply*(state > 0))+(cap-e)*share*np.exp(-t/tau)
    def turned(t):                                                         # how far the oscillator has gone in that time
        return t/2*(weights @ np.interp(volts(t/2*(1+spots)), table, speeds))
    for edge in edges:
        while True:
            left = ((.5 if phase < .5 else 1.5)-phase); span = edge-now; mine = turned(span) >= left; t = span
            if mine: t = brentq(lambda t: turned(t)-left, 0, span, xtol=1e-13)
            upto = np.searchsorted(times, now+t); out[done:upto] = volts(times[done:upto]-now); done = upto
            phase = .5 if mine else (phase+turned(t))%1
            if state: e = supply*(state > 0); cap = e+(cap-e)*np.exp(-t/tau)
            now += t
            if not mine: state = min(state+1, 1); break
            rises.append(now); count += 1
            if count == n: count = 0; state = max(state-1, -1)
    return out, np.array(rises)

def logic():
    """Logic against its formulas, a phase-locked loop against one solved from edge to edge, an oscillator made of a Schmitt gate, and a Schmitt trigger against its own output through the divider that feeds it back."""
    out = {}; f = HERE/'tests/trigger.txt'; n = 2*SR; u = np.interp(np.arange(n), [0, .25*n, .75*n, n], [0, -1, 1, 0])
    def show(name, a, b): out[name] = [a, b]; print(f'{name}: {a:.4f}, should be {b:.4f}')
    for bias, mean in ((0, 5), (1, 4)):
        v = rest(f, Bias=bias); y, s = play(f, u, 'trigger', Bias=bias); assert abs(y[0]-v['OUT']) < 1e-3 and not s['stuck']
        print(f"trigger at rest with its minus input at {mean} V: output {v['OUT']:.3f} V")
        for k in np.flatnonzero(np.diff(y > 4.5)): was = y[k-9]; show(f'trigger from {was:.2f} V turns over at, volts', mean+u[k], 4.5+(was-4.5)/48)
    f = HERE/'tests/logic.txt'; n = 2*SR; chip = OUT/'chip.txt'; gate = HERE/'tests/schmitt.txt'
    def rate(y): k = np.flatnonzero((y[:-1] < 4.5) & (y[1:] >= 4.5)); t = k+(4.5-y[k])/(y[k+1]-y[k]); return SR*(len(t)-1)/(t[-1]-t[0])
    for slow in (1, .3, .1, .03, .01):                                        # a NAND gate with Schmitt trigger inputs that feeds itself through a resistor and a capacitor
        want = 1/((500+max(50e3*slow, .02))*100e-9*np.log(.61/.41*.59/.39))
        for listen in (0, 1): y, s = play(gate, np.full(n, 9.), 'schmitt', Slow=slow, Listen=listen); assert not s['stuck']; show(f"Schmitt oscillator, Slow {slow}{', halved' if listen else ''}: Hz", rate(y[SR//4:]), want/(1+listen))
    for supply, want in ((15, 848), (10, 659), (5, 246)):                  # TI's data sheet, figure 4: 10 k, 100 nF, half the supply on the control pin
        chip.write_text(f.read_text().replace('V1 VCC 0 9', f'V1 VCC 0 {supply}').replace('R2 PIN T 1k', 'R2 PIN T 10k')); y, _ = play(chip, np.full(n, supply/2), 'logic', Drive=1, Track=0); mine = rate(y[SR//4:]*9/supply)
        out[f'CD4046 at {supply} V'] = [mine, want]; print(f'CD4046 at {supply} V, 10 k and 100 nF: {mine:.0f} Hz, {want} in the data sheet')
    for volts, track in ((8, 0), (5, 0), (5, .5), (3, 1), (2, 1), (1.4, 0)):
        want = hertz(volts, 1e3+max(track*10e3, .02))
        for listen, part in ((0, 1), (2, 2), (3, 4))[:3 if want > 9 else 1]: y, s = play(f, np.full(n, float(volts)), 'logic', Drive=1, Track=track, Listen=listen); show(f'{volts} V, Track {track}, output {listen}: Hz', rate(y[SR//4:]), want/part)
    beat = 480; u = np.where(np.arange(2*n)%beat < beat//2, 0., 9.); edges = (np.arange(beat//2, 2*n, beat)-.5)/SR; t = np.arange(2*n)/SR
    for many, mod, track in [(k, .1, .2) for k in range(1, 10)]+[(3, 0, .2), (3, .5, .2), (1, .1, 1), (9, .1, .05)]:
        knobs = dict(Harmony=many-1, Mod=mod, Track=track); y, s = play(f, u, 'loop', **knobs); control, _ = play(f, u, 'loop', Listen=1, **knobs); exact, rises = loop(edges, many, t, max(mod*100e3, .02), track*10e3); assert not s['stuck']
        k = np.flatnonzero((y[:-1] < 4.5) & (y[1:] >= 4.5)); mine = (k+(4.5-y[k])/(y[k+1]-y[k]))/SR; late = 1e6*abs(mine[:len(rises)]-rises[:len(mine)])
        assert abs(len(mine)-len(rises)) < 2; name = f'times {many}, Mod {mod}, Track {track}'
        if mod == .1: show(name+': Hz', rate(y[-SR:]), many*SR/beat)   # with less it hunts to and fro, with more it is still on its way
        print(f'{name} against the loop solved from edge to edge: edges {np.median(late):.0f} us apart, at most {late.max():.0f}; control voltage {1e3*abs((control-exact)[:len(t)//960*960].reshape(-1, 960).mean(1)).max():.2f} mV at most, averaged over 20 ms')
        out[f'loop {many} {mod} {track}'] = [float(np.median(late)), float(late.max())]
    save('logic', out)

COILS = {'tests/coils.txt': [dict(Drive=1), dict(Drive=.3)], 'tests/core.txt': [dict(Drive=1), dict(Drive=.3)], 'tests/hysteresis.txt': [dict(Drive=1), dict(Drive=.3), dict(Drive=.05)], 'pedals/Fuzzes/Transformer Octave/pedal.txt': [dict(), dict(Boost=1), dict(Octave=0)], 'pedals/Fuzzes/Maestro Brassmaster/pedal.txt': [dict(), {'Brass EQ': 1}, {'Harmonic': 1, 'Sense': 1}, {'Harmonic': 1, 'Brass EQ': 1, 'Sense': .3, 'Bass': 1, 'Brass': 1}], 'pedals/Modulation/Ring Modulator/pedal.txt': [dict(), dict(Mix=1, Frequency=.9)], 'tests/iron.txt': [dict(Volume=1)]}

AMP = where('5E3 Iron')/'fender-5e3-iron.cir'
def iron():
    """tests/iron.txt with the amp's netlist written into it, as the plugin does when it saves a project."""
    OUT.mkdir(parents=True, exist_ok=True); f = OUT/'iron.txt'; f.write_text((HERE/'tests/iron.txt').read_text(encoding='utf-8').replace('.amp\n', f'.spice "{AMP.name}"\n{AMP.read_text(encoding="utf-8")}.endspice\n'), encoding='utf-8'); return f

def coil_truth(a):
    n, k, u = a; f = HERE/n
    if 'iron' in n:                                                          # the amp's own netlist, with its three transformer coils on a core
        c = AMP; w = {l.split()[0]: l.split()[1:3]+[old.dk.num(l.split()[3])] for l in c.read_text(encoding='utf-8').splitlines() if re.match('L[12S] ', l)}; m = re.search(r'\.model SMALL CORE (.*)', f.read_text())[1].split()
        d = [l for l in native(c, **k) if not re.match('R?L[12S]s? ', l)]+core(['K1', 'L2', 'L1', 'LS', '1', 'SMALL'], w, {'SMALL': ('CORE', m)})+re.findall(r'(?m)^CW.*', f.read_text()); d[1] = '.options reltol=.001 method=trap cshunt=1e-13'
    else: d = deck(f, **k)
    return kept('box_coil_'+re.sub(r'\W+', '_', n)+'_'.join(f'{q}{v}' for q, v in k.items()), u, d, step=1e-6 if 'Ring' in n else 2e-6, reltol=1e-5 if n in ('tests/coils.txt', 'tests/core.txt', 'tests/hysteresis.txt') else 1e-4)

def coils():
    """Coupled coils and cores that saturate against ngspice, alone and in the pedals that have them."""
    from scipy.signal import resample_poly
    guitar = feed(SPANS[SPAN]); soft = guitar[int(1.45*SR):int(1.75*SR)].copy(); soft[:480] *= np.sin(np.linspace(0, np.pi/2, 480))**2   # from silence: a core with hysteresis remembers how it began
    jobs = [(n, k, guitar[int(1.1*SR):int(1.65*SR)] if 'iron' in n else soft if 'hyst' in n else guitar[int(1.1*SR):int(1.9*SR)]) for n, l in COILS.items() for k in l]; out = {}
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(coil_truth, jobs))
    for (n, k, u), (y0, took) in zip(jobs, refs):
        if 'Ring' in n: y, s = play(HERE/n, resample_poly(u, 4, 1), 'coil', 4*SR, **k); y = resample_poly(y, 1, 4)   # one solve for each sample, so that the oscillator is not late against the guitar
        else: y, s = play(HERE/n if 'iron' not in n else iron(), u, 'coil', **k)
        if 'hyst' in n: y0, y = (np.pad(x, (SR//2, 0)) for x in (y0, y))                     # esr() and worst() leave out the start of a clip, and this one is short
        r = dict(esr=esr(y0, y), band=worst(y0, y), load=s['load'], ngspice_load=took/(len(u)/SR), stuck=s['stuck'], worst_iterations=s['worst'], iterations=s['iterations']); n = n.split('/')[-2] if n.endswith('/pedal.txt') else Path(n).stem; out[f'{n}, {k or "start"}'] = r
        print(f"{n:18s} {str(k or 'start'):28s} ESR {r['esr']:.1e}  worst band {r['band']:.3f} dB  peak {abs(y).max():.2f} V (ngspice {abs(y0).max():.2f})  load {100*s['load']:.1f} %  (ngspice {100*r['ngspice_load']:.0f} %)  {s['iterations']:.2f} iterations, worst {s['worst']}, stuck {s['stuck']}")
    save('coils', out)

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

GUITARS = {'Single coil': (2.4, 6e3, 610e-12, 125e3), 'Humbucker': (4.4, 8e3, 630e-12, 250e3), 'Hot humbucker': (8, 16e3, 650e-12, 250e3)}   # those of src/box.h: henries, ohms, farads with the cable, volume and tone pots side by side
WINDING, TREBLE = 130e-12, 22e-9                                           # those of src/engine.h: the pickup's share of the farads, and the capacitor at the tone pot
DOWN = (.6, .3)                                                            # a guitar's volume and tone, both turned down a good way

def parts(guitar, n, volume=1, tone=1):
    """A guitar's own parts from its pickup's voltage, EMF, to node n: the winding, a volume pot, a tone pot with its capacitor, and the cable. A measured one also has a leak across the winding, in siemens, and metal in the pickup: its share of the inductance and the frequency above which currents in it take that away."""
    (L, R, C, P), (loss, iron, edge) = guitar[:4], guitar[4:] or (0, 0, 1e4); w = taper(volume); some = lambda r: repr(float(max(2*P*r, .02))); m = L*iron
    return (f'LMETAL EMF WOUND {m!r}\nRMETAL EMF WOUND {2*np.pi*edge*m!r}\nRLOSS PICKUP EMF {1/loss!r}\n' if iron else '')+f'LGUITAR {"WOUND" if iron else "EMF"} COIL {L-m!r}\nRGUITAR COIL PICKUP {R!r}\nCWINDING PICKUP {"EMF" if iron else 0} {WINDING!r}\nRTONE PICKUP TREBLE {some(taper(tone))}\nCTONE TREBLE 0 {TREBLE!r}\nRVOLUME1 PICKUP {n} {some(1-w)}\nRVOLUME2 {n} 0 {some(w)}\nCCABLE {n} 0 {C-WINDING!r}\n'

def wired(file, guitar, volume=1, tone=1):
    """The same pedal with the guitar's own parts in front of it, and nothing else: no interface, no loading setting."""
    raw = Path(file).read_text(encoding='utf-8'); inp = re.search(r'(?mi)^\.in\s+(\S+).*$', raw); head = lambda n: '.in EMF\n'+parts(guitar, n, volume, tone)
    if inp: raw = raw.replace(inp[0], head(inp[1]).rstrip('\n'), 1)
    def netlist(m):
        s = (Path(file).parent/m[1]).read_text(encoding='utf-8'); v = re.search(r'(?mi)^\.input\s+(\S+)', s)[1]; a, b = re.search(rf'(?mi)^{v}\s+(\S+)\s+(\S+)', s).groups(); assert b == '0', f'{file}: the input is not to ground'
        return f'.spice "{m[1]}"\n{s}\n.endspice\n'+('' if inp else head(a))
    return re.sub(r'(?mi)^\.circuit "(.*)"\s*$', netlist, raw)

def heard(u, guitar, rate):
    """What an interface of 1 megohm hears from that guitar with both pots full up, worked out by frequency."""
    L, R, C, P = guitar; n = 2*len(u); s = 2j*np.pi*np.fft.rfftfreq(n, 1/rate); return np.fft.irfft(np.fft.rfft(u, n)/(1+(s*L+R)*(s*C+1/(2*P)+s*TREBLE/(1+2*P*s*TREBLE)+1e-6)), n)[:len(u)]

def pickup_truth(a):
    n, k, g, at = a; f = OUT/f'wired {n} {g} {at}.txt'; t = wired(where(n)/'pedal.txt', GUITARS.get(g, MEASURED), *at); u = feed(SPANS[SPAN])[int(1.1*SR):int(2.3*SR)]
    f.write_text(t if re.search(r'(?m)^\.out OUT\b', t) else re.sub(r'\bOUT\b', 'OUT_', t), encoding='utf-8')   # deck() calls the output OUT, so no other node may have that name
    d = deck(f, **k); d[1] += ' rshunt=1e12' if n == 'Argus R1' else ''      # a capacitor at an open switch
    return kept(f'box_guitar_{n}_{g}_'+'_'.join(map(str, [*at, *k.values()])), u, d, step=2e-6, reltol=1e-4)

def pickup():
    """Pickup loading: what an interface heard from a guitar with both pots full up, played with the setting on, against the guitar wired straight into the pedal, its pots where they are said to be. In ngspice for the pedals that load it most, in the engine for all."""
    from scipy.signal import resample_poly
    OUT.mkdir(parents=True, exist_ok=True); u = feed(SPANS[SPAN])[int(1.1*SR):int(2.3*SR)]; arg = lambda g, at: 'pickup='+':'.join(map(repr, [*GUITARS[g], *at])); out = {}; full = (1, 1)
    jobs = [('Kewpie Fuzz', {'1979': 0}, g, full) for g in GUITARS]+[(n, {}, 'Humbucker', full) for n in ('Silicon Bender', 'Percolator R1', 'Arkaim R1', 'Argus R1', 'Fuzz Face', 'Fuzz Factory')]
    jobs += [(n, k, 'Humbucker', at) for n, k in (('Kewpie Fuzz', {'1979': 0}), ('Silicon Bender', {})) for at in ((.8, 1), (.5, 1), (1, 0), DOWN)]
    with ProcessPoolExecutor(7) as ex: refs = list(ex.map(pickup_truth, jobs))
    for (n, k, g, at), (y0, _) in zip(jobs, refs):
        f = where(n)/'pedal.txt'; x = heard(u, GUITARS[g], SR); y, s = play(f, x, 'pickup', extra=[arg(g, at)], **k); off, _ = play(f, x, 'pickup', **k); r = dict(esr=esr(y0, y), band=worst(y0, y), without=esr(y0, off), band_without=worst(y0, off), stuck=s['stuck']); where_ = '' if at == full else f', volume {at[0]}, tone {at[1]}'; out[f'{n}, {g}{where_}'] = r
        print(f"{n:16s} {g+where_:35s} against ngspice: ESR {r['esr']:.1e}, worst band {r['band']:.3f} dB. Without the setting {r['without']:.1e}, {r['band_without']:.1f} dB. stuck {s['stuck']}")
    q = resample_poly(u[:SR//2], 4, 1); bad = 0                            # at 192 kHz the engine adds no filters, so both ways must give the same numbers
    def one(job):
        f, g, at = job; n = f.parent.name; tag = f'{n} {g} {at[0]}'; w = OUT/f'wired all {tag}.txt'; w.write_text(wired(f, GUITARS[g], *at), encoding='utf-8'); guitar = OUT/f'guitar {tag}.txt'
        guitar.write_text(wired_alone(GUITARS[g])); x, _ = play(guitar, q, f'heard {tag}', 4*SR); a, _ = play(w, q, f'wired {tag}', 4*SR); b, s = play(f, x, f'loaded {tag}', 4*SR, extra=[arg(g, at)]); w.unlink(); guitar.unlink()
        return n, g+('' if at == full else f', volume {at[0]}, tone {at[1]}'), float(((a-b)**2).sum()/(a**2).sum()), s['stuck']
    files = sorted((HERE/'pedals').glob('*/*/pedal.txt'))
    with ThreadPoolExecutor(6) as pool: rows = list(pool.map(one, [(f, g, at) for f in files for g in GUITARS for at in (full, DOWN)]))
    for n, g, e, stuck in sorted(rows, key=lambda r: -r[2])[:8]: print(f'{n:22s} {g:35s} against the same engine with the guitar wired in: ESR {e:.1e}, stuck {stuck}')
    out['every pedal, worst'] = max(r[2] for r in rows); print(f'{len(files)} pedals, {len(GUITARS)} guitars'); save('pickup', out)

def wired_alone(guitar, volume=1, tone=1, load=(1e6, 0)):
    """The guitar into an interface of 1 megohm, or of other ohms and farads."""
    return '.pedal "Guitar"\n.in EMF\n.out IN\n'+parts(guitar, 'IN', volume, tone)+f'RINTERFACE IN 0 {load[0]!r}\n'+(f'CINTERFACE IN 0 {load[1]!r}\n' if load[1] else '')

MEASURED = (4.1, 7.6e3, 610e-12, 2.6e5, 1e-6, .3, 5e3); LOAD = (8.2e5, 2.3e-10)   # a guitar as the measuring program tells it, with the leak and the metal; what its box and the interface load it with

def live():
    """The guitar measured live: what an interface heard with the guitar's knobs where they are, played as that guitar, against the guitar wired straight into the pedal: in ngspice for four fuzzes, in the engine for every pedal."""
    from scipy.signal import resample_poly
    OUT.mkdir(parents=True, exist_ok=True); u = feed(SPANS[SPAN])[int(1.1*SR):int(2.3*SR)]; q = resample_poly(u, 4, 1); out = {}
    jobs = [(n, k, 'Measured', at) for n, k in (('Kewpie Fuzz', {'1979': 0}), ('Silicon Bender', {}), ('Percolator R1', {}), ('Arkaim R1', {})) for at in ((1, 1), (.5, 1), DOWN)]
    with ProcessPoolExecutor(6) as ex: refs = list(ex.map(pickup_truth, jobs))
    for (n, k, g, at), (y0, _) in zip(jobs, refs):
        guitar = OUT/'guitar live.txt'; guitar.write_text(wired_alone(MEASURED, *at, LOAD)); x = resample_poly(play(guitar, q, 'heard live', 4*SR)[0], 1, 4); guitar.unlink(); f = where(n)/'pedal.txt'; off, _ = play(f, x, 'live', **k)
        y, s = play(f, x, 'live', extra=['pickup='+':'.join(map(repr, [*MEASURED[:4], *at])), 'live='+':'.join(map(repr, [*MEASURED[4:], *LOAD]))], **k); r = dict(esr=esr(y0, y), band=worst(y0, y), without=esr(y0, off), band_without=worst(y0, off), stuck=s['stuck']); out[f'{n}, volume {at[0]}, tone {at[1]}'] = r
        print(f"{n:16s} volume {at[0]}, tone {at[1]}: against ngspice ESR {r['esr']:.1e}, worst band {r['band']:.3f} dB. Without the guitar {r['without']:.1e}, {r['band_without']:.1f} dB. stuck {s['stuck']}")
    q = q[:2*SR]
    def one(job):
        f, name, g, at = job; n = f.parent.name; tag = f'{n} {name} {at}'; w, guitar = OUT/f'wired live {tag}.txt', OUT/f'guitar live {tag}.txt'; w.write_text(wired(f, g, *at), encoding='utf-8'); guitar.write_text(wired_alone(g, *at, LOAD)); rich = g[4:] or (0, 0, 1e4)
        extra = ['pickup='+':'.join(map(repr, [*g[:4], *at])), 'live='+':'.join(map(repr, [*rich, *LOAD]))]
        x, _ = play(guitar, q, f'heard live {tag}', 4*SR); a, _ = play(w, q, f'wired live {tag}', 4*SR); b, s = play(f, x, f'live {tag}', 4*SR, extra=extra); c, _ = play(f, x, f'plain {tag}', 4*SR); w.unlink(); guitar.unlink()
        return n, f'{name}, volume {at[0]}, tone {at[1]}', esr(a, b), s['stuck'], esr(a, c), bool(np.isfinite(b).all())
    files = sorted((HERE/'pedals').glob('*/*/pedal.txt'))
    with ThreadPoolExecutor(6) as pool: rows = list(pool.map(one, [(f, name, g, at) for f in files for name, g in (('Humbucker', GUITARS['Humbucker']), ('Measured', MEASURED)) for at in ((1, 1), DOWN, (.1, 1), (0, 1))]))
    heard_ = [r for r in rows if 'volume 0,' not in r[1]]; rows.sort(key=lambda r: -r[2]); heard_.sort(key=lambda r: -r[2])
    for n, g, e, stuck, plain, fine in heard_[:8]: print(f'{n:22s} {g:35s} against the same engine with the guitar wired in: ESR {e:.1e}, without the guitar {plain:.1e}, stuck {stuck}')
    print(f"{len(files)} pedals. Stuck: {sum(r[3] for r in rows)}. Not a number: {sum(not r[5] for r in rows)}. Volume at 0, worst ESR {max(r[2] for r in rows if 'volume 0,' in r[1]):.1e}")
    out['every pedal, worst'] = heard_[0][2]; out['stuck'] = sum(r[3] for r in rows); save('live', out)

def loud():
    """Every pedal with a guitar at its normal level, three times that and a fifth: no sample may be left without a solution."""
    u = np.concatenate([np.zeros(SR//5), feed(SPANS['second chord'])[:2*SR]]); files = sorted((HERE/'pedals').glob('*/*/pedal.txt')); left = 0
    def one(job): f, g = job; y, s = play(f, g*u, f'loud {f.parent.name} {g}'); return f.parent.name, g, s['stuck'], s['worst'], np.isfinite(y).all(), abs(y).max()
    with ThreadPoolExecutor(6) as pool:
        for n, g, stuck, worst, fine, top in pool.map(one, [(f, g) for f in files for g in (.2, 1, 3)]):
            if stuck or not fine: left += 1; print(f'BAD {n} at {g} times: {stuck} samples unsolved, peak {top:.3g} V')
    print(f'{len(files)} pedals at three levels: '+('every sample solved' if not left else f'{left} runs with unsolved samples')); sys.exit(left > 0)

def save(name, x): (HERE/'results').mkdir(exist_ok=True); (HERE/'results'/f'{name}.json').write_text(json.dumps(x, indent=1))

if __name__ == '__main__': globals()[sys.argv[1]]()
