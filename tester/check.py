"""Checks the tester without one: the real firmware on a simulated board whose errors are drawn at random, measuring parts whose model is known. Usage: python check.py [boards] [-v]"""
import contextlib, io, json, re, shutil, sys, tempfile, time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import numpy as np
import circuit, parts, tester
from circuit import value

PARTS = {                                                                 # kind, germanium, the part in the socket. The first is the Percolator's transistor with what its notes suspect: gain that falls at low current, leakage that grows with voltage
    'germanium PNP': ('pnp', True, dict(BF=62, IS=1.4e-6, ISE=2e-8, NE=1.6, ISC=1.1e-7, BR=9, NF=1.03, NR=1.03, NC=1.5, VAF=45, IKF=.03, RB=30, RE=.6, RC=3, LEAK=9e6, EG=.67)),
    'silicon NPN': ('npn', False, dict(IS=2.4e-14, BF=290, ISE=1e-14, NE=1.5, VAF=70, IKF=.09, BR=6, ISC=1e-13, NC=1.6, RB=120, RE=.6, RC=1)),
    'J201': ('njf', False, dict(VTO=-.71, BETA=9e-4, LAMBDA=6e-3, RS=12, RD=12, IS=3e-14)), '2N5457': ('njf', False, dict(VTO=-1.372, BETA=1.125e-3, LAMBDA=2.3e-3, RS=5, RD=5, IS=1.8e-13)), '2N5460': ('pjf', False, dict(VTO=-2.4, BETA=6e-4, LAMBDA=8e-3, RS=10, RD=10, IS=1e-14)),
    '1N34A': ('diode', True, dict(IS=4e-7, N=1.45, RS=18, LEAK=1.5e6, EG=.67))}

def protection():
    """Short the socket and drive both ways, bypassing the PC sweep limits."""
    board = circuit.schematic()
    # There must be no contact or driver on the socket side of either limiter.
    row = ''.join(net[-1] for net in board['J2']['pins'].values()); assert {row[i:i+3][::d] for i in range(len(row)-2) for d in (1, -1)} >= {'CBE', 'CEB', 'BCE', 'BEC', 'ECB', 'EBC'}, 'an order of legs does not fit the socket'
    limiters = {'B': ('R14',), 'C': ('R7', 'R40')}                        # those of C are in parallel
    for pin, refs in limiters.items():
        net = 'PIN_'+pin
        series = {'B': 'R42', 'C': 'R41'}[pin]; assert board[series]['pins'] == {'1': net, '2': board['IC2']['pins']['5' if pin == 'B' else '3']} and value(board[series]['value']) >= 1e4   # a static shock or 24 V on the socket: milliamperes into IC2
        assert {k for k, item in board.items() if net in item['pins'].values()} == {*refs, series, 'J2', 'J3', 'C10' if pin == 'B' else 'C11'}
        assert all(set(board[ref]['pins'].values()) == {pin+'L', net} for ref in refs)
    fixed = [1/sum(1/parts.number(board[ref]['value']) for ref in refs) for refs in limiters.values()]
    assert np.allclose(fixed, [r[-1] for r in tester.OHMS])
    assert sum(12.6/(.99*r) for r in fixed) < .009
    assert board['IC3']['pins']['7'] != board['IC4']['pins']['7']
    w = tester.Wire(sim=(1, 23))
    try:
        b = tester.Bench(w)
        try: b.load_calibration({'revision': 1})
        except SystemExit: pass
        else: raise AssertionError('R1 calibration accepted')
        for high, low in ((10., 0.), (0., 10.)):
            w.ask('!part link')
            for c in range(3):
                for base in range(3):
                    b.set(high, high, low, (c, base))
            b.off()
            ic, ib, ie, _, _, failures = map(float, w.ask('!stats').split())
            assert not failures and .006 < ic < .007 and .00028 < ib < .00033 and ie < .009, (ic, ib, ie, failures)
            print(f'Short, drive {high-low:+.0f} V, all ranges, peak C {ic*1e3:.2f} mA, B {ib*1e3:.2f} mA, E {ie*1e3:.2f} mA', flush=True)
        for mask in (3, 12, 15, 16, -1):
            try: w.ask(f'p 4000 4000 0 0 {mask} 20')
            except SystemExit as exc: assert 'error range' in str(exc)
            else: raise AssertionError('invalid relay mask accepted')
        steps = iter(['empty', 'link', 'resistor 10000 c', 'resistor 10000 b'])
        b.load_calibration(tester.calibrate(b, 1e4, lambda _: w.ask('!part '+next(steps)), reference_c=23))
        assert abs(b.temperature()-23) < .05
        # Check each range against a load other than the calibration resistor.
        for channel, pin in enumerate('cb'):
            for r, load in enumerate((680000, 47000, 3300)):
                w.ask(f'!part resistor {load} {pin}')
                for step in (3., -3.):
                    v = [5., 5., 5.]
                    v[channel] += step
                    b.set(*v, (r, r))
                    m = b.read(3)
                    assert m[channel]*step > 0 and abs(m[channel+2]/m[channel]/load-1) < .01, (pin, r, load, m)
                    b.off()
        w.ask('!part link')
        try: tester.measure(b, 'diode', germanium=True)
        except SystemExit as exc: assert 'shorted' in str(exc)
        else: raise AssertionError('shorted diode accepted')
        assert float(w.ask('!stats').split()[0]) < 1e-6
    finally:
        w.sim.stdin.close(); w.sim.wait()

def schematic():
    """The simulated board has to be the one in the schematic, and every mistake in the schematic has to show."""
    seen = circuit.simulated(); wrong = circuit.differs(circuit.schematic(), seen); assert wrong is None, wrong
    with ProcessPoolExecutor(8) as ex: rows = list(ex.map(circuit.mistakes, [seen]*8, range(8), [8]*8))
    missed = [m for _, x in rows for m in x]; assert not missed, missed
    print(f'The simulated board is the one in board/draw.py; all {sum(n for n, _ in rows)} changed schematics were noticed', flush=True)

def board(seed, room, films=''):
    """A calibrated board. films: ohms between C-B, B-E and C-E on the board, dirt or a damp day."""
    b = tester.Bench(tester.Wire(sim=(seed, room))); steps = iter(['empty', 'link', 'resistor 10000 c', 'resistor 10000 b'])
    if films: b.w.ask('!leak '+films)
    with contextlib.redirect_stdout(io.StringIO()): b.load_calibration(tester.calibrate(b, 1e4, lambda _: b.w.ask('!part '+next(steps))))
    return b

def close(b): b.w.sim.stdin.close(); b.w.sim.wait()

def refused(f, *words):
    """Runs something that has to stop, and to say why."""
    try: f()
    except SystemExit as stop: assert all(w in str(stop) for w in words), (words, str(stop)); return
    raise AssertionError(f'accepted, without a word about {words}')

GE, SI, J201 = [PARTS[k][2] for k in ('germanium PNP', 'silicon NPN', 'J201')]
OTHER = "each other's holes"; BLUE = dict(IS=1e-26, N=2, RS=8)       # a blue LED: 2.6 V at 40 uA
MISTAKES = [[                                                              # what is asked for, --ge (True), --si (False) or neither, the part and its legs in C, B and E, and what the tester has to say. An empty list of words: it goes on
    ('pnp', None, 'PNP', 'cbe', GE, []), ('pnp', None, 'PNP', 'ebc', GE, [OTHER]), *[('pnp', None, 'PNP', p, GE, ['The base looks to be in']) for p in ('bce', 'bec', 'ceb', 'ecb')],
    ('pnp', True, 'PNP', 'cbe', GE, []), ('pnp', False, 'PNP', 'cbe', GE, ['not silicon']), ('npn', None, 'PNP', 'cbe', GE, ['This is a PNP', 'germanium']), ('pnp', None, 'PNP', 'cbe', {**GE, 'BR': 55, 'BF': 60, 'ISC': 2e-8}, []), ('pnp', None, 'PNP', 'cbe', {**GE, 'LEAK': 8e4}, [])], [
    ('npn', None, 'NPN', 'cbe', SI, []), ('npn', None, 'NPN', 'ebc', SI, [OTHER]), *[('npn', None, 'NPN', p, SI, ['The base looks to be in']) for p in ('bce', 'bec', 'ceb', 'ecb')],
    ('npn', True, 'NPN', 'cbe', SI, ['not germanium']), ('pnp', None, 'NPN', 'cbe', SI, ['This is an NPN', 'silicon']), ('njf', None, 'NPN', 'cbe', SI, ['This is an NPN']), ('npn', None, 'NPN', 'cbe', dict(IS=4e-14, NF=2, NR=2, BF=9000, BR=5, VAF=60), [])], [
    ('njf', None, 'NJF', 'cbe', J201, []), ('njf', None, 'NJF', 'ebc', J201, []), *[('njf', None, 'NJF', p, J201, ['gate in C or E']) for p in ('bce', 'bec', 'ceb', 'ecb')], ('npn', None, 'NJF', 'cbe', J201, ['This is an N channel']), ('pjf', None, 'NJF', 'cbe', J201, ['This is an N channel']),
    ('npn', None, 'NPN', 'cbe', dict(IS=1e-10, BF=80, BR=8, VAF=60), ['Not sure', '--ge']), ('npn', False, 'NPN', 'cbe', dict(IS=1e-10, BF=80, BR=8, VAF=60), [])], [
    ('diode', None, 'D', 'cbe', PARTS['1N34A'][2], []), ('diode', None, 'D', 'ebc', PARTS['1N34A'][2], ['wrong way round']), ('diode', None, 'D', 'ceb', PARTS['1N34A'][2], ['connected to B']), ('diode', None, 'D', 'cbe', dict(IS=2.5e-9, N=1.75, RS=.6), []), ('diode', None, 'D', 'cbe', dict(IS=1.5e-19, N=1.84, RS=5), []), ('diode', None, 'D', 'ebc', dict(IS=1.5e-19, N=1.84, RS=5), ['wrong way round']), ('diode', None, 'D', 'cbe', BLUE, []), ('diode', None, 'D', 'ebc', BLUE, ['wrong way round']),
    ('diode', None, 'NPN', 'cbe', SI, ['connected to B']), ('diode', None, 'link', '', {}, ['connected to B']), *[(k, None, 'link', '', {}, ['shorted']) for k in ('npn', 'pnp', 'njf')], *[(k, None, 'empty', '', {}, ['Is the part in the socket']) for k in ('npn', 'pjf')]]]

def recognition(job):
    """Everything that can be in the socket in place of the part that was asked for, and that none of it gets more than a milliampere or a milliwatt."""
    seed, cases = job; b = board(seed, 17+seed*7%16)
    try:
        for kind, stuff, part, pins, m, words in MISTAKES[cases]:
            b.w.ask(f'!part {part}'+(f' pins={pins} ' if pins else '')+' '.join(f'{k}={v}' for k, v in m.items())); b.power_limit, b.current_limit = .001, .001; go = lambda: tester.identify(b, kind, stuff); said = io.StringIO()
            try:
                with contextlib.redirect_stdout(said): refused(go, *words) if words else go()
            except (AssertionError, SystemExit) as x: raise AssertionError(f'board {seed}, {part} {pins} {m} asked for as {kind}: {x}')
            c, base, e, power, _, failed = map(float, b.w.ask('!stats').split()); assert not failed and max(c, base, e) < 1.05e-3 and power < 1.05e-3, (seed, part, pins, kind, c, base, e, power)
    finally: close(b)
    return f'board {seed}: {len(MISTAKES[cases])} parts, right and wrong, told apart below a milliwatt'

def reverse(seed):
    """--max-v holds from the first contact on, whichever way round the diode is, and a diode that cannot be told right from wrong is not swept with it."""
    b = board(seed, 17+seed*7%16); own = b.set; most = [0.]
    def spy(c, bb, e, *a, **k):                                            # the drives bound what the diode gets; where a sense resistor takes a part of them, the pin is read
        own(c, bb, e, *a, **k); x = side*(e-c); most[0] = max(most[0], x if x < v else -side*b.read()[2])
    try:
        b.set = spy
        for name, m, asked, words in (('silicon', dict(IS=2.5e-9, N=1.75, RS=.6), (1., 2., 9.5), ()), ('1N34A', PARTS['1N34A'][2], (1., 5.), ()), ('red LED', dict(IS=1.5e-19, N=1.84, RS=5), (2., 4.), ()), ('red LED', dict(IS=1.5e-19, N=1.84, RS=5), (1.,), ('Nothing conducts at 1 V', 'Allow 3 V')), ('blue LED', BLUE, (3., 5.), ()), ('blue LED', BLUE, (2.,), ('Nothing conducts at 2 V',))):
            for pins, side in (('cbe', 1), ('ebc', -1)):
                for v in asked:
                    b.w.ask(f'!part D pins={pins} '+' '.join(f'{k}={x}' for k, x in m.items())); most[0] = 0.; go = lambda: tester.measure(b, 'diode', max_v=v)
                    with contextlib.redirect_stdout(io.StringIO()):
                        if words or side < 0: refused(go, *(words or ('wrong way round',)))
                        else: low = min(p[2] for p in go()['points']); assert -v-.02 < low < -.95*v, (seed, name, v, low)
                    assert most[0] < v+.02, (seed, name, pins, v, most[0])
    finally: close(b)
    return f'board {seed}: no diode got more in reverse than --max-v'

FAULTS = [*[(f'{how} {k}', [n for n in PARTS if k < 3 or n != '1N34A'], [f'K{k} {says}']) for k in (1, 2, 3, 4) for how, says in (('open', 'does not close'), ('stuck', 'is stuck closed'))],   # what breaks, the parts that show it, and what the tester has to say
    ('dirty 2 300', list(PARTS), ['Two ranges of C', 'K2']), ('dirty 4 5000', ['germanium PNP', 'silicon NPN', '2N5457'], ['Two ranges of B', 'K4']), ('supply .02', list(PARTS), ['JP1']), ('input 0', list(PARTS), ['12 V supply', 'not plugged in']), ('input 9.5', ['silicon NPN'], ['12 V supply', 'too low']), ('input 13.4', list(PARTS), ['12 V supply', 'too high']), ('wire c', list(PARTS), ['Between C and E', 'CAL']), ('wire b', list(PARTS), ['Between B and E', 'CAL'])]

def broken(job):
    """A board that breaks after it was calibrated: the next part is refused, with the right cause, below a milliampere and a milliwatt. Only a JFET hides the wire from CAL until its gate has turned it off."""
    seed, (how, names, words) = job; b = board(seed, 17+seed*7%16)
    try:
        for name in names:
            kind, _, m = PARTS[name]; b.w.ask('!fault none'); b.w.ask(f'!part {parts.TYPES[kind]} '+' '.join(f'{k}={v}' for k, v in m.items())); b.w.ask('!fault '+how)
            try:
                with contextlib.redirect_stdout(io.StringIO()): refused(lambda: tester.measure(b, kind), *words)
            except AssertionError as x: raise AssertionError(f'board {seed}, {how}, {name}: {x}')
            most, watts = (tester.MOST, tester.WATTS) if how == 'wire c' and kind[1:] == 'jf' else (.001, .001); c, base, e, power, _, failed = map(float, b.w.ask('!stats').split()); assert not failed and max(c, base, e) < 1.05*most and power < 1.05*watts, (seed, how, name, c, base, e, power)
    finally: close(b)
    return f'board {seed}, {how}: noticed with {len(names)} parts'

def lines_printed(seed):
    """The line that is printed follows the part, also with the numbers it takes from the present model; one that does not is withheld."""
    like = next(m for n, _, m in parts.models('npn') if m.get('VAR') and m.get('IKR')); b = board(seed, 22); said = io.StringIO(); tester.MEASURED = Path(tempfile.mkdtemp())
    try:
        with contextlib.redirect_stdout(said):
            b.w.ask('!part NPN '+' '.join(f'{k}={v}' for k, v in {**like, 'BF': 1.3*like['BF']}.items())); d = json.loads(json.dumps(tester.measure(b, 'npn'))); m = tester.report('x', d, like, 'like')
            assert m, said.getvalue()
            text = said.getvalue(); line = next(x for x in text.splitlines() if x.startswith('.model x ')); back = parts.printed('npn', line, None, 1.11); off, volts = tester.off_by('npn', back, d['points'], d['celsius']+273.15, 1.11, 0, 1)
            assert back['VAR'] == like['VAR'] and back['IKR'] == like['IKR'] and off < 1 and volts < 1 and f'the new line: off by {off:.1f} %' in text and f'NR={parts.text(m["NF"])}' in line, (off, volts, text)
            bent = {**d, 'points': [[p[0]*(1.25 if i%2 else 1), *p[1:]] for i, p in enumerate(d['points'])]}
            for anyway in (False, True):
                said.truncate(0); said.seek(0); m = tester.report('x', bent, None, anyway=anyway); text = said.getvalue(); assert bool(m) == anyway == ('.model' in text) and ('NO LINE' in text) != anyway, text
            m = {**parts.complete('pnp', GE, .67)}; said.truncate(0); said.seek(0); tester.middle('pnp', [m, m, m]); assert 'R_typical_leak collector base 9Meg' in said.getvalue(), said.getvalue()
    finally: close(b); shutil.rmtree(tester.MEASURED)
    return f'board {seed}: the printed line, with VAR and IKR of the present model, is off by {off:.2f} % and {volts:.2f} mV; a bad fit is withheld'

def films(seed):
    """Dirt between the pins: it is taken off, or the calibration stops."""
    ohms = 110e6, 300e6, 200e6; b = board(seed, 23, ' '.join(map(str, ohms)))
    try:
        ce, cb, be = b.cal['between']; assert max(abs(g*r-1) for g, r in zip((cb, be, ce), ohms)) < .03, b.cal['between']
        b.w.ask('!part NPN '+' '.join(f'{k}={v}' for k, v in SI.items())); left = [abs(b.bias(1., ('v', v), ('i', 0.), 1)[0]) for v in (1, 7)]; assert max(left) < 1.5e-9, left
        b.off(); refused(lambda: board(seed, 23, '20e6 0 0'), 'too little')
    finally: close(b)
    return f'board {seed}: 110, 200 and 300 megohms between the pins found within 3 %, an open base within {max(left)*1e12:.0f} pA; 20 megohms refused'

def drips(seed):
    """Dirt from a line to ground or to 12 V: the calibration takes it off, so it has to say so, and to stop when it is much. A clean board gets no such line."""
    def said(*drip):
        b = tester.Bench(tester.Wire(sim=(seed, 23))); steps = iter(['empty', 'link', 'resistor 10000 c', 'resistor 10000 b']); out = io.StringIO()
        for d in drip: b.w.ask('!drip '+d)
        try:
            with contextlib.redirect_stdout(out): tester.calibrate(b, 1e4, lambda _: b.w.ask('!part '+next(steps)))
        finally: close(b)
        return out.getvalue()
    assert ' leaks ' not in said()
    for line in 'cb':
        for volts, where in ((0, 'ground'), (12, '12 V')):
            text = said(f'{line} {volts} 400e6'); m = re.search(rf'{line.upper()} leaks to {where}: (\d+) Mohm', text); assert m and 330 < int(m[1]) < 440 and text.count(' leaks ') == 1, text
            refused(lambda: said(f'{line} {volts} 80e6'), line.upper(), where, 'Clean the board')
        refused(lambda: said(f'{line} 5 80e6'), line.upper(), 'rails', 'Clean the board')
    return f'board {seed}: 400 megohms from C or B to ground or 12 V found and told apart, 80 refused'

def supply():
    """check looks at the supply before JP1 is closed."""
    b = tester.Bench(tester.Wire(sim=(3, 23)))
    def said(*faults):
        out = io.StringIO(); b.w.ask('!fault none')
        for f in faults: b.w.ask('!fault '+f)
        with contextlib.redirect_stdout(out): ok = tester.check(b)
        return ok, out.getvalue()
    try:
        ok, text = said(); assert ok and 'WRONG' not in text, text
        for volts, ok in ((11.2, True), (12.4, True), (0, False), (9.5, False), (13.4, False), (19, False), (24, False)): got, text = said(f'input {volts}', 'supply .02'); assert not got and ('JP1 can be soldered' in text) == ok, (volts, text)
    finally: close(b)
    return 'The supply is approved or refused before JP1 is closed'

def bus():
    """A bus that sticks in the middle of a message moves no output and opens the relays, and the Nano goes on."""
    b = tester.Bench(tester.Wire(sim=(3, 23)))
    try:
        b.w.ask('p 3000 1000 2000 500 5 5'); before = b.w.ask('!state').split(); assert before[4] == '5', before
        b.w.ask('!fault bus')
        for command in ('p 500 2500 100 500 5 5', 'w 0'):
            try: b.w.ask(command); assert False, command
            except (RuntimeError, SystemExit) as e: assert 'MCP4728' in str(e), e
            assert b.w.ask('!state').split() == before[:4]+['0'], b.w.ask('!state')
        b.w.ask('!fault none'); b.w.ask('w 0'); assert [float(x) for x in b.w.ask('!state').split()] == [0]*5
    finally: close(b)
    return 'A stuck bus moves no output, opens the relays and is got over'

def printout():
    """A leaky transistor's leakage is printed as leakage and not as gain, and the line for the temperature of the measurement gives the currents of that temperature."""
    kelvin = 292.15; m = parts.complete('pnp', GE, .67); leak, g = tester.gains('pnp', m, .67, kelvin); g = dict(g); d = 1e-6*np.array([1, 1.02]); one = np.ones(2)
    i = parts.driven('pnp', m, one, np.array([0, 4e-6]), kelvin, .67)[0]; near = min((k for k in g if g[k]), key=lambda k: abs(np.log(k/i[1])))
    assert abs(leak-i[0]) < 1e-9 and g[1e-5] is None and leak > 1e-5 and abs(g[near]/((i[1]-i[0])/4e-6)-1) < .15, (leak, g, i); assert 'below leakage at 10uA' in tester.summary('pnp', m, .67, kelvin)
    ib, v = np.geomspace(1e-7, 1e-4, 9), np.full(9, .35)
    for kind, name, gap in (('pnp', 'germanium PNP', .67), ('npn', 'silicon NPN', 1.11)):
        m = parts.complete(kind, PARTS[name][2], gap); a, b = parts.driven(kind, m, v, ib, kelvin, gap), parts.driven(kind, parts.as_measured(kind, m, kelvin, gap), v, ib, parts.WARM, gap); assert np.allclose(a, b, rtol=1e-5)
    m, v = PARTS['1N34A'][2], np.linspace(-5, .6, 30); a, b = parts.currents('diode', m, v, v, kelvin, .67)[0][0], parts.currents('diode', parts.as_measured('diode', m, kelvin, .67), v, v, parts.WARM, .67)[0][0]; assert np.allclose(a, b, rtol=1e-6)
    return 'leakage and gain apart, and the line for the temperature of the measurement'

def one(job):
    seed, name = job; kind, ge, m = PARTS[name]; room = 19+seed*7%8; b = board(seed, room)
    try:
        b.w.ask(f'!part {parts.TYPES[kind]} '+' '.join(f'{k}={v}' for k, v in m.items()))
        start = time.time()
        d = tester.measure(b, kind); assert d['germanium'] == ge, (name, seed, d['found'])
        peak_c, peak_b, peak_e, power, heat, failed = map(float, b.w.ask("!stats").split())
    finally: close(b)
    json.dumps(d)
    if ge: assert len(d['leakage_checks']) == 3 and not d['drift'], (name, seed, d['leakage_checks'])
    assert not failed and max(peak_c, peak_b, peak_e) <= b.current_limit and power <= b.power_limit, (seed, name, peak_c, peak_b, peak_e, power, heat, failed)
    gap = .67 if ge else 1.11; kelvin = d['celsius']+273.15; truth = {**parts.complete(kind, m, gap)}; got, sure, told = parts.fit(kind, d['points'], kelvin, ge); fine = [np.inf, 0]
    worst = max(np.abs(tester.off_by(kind, truth, d['points'], room+273.15, gap, 0, 1)[0] or 0), 0); out = dict(points=len(d['points']), celsius=d['celsius']-room, meter=[x for x in tester.off_by(kind, truth, d['points'], room+273.15, gap, 0, 1)], fit=[x for x in tester.off_by(kind, got, d['points'], kelvin, gap, 0, 1)], seconds=time.time()-start)
    k300 = parts.WARM                                                      # fitted against true at the engine's 27 degrees, over the currents a pedal uses
    if kind in ('npn', 'pnp'):
        ib = np.geomspace(1e-7, 3e-5, 12); g, h = [parts.driven(kind, x, np.full(12, v), ib, k300, gap) for x in (got, truth) for v in (.35,)]; out['gain'] = 100*np.max(abs(g[0]/h[0]-1)); out['mV'] = 1e3*np.max(abs(g[1]-h[1])); o = [parts.driven(kind, x, np.array([.4, 5.]), np.zeros(2), k300, gap)[0] for x in (got, truth)]; out['open base'] = 100*np.max(abs(o[0]-o[1])/np.maximum(o[1], 3e-9))
    elif kind == 'diode':
        i = np.geomspace(1e-6, 5e-3, 12); v = np.linspace(0, 2, 20001); g, h = [np.interp(i, parts.currents(kind, x, v, v, k300, gap)[0][0], v) for x in (got, truth)]; out['mV'] = 1e3*np.max(abs(g-h)); o = [parts.currents(kind, x, np.array([-1., -5.]), np.zeros(2), k300, gap)[0][0] for x in (got, truth)]; out['reverse'] = 100*np.max(abs(o[0]/o[1]-1))
    else: v = np.linspace(0, .8*truth['VTO'], 8); g, h = [parts.currents(kind, x, np.full(8, 3.), -v, k300, gap)[0][0] for x in (got, truth)]; out['current'] = 100*np.max(abs(g/h-1)); out['cut-off mV'] = 1e3*abs(got['VTO']-truth['VTO'])
    if ge:                                                                 # the leakage at the temperature it was measured at, from the line for that temperature
        same, f = parts.as_measured(kind, got, kelvin, gap), (lambda x, t: parts.currents(kind, x, np.array([-1., -5.]), np.zeros(2), t, gap)[0][0]) if kind == 'diode' else (lambda x, t: parts.driven(kind, x, np.array([.4, 5.]), np.zeros(2), t, gap)[0])
        out['leakage as measured'] = 100*np.max(abs(f(same, k300)/f(truth, room+273.15)-1))
    out.update(peak_mA=1e3*max(peak_c, peak_b, peak_e), peak_mW=1e3*power, rise_C=heat)
    return seed, name, out, {k: (truth.get(k), got[k], bool(told[k])) for k in got}

def chain(seeds=6):
    with ProcessPoolExecutor(8) as ex: rows = list(ex.map(one, [(s, n) for n in PARTS for s in range(1, seeds+1)]))
    for name in PARTS:
        r = [o for s, n, o, _ in rows if n == name]; show = lambda k: ' and '.join(f'{max(x):.2f} {u}' for x, u in zip(zip(*[o[k] for o in r]), ('%', 'mV')) if x[0] is not None)
        print(f'{name}: {r[0]["points"]} points; the points themselves are off by {show("meter")}; the fit from the points by {show("fit")}; fitted against true, worst of {seeds} boards: '+', '.join(f'{k} {max(o[k] for o in r):.2f}{"" if "mV" in k or "_" in k else " %"}' for k in r[0] if k not in ('points', 'celsius', 'meter', 'fit', 'seconds'))+f'; thermometer {max(abs(o["celsius"]) for o in r):.2f} C')
    return rows

def checks():
    """What the tester has to notice, on several boards at once."""
    print(printout(), flush=True); print(supply(), flush=True); print(bus(), flush=True)
    with ProcessPoolExecutor(8) as ex:
        for r in [ex.submit(films, s) for s in (1, 4)]+[ex.submit(drips, s) for s in (2, 6)]+[ex.submit(reverse, s) for s in (3, 7)]+[ex.submit(recognition, (s, c)) for c in range(len(MISTAKES)) for s in (2, 5, 9)]+[ex.submit(broken, (1+(5*i+s)%11, x)) for i, x in enumerate(FAULTS) for s in (0, 4, 8)]+[ex.submit(lines_printed, s) for s in (3, 7)]: print(r.result(), flush=True)

if __name__ == '__main__':
    schematic(); protection(); checks()
    rows = chain(int(next((x for x in sys.argv[1:] if x.isdigit()), 6)))
    if '-v' in sys.argv:
        for s, n, o, v in rows:
            if s == 1: print(n, {k: f'{a if a is None else f"{a:.3g}"} -> {b:.3g}{"" if t else " ?"}' for k, (a, b, t) in v.items()})
