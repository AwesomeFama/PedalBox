"""Checks the tester without one: the real firmware on a simulated board whose errors are drawn at random, measuring parts whose model is known. Usage: python check.py [boards] [-v]"""
import json, sys, time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import numpy as np
import parts, tester

PARTS = {                                                                 # kind, germanium, the part in the socket. The first is the Percolator's transistor with what its notes suspect: gain that falls at low current, leakage that grows with voltage
    'germanium PNP': ('pnp', True, dict(BF=62, IS=1.4e-6, ISE=2e-8, NE=1.6, ISC=1.1e-7, BR=9, NF=1.03, NR=1.03, NC=1.5, VAF=45, IKF=.03, RB=30, RE=.6, RC=3, LEAK=9e6, EG=.67)),
    'silicon NPN': ('npn', False, dict(IS=2.4e-14, BF=290, ISE=1e-14, NE=1.5, VAF=70, IKF=.09, BR=6, ISC=1e-13, NC=1.6, RB=120, RE=.6, RC=1)),
    'J201': ('njf', False, dict(VTO=-.71, BETA=9e-4, LAMBDA=6e-3, RS=12, RD=12, IS=3e-14)), '2N5457': ('njf', False, dict(VTO=-1.372, BETA=1.125e-3, LAMBDA=2.3e-3, RS=5, RD=5, IS=1.8e-13)), '2N5460': ('pjf', False, dict(VTO=-2.4, BETA=6e-4, LAMBDA=8e-3, RS=10, RD=10, IS=1e-14)),
    '1N34A': ('diode', True, dict(IS=4e-7, N=1.45, RS=18, LEAK=1.5e6, EG=.67))}

def one(job):
    seed, name = job; kind, ge, m = PARTS[name]; room = 19+seed*7%8; b = tester.Bench(tester.Wire(sim=(seed, room))); put = lambda s: b.w.ask('!part '+s)
    steps = iter(['empty', 'link', 'resistor 10000 c', 'resistor 10000 b']); b.cal = tester.calibrate(b, 1e4, lambda s: put(next(steps))); put(parts.TYPES[kind]+' '+' '.join(f'{k}={v}' for k, v in m.items())); start = time.time(); d = tester.measure(b, kind)
    gap = .67 if ge else 1.11; kelvin = d['celsius']+273.15; truth = {**parts.complete(kind, m, gap)}; got, sure, told = parts.fit(kind, d['points'], kelvin, ge); fine = [np.inf, 0]
    worst = max(np.abs(tester.off_by(kind, truth, d['points'], room+273.15, gap, 0, 1)[0] or 0), 0); out = dict(points=len(d['points']), celsius=d['celsius']-room, meter=[x for x in tester.off_by(kind, truth, d['points'], room+273.15, gap, 0, 1)], fit=[x for x in tester.off_by(kind, got, d['points'], kelvin, gap, 0, 1)], seconds=time.time()-start)
    k300 = parts.WARM                                                      # fitted against true at the engine's 27 degrees, over the currents a pedal uses
    if kind in ('npn', 'pnp'):
        ib = np.geomspace(1e-7, 3e-5, 12); g, h = [parts.driven(kind, x, np.full(12, v), ib, k300, gap) for x in (got, truth) for v in (.35,)]; out['gain'] = 100*np.max(abs(g[0]/h[0]-1)); out['mV'] = 1e3*np.max(abs(g[1]-h[1])); o = [parts.driven(kind, x, np.array([.4, 5.]), np.zeros(2), k300, gap)[0] for x in (got, truth)]; out['open base'] = 100*np.max(abs(o[0]-o[1])/np.maximum(o[1], 3e-9))
    elif kind == 'diode':
        i = np.geomspace(1e-6, 5e-3, 12); v = np.linspace(0, 2, 20001); g, h = [np.interp(i, parts.currents(kind, x, v, v, k300, gap)[0][0], v) for x in (got, truth)]; out['mV'] = 1e3*np.max(abs(g-h)); o = [parts.currents(kind, x, np.array([-1., -5.]), np.zeros(2), k300, gap)[0][0] for x in (got, truth)]; out['reverse'] = 100*np.max(abs(o[0]/o[1]-1))
    else: v = np.linspace(0, .8*truth['VTO'], 8); g, h = [parts.currents(kind, x, np.full(8, 3.), -v, k300, gap)[0][0] for x in (got, truth)]; out['current'] = 100*np.max(abs(g/h-1)); out['cut-off mV'] = 1e3*abs(got['VTO']-truth['VTO'])
    return seed, name, out, {k: (truth.get(k), got[k], bool(told[k])) for k in got}

def chain(seeds=6):
    with ProcessPoolExecutor(8) as ex: rows = list(ex.map(one, [(s, n) for n in PARTS for s in range(1, seeds+1)]))
    for name in PARTS:
        r = [o for s, n, o, _ in rows if n == name]; show = lambda k: ' and '.join(f'{max(x):.2f} {u}' for x, u in zip(zip(*[o[k] for o in r]), ('%', 'mV')) if x[0] is not None)
        print(f'{name}: {r[0]["points"]} points; the points themselves are off by {show("meter")}; the fit from the points by {show("fit")}; fitted against true, worst of {seeds} boards: '+', '.join(f'{k} {max(o[k] for o in r):.2f}{"" if "mV" in k else " %"}' for k in r[0] if k not in ('points', 'celsius', 'meter', 'fit', 'seconds'))+f'; thermometer {max(abs(o["celsius"]) for o in r):.2f} C')
    return rows

if __name__ == '__main__':
    rows = chain(int(next((x for x in sys.argv[1:] if x.isdigit()), 6)))
    if '-v' in sys.argv:
        for s, n, o, v in rows:
            if s == 1: print(n, {k: f'{a if a is None else f"{a:.3g}"} -> {b:.3g}{"" if t else " ?"}' for k, (a, b, t) in v.items()})
