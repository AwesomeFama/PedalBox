"""The engine's formulas for transistors, JFETs and diodes, and the search for the numbers in a .model line that make them follow measured points."""
import re
from pathlib import Path
import numpy as np
from scipy.optimize import least_squares

KB, WARM = 8.617333262e-5, 300.15                                         # the engine works at 27 degrees, whatever the room
SUFFIX = {'f': 1e-15, 'p': 1e-12, 'n': 1e-9, 'u': 1e-6, 'm': 1e-3, 'k': 1e3, 'meg': 1e6, 'g': 1e9}
TYPES = {'npn': 'NPN', 'pnp': 'PNP', 'njf': 'NJF', 'pjf': 'PJF', 'diode': 'D'}

def number(s):
    m = re.fullmatch(r'([-+]?[\d.]+(?:e[-+]?\d+)?)(meg|[fpnumkg])?[a-z]*', s.lower()); return float(m[1])*SUFFIX.get(m[2], 1)

def text(x):
    if x == 0: return '0'
    for s, f in (('', 1), ('m', 1e-3), ('u', 1e-6), ('n', 1e-9), ('p', 1e-12), ('f', 1e-15)):
        if abs(x) >= f*.9995: return f'{x/f:.4g}{s}' if abs(x) < 1e4 else f'{x:.4g}'
    return f'{x:.4g}'

def numbers(s): return {k.upper(): number(v) for k, v in re.findall(r'(\w+)\s*=\s*(\S+)', s)}

def models(kind):
    """Every model of a type in the pedals: name, the pedal it is in, its numbers."""
    for f in sorted((Path(__file__).resolve().parent.parent/'pedals').rglob('*')):
        if f.suffix not in ('.txt', '.cir'): continue
        for name, t, rest in re.findall(r'(?im)^\.model\s+(\S+)\s+([a-z]+)\s*\(?([^)\n;*#]*)', f.read_text(encoding='utf-8', errors='replace')):
            if t.upper() == TYPES[kind]: yield name, f.parent.name, numbers(rest)

# name: where the search starts and stays if the measurement says nothing about it, how freely it moves (natural logarithm), its lowest and highest value
BIPOLAR = {'IS': (1e-14, 9, 1e-20, 1e-3), 'BF': (100, 1.5, 1, 1e5), 'NF': (1.0, .05, .8, 2.5), 'ISE': (1e-12, 9, 1e-20, 1e-3), 'NE': (1.7, .3, 1.1, 4), 'IKF': (.1, 1.5, 1e-4, 10), 'VAF': (80, 1.2, 3, 2000),
           'BR': (4, 1.5, .05, 1000), 'ISC': (1e-12, 9, 1e-20, 1e-3), 'NC': (1.7, .3, 1, 4), 'RB': (50, 1, .1, 3000), 'RE': (.5, .7, .01, 30), 'RC': (2, .7, .01, 100), 'LEAK': (1e9, 4, 1e4, 1e13)}
GERMANIUM = {'IS': 1e-6, 'ISE': 1e-8, 'ISC': 1e-7, 'BF': 60, 'BR': 10, 'RB': 20, 'IKF': .05}
JFET = {'VTO': (1.5, 1.5, .05, 12), 'BETA': (1e-3, 2, 1e-6, .1), 'LAMBDA': (5e-3, 1, 1e-5, .3), 'RS': (10, 1, .1, 500), 'RD': (10, 1, .1, 500), 'IS': (1e-14, 9, 1e-20, 1e-6), 'N': (1, .08, .8, 2.5)}
FIXED = 'VAR', 'IKR'                                                      # taken from the present model, with the rest fitted round them
DIODE = {'IS': (1e-8, 12, 1e-32, 1e-3), 'N': (1.4, .4, .8, 4), 'RS': (5, 1.5, .01, 1000), 'LEAK': (1e8, 5, 1e3, 1e13)}
TABLE = {'npn': BIPOLAR, 'pnp': BIPOLAR, 'njf': JFET, 'pjf': JFET, 'diode': DIODE}

def grown(i, n, kelvin, gap):
    """A saturation current of 27 degrees at another temperature, SPICE's rule."""
    r = kelvin/WARM; return i*r**(3/n)*np.exp((r-1)*gap/(n*KB*kelvin))

def expo(x): x = np.minimum(x, 200.); return np.exp(x)

def bare(kind, m, v, kelvin, gap):
    """Currents into the collector and the base (drain and gate) and their slopes, for the voltages base-emitter and base-collector of the bare junctions."""
    vt = KB*kelvin; a, b = v
    if kind == 'diode':
        i, n = grown(m['IS'], m['N'], kelvin, gap), m['N']*vt; e = i*expo(a/n); return np.stack([e-i, 0*a]), np.array([[e/n, 0*a], [0*a, 0*a]])
    if kind in ('npn', 'pnp'):
        i, nf, nr = grown(m['IS'], 1, kelvin, gap), m['NF']*vt, m.get('NR', m['NF'])*vt; ef, er = i*expo(a/nf), i*expo(b/nr); f, r, gf, gr = ef-i, er-i, ef/nf, er/nr
        va, vr, kf, kr = [1/m[k] if m.get(k) else 0 for k in ('VAF', 'VAR', 'IKF', 'IKR')]; q1 = 1/(1-b*va-a*vr); w = np.sqrt(np.maximum(1+4*(f*kf+r*kr), 1e-12)); h = (1+w)/2; qb = q1*h; da, db = q1*(gf*kf/w+q1*vr*h), q1*(gr*kr/w+q1*va*h)
        t = (f-r)/qb; ta, tb = (gf-t*da)/qb, (-gr-t*db)/qb; ne, nc = m['NE']*vt, m['NC']*vt; ie, ic = grown(m['ISE'], m['NE'], kelvin, gap), grown(m['ISC'], m['NC'], kelvin, gap); xe, xc = ie*expo(a/ne), ic*expo(b/nc)
        be, bc = f/m['BF']+xe-ie, r/m['BR']+xc-ic; ge, gc = gf/m['BF']+xe/ne, gr/m['BR']+xc/nc; return np.stack([t-bc, be+bc]), np.array([[ta, tb-gc], [ge, gc]])
    i, n = grown(m['IS'], m['N'], kelvin, gap), m['N']*vt; es, ed = i*expo(a/n), i*expo(b/n); fwd = a >= b; u = abs(a-b); g = np.maximum((np.where(fwd, a, b))+m['VTO'], 0)   # VTO is kept as a positive number here
    y = np.minimum(g, u); k = m['BETA']*(1+m['LAMBDA']*u); z = y*(2*g-y); s = np.where(fwd, 1., -1.); d = k*z; gm = 2*k*y; gd = 2*k*(g-y)+m['LAMBDA']*m['BETA']*z
    return np.stack([s*d-(ed-i), es-i+ed-i]), np.array([[np.where(fwd, gm+gd, gd), np.where(fwd, -gd, -(gm+gd))-ed/n], [es/n, ed/n]])

def leads(kind, m):
    if kind == 'diode': return 0, 0, m['RS']
    return (m['RD'], 0, m['RS']) if kind in ('njf', 'pjf') else (m['RC'], m['RB'], m['RE'])

def currents(kind, m, vce, vbe, kelvin, gap):
    """Currents into the collector and the base for voltages at the pins (a diode: anode current, anode-cathode voltage vce), and their slopes to vce and vbe."""
    rc, rb, re = leads(kind, m); v = np.array([vce, 0*vce]) if kind == 'diode' else np.array([vbe, vbe-vce]); pins = v.copy()
    R = np.array([[re, 0], [0, 0]]) if kind == 'diode' else np.array([[re, rb+re], [-rc, rb]])                                                      # what the leads' resistances take off the two junctions for each ampere
    x = np.minimum(v, .15 if gap < .8 else .6)
    if kind == 'diode': x[1] = 0
    for _ in range(300):
        i, G = bare(kind, m, x, kelvin, gap); f = x+np.einsum('ab,bk->ak', R, i)-pins; J = np.einsum('ab,bck->ack', R, G)+np.eye(2)[:, :, None]
        det = J[0, 0]*J[1, 1]-J[0, 1]*J[1, 0]; d = np.stack([(J[1, 1]*f[0]-J[0, 1]*f[1])/det, (J[0, 0]*f[1]-J[1, 0]*f[0])/det]); big = abs(d).max(0); x = x-d*np.where(big > .05, .05/np.maximum(big, 1e-30), 1)
        if big.max() < 1e-11: break
    i, G = bare(kind, m, x, kelvin, gap); J = np.einsum('ab,bck->ack', R, G)+np.eye(2)[:, :, None]; S = np.einsum('abk,bck->ack', G, np.moveaxis(np.linalg.inv(np.moveaxis(J, 2, 0)), 0, 2))   # slopes to the two junction voltages at the pins
    if kind == 'diode': S = np.array([[S[0, 0], 0*vce], [0*vce, 0*vce]])
    else: S = np.stack([-S[:, 1], S[:, 0]+S[:, 1]], 1)
    if 'LEAK' in m:                                                       # ohms between collector and base, or across the diode
        g = 1/m['LEAK']
        if kind == 'diode': i = i+np.stack([vce*g, 0*vce]); S[0, 0] = S[0, 0]+g
        else: w = (vce-vbe)*g; i = i+np.stack([w, -w]); S = S+g*np.array([[1, -1], [-1, 1]])[:, :, None]
    return i, S

def driven(kind, m, vce, ib, kelvin, gap):
    """The base voltage and collector current when a current is pushed into the base."""
    lo, hi = np.full_like(vce, -12.), np.full_like(vce, 3.)
    for _ in range(60): mid = (lo+hi)/2; up = currents(kind, m, vce, mid, kelvin, gap)[0][1] > ib; hi = np.where(up, mid, hi); lo = np.where(up, lo, mid)
    return currents(kind, m, vce, mid, kelvin, gap)[0][0], mid

def complete(kind, m, gap):
    """A model line with everything the formulas need; what the line leaves out is as the engine takes it."""
    plain = {'NF': 1, 'BF': 100, 'ISE': 0, 'NE': 1.5, 'IKF': 1e9, 'VAF': 1e9, 'BR': 1, 'ISC': 0, 'NC': 2, 'RB': 0, 'RE': 0, 'RC': 0, 'IS': 1e-16} if kind in ('npn', 'pnp') else {'VTO': -2, 'BETA': 1e-4, 'LAMBDA': 0, 'RS': 0, 'RD': 0, 'IS': 1e-14, 'N': 1} if kind != 'diode' else {'IS': 1e-14, 'N': 1, 'RS': 0}
    out = {**plain, **m}
    if kind in ('njf', 'pjf'): out['VTO'] = -out['VTO']
    return out

def fit(kind, points, kelvin, germanium, start=None, low=0, high=1):
    """points: columns ic, ib, vce, vbe (a PNP's and a P channel's turned round, so that all are as for an NPN) and the uncertainty of ic, ib and the voltages. low, high: the collector currents that matter."""
    gap = .67 if germanium else 1.11; ic, ib, vce, vbe, si, sb, sv = np.array(points).T; table = {k: list(v) for k, v in TABLE[kind].items()}
    if germanium and kind in ('npn', 'pnp'):
        for k, v in GERMANIUM.items(): table[k][0] = v
    if start:                                                              # the present model is where it starts and what it keeps
        for k, v in complete(kind, start, gap).items():
            if k in table and k in {x.upper() for x in start} and v > 0: table[k][0] = v
    if kind in ('njf', 'pjf'):                                             # a first guess from the points themselves: the square root of the current is a straight line
        on = (vce > .5*vce.max()) & (abs(ib) < 1e-7) & (ic > 1e-6); s, c = np.polyfit(vbe[on], np.sqrt(ic[on]), 1); table['VTO'][0], table['BETA'][0] = max(c/s, .06), s*s
    names = list(table); centre = np.log([table[k][0] for k in names]); free = np.array([table[k][1] for k in names]); bottom, top = np.log([table[k][2] for k in names]), np.log([table[k][3] for k in names])
    wide = np.clip((np.where((abs(ic) >= low) & (abs(ic) <= high), 1, 6)), 1, 6) if low > 0 or high < 1 else np.ones_like(ic)
    if kind == 'diode': ib = 0*ic; sb = np.ones_like(ic)
    fixed = {k: start[k] for k in FIXED if start and kind in ('npn', 'pnp') and start.get(k, 0) > 0}
    def values(q): return {**dict(zip(names, np.exp(q))), **fixed}
    def whiten(m):                                                         # a wrong voltage moves both currents together: the two errors of a point are untangled with the model's slopes
        _, S = currents(kind, m, vce, vbe, kelvin, gap); C = np.einsum('abk,cbk->ack', S*sv, S*sv); C[0, 0] += (si**2+(.01*ic)**2)*wide**2; C[1, 1] += (sb**2+(.01*ib)**2)*wide**2
        return np.moveaxis(np.linalg.inv(np.linalg.cholesky(np.moveaxis(C, 2, 0))), 0, 2)
    def miss(q, W):
        i, _ = currents(kind, values(q), vce, vbe, kelvin, gap); r = np.einsum('abk,bk->ak', W, np.stack([i[0]-ic, i[1]-ib])); r = np.sign(r)*np.sqrt(2*(np.sqrt(1+np.minimum(r*r, 1e24)/16)-1)*16)   # past four times the uncertainty a point counts less and less
        return np.append(np.nan_to_num(r, nan=1e6, posinf=1e6, neginf=-1e6).ravel(), (q-centre)/free)
    def coarse(q):                                                         # to get near: logarithms of the currents
        i, _ = currents(kind, values(q), vce, vbe, kelvin, gap); f = lambda x, s: np.arcsinh(x/(2*s)); r = np.stack([f(i[0], 3*si+1e-9)-f(ic, 3*si+1e-9), f(i[1], 3*sb+1e-10)-f(ib, 3*sb+1e-10)]); return np.append(np.nan_to_num(r, nan=50, posinf=50, neginf=-50).ravel()*5, (q-centre)/free)
    q = np.clip(least_squares(coarse, np.clip(centre, bottom+1e-6, top-1e-6), bounds=(bottom, top), x_scale=np.minimum(free, 1), max_nfev=150).x, bottom+1e-6, top-1e-6)
    for _ in range(4): W = whiten(values(q)); r = least_squares(miss, q, args=(W,), bounds=(bottom, top), x_scale=np.minimum(free, 1), max_nfev=80); q = np.clip(r.x, bottom+1e-9, top-1e-9)
    sure = np.sqrt(np.diag(np.linalg.pinv(r.jac.T@r.jac))); return values(q), dict(zip(names, sure)), {k: s < min(.5*f, .15) for k, s, f in zip(names, sure, free)}

def at_limit(kind, m, told):
    """What the measurement pushed as far as the search lets it go: then it is no measured value."""
    return [k for k, (_, _, low, high) in TABLE[kind].items() if told[k] and not low*1.02 < m[k] < high/1.02 and k != 'LEAK']

def printed(kind, line, leak, gap):
    """The part that a printed line and its resistor describe, read back from the text."""
    return {**complete(kind, numbers(line), gap), **({'LEAK': number(leak)} if leak else {})}

def as_measured(kind, m, kelvin, gap):
    """The numbers with which the engine, at its 27 degrees, gives the currents the part had at the temperature it was measured at. They are no longer those of 27 degrees."""
    pairs = {'IS': 'N'} if kind not in ('npn', 'pnp') else {'IS': None, 'ISE': 'NE', 'ISC': 'NC'}; hot = kelvin/WARM; out = dict(m)
    for i, n in pairs.items(): out[i] = float(grown(m[i], m[n] if n else 1, kelvin, gap))
    for n in ('N', 'NF', 'NR', 'NE', 'NC'):
        if n in m: out[n] = m[n]*hot
    return out

def line(name, kind, m, keep=None):
    """The .model line for pedal.txt, with what was not measured (capacitances) from the present model; and a resistor where one is needed."""
    out = {k: v for k, v in m.items() if k != 'LEAK'}
    if kind in ('njf', 'pjf'): out['VTO'] = -out['VTO']
    if kind in ('npn', 'pnp'): out['NR'] = out['NF']
    for k, v in (keep or {}).items():
        if k not in out and k not in ('EG', 'XTI', 'TNOM'): out[k] = v
    return f'.model {name} {TYPES[kind]} '+' '.join(f'{k}={text(v)}' for k, v in out.items())
