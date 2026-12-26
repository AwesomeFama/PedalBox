"""Is the simulated board the board in the schematic? check.py measures with sim/sim.cpp, which knows nothing of board/draw.py. Here the parts of draw.py are solved as a circuit,
with the real firmware's pin numbers, and every converter input is compared with a simulated board that has no errors of its own. What direct current does not show has rules.
The tester has to notice every changed value and every moved wire: mistakes() tries them all."""
import copy, itertools, re
import numpy as np
import parts, tester
from board.draw import parts as schematic

FIRMWARE = (tester.HERE/'firmware/firmware.ino').read_text(encoding='utf-8')
def constant(name): return [int(x, 0) for x in re.split(r'\s*,\s*', re.search(rf'\b{name}(?:\[\d+\])? = \{{?([^;}}]*?)\}}?(?:,\s*[A-Z]|;)', FIRMWARE)[1])]
RELAYS, READY, LATCH, CHIPS = constant('RELAY'), constant('READY'), constant('TOGETHER')[0], (constant('BASE_SIDE')[0], constant('COLLECTOR_SIDE')[0])
AMPS = (1, 2, 3), (7, 6, 5), (8, 9, 10), (14, 13, 12)                      # LMC6484: output, inverting input, other input
HOLES = (1, 2, 3), (4, 5, 3), (4, 2, 3)                                    # where C, B and E of a part go
HIGHEST, LOWEST, CONTACT, ROOM, NEAR = 11.9, .01, .1, 12., 3e-4            # NEAR: volts at a converter, whose steps are 0.125 mV here
LOADS = {'empty': None, 'link': None, 'resistor 4700 c': (0, 4700.), 'resistor 2200 b': (1, 2200.), 'resistor 220000 b': (1, 2.2e5), 'wire c': 0, 'wire b': 1}
STATES = [(d, c | b, load, HIGHEST) for d in ((3900, 700, 1900, 2500), (500, 3300, 2100, 1200)) for c in (0, 1, 2) for b in (0, 4, 8) for load in LOADS]+[((300, 300, 3000, 2000), 10, 'link', 6.2), ((3000, 3000, 300, 2000), 10, 'link', 6.2)]   # the last: an output that has run out of volts shows R19

def value(s): return parts.number(s.replace('M', 'meg'))                 # on a drawing M is mega, in SPICE it is milli

def simulated():
    """Volts at the four inputs of both converters, in every state."""
    w = tester.Wire(sim=(0, ROOM)); out = []
    try:
        for drive, relays, load, highest in STATES:
            w.ask('!fault none'); w.ask('!part '+('empty' if load.startswith('wire') else load))
            if load.startswith('wire'): w.ask('!fault '+load)
            w.ask(f'!fault supply {highest}'); w.ask(f'p {" ".join(map(str, drive))} {relays} 20'); rows = []
            for i in range(4): x = 0x80 | (4+i) << 4 | 1 << 1; _, a, b, n, full = w.ask(f'm {x} {x} 1').split(); assert full == '0'; rows.append([int(a)/int(n)*4.096/32768, int(b)/int(n)*4.096/32768])
            out.append(np.array(rows).T)
    finally: w.sim.stdin.close(); w.sim.wait()
    return out

class Circuit:
    def __init__(self, p):
        self.p = p; nets = sorted({n for x in p.values() for n in x['pins'].values()}-{'NC', 'GND'}); self.at = {n: i for i, n in enumerate(nets)}; self.at['GND'] = -1; self.n = len(nets); self.of = lambda ref, pin: p[ref]['pins'][str(pin)]
        self.fixed = np.zeros((self.n+1, self.n+1))
        for ref, x in p.items():
            if x['kind'] == 'R' or x['value'].startswith('NTC'): self.link(self.fixed, *x['pins'].values(), 1/self.ohms(x))
            if x['kind'] == 'TIE': self.link(self.fixed, *x['pins'].values(), 1e3)
        self.amps = [(ref, *(self.of(ref, k) for k in a)) for ref, x in p.items() if x['kind'] == 'LMC6484' for a in AMPS]
        self.chips = [next((r for r, x in p.items() if x['kind'] == 'ADS1115' and {'GND': 0x48, '+5V': 0x49}.get(x['pins']['1']) == address), None) for address in CHIPS]
        self.dac = next(r for r, x in p.items() if x['kind'] == 'MCP4728')
    def ohms(self, x):
        if not x['value'].startswith('NTC'): return value(x['value'])
        return value(x['value'].split()[1])*np.exp(float(x['note'].split()[1])*(1/(273.15+ROOM)-1/298.15))
    def link(self, A, a, b, g):
        a, b = self.at.get(a), self.at.get(b)
        if a is None or b is None: return
        A[a, a] += g; A[b, b] += g; A[a, b] -= g; A[b, a] -= g
    def closed(self, relays):
        """The contacts that are together: the Nano's pin, the transistor, the coil."""
        high = {self.of('A1', d+3) for k, d in enumerate(RELAYS) if relays >> k & 1}-{'NC', 'GND'}
        drains = {x['pins']['3'] for x in self.p.values() if x['kind'] == 'Q_NMOS_GSD' and x['pins']['1'] in high and x['pins']['2'] == 'GND'}
        for x in self.p.values():
            if x['kind'] == 'RELAY': on = 'V12' in (x['pins']['1'], x['pins']['8']) and bool({x['pins']['1'], x['pins']['8']} & drains); yield from ((x['pins'][a], x['pins'][b]) for a, b in ((('3', '4'), ('6', '5')) if on else (('3', '2'), ('6', '7'))) if 'NC' not in (x['pins'][a], x['pins'][b]))
    def solve(self, drive, relays, load, highest, holes, tap):
        n = self.n; A = self.fixed.copy()
        for a, b in self.closed(relays): self.link(A, a, b, 1/CONTACT)
        hole = [self.of('J2', k) for k in holes]
        if load == 'link': self.link(A, hole[0], hole[2], 50); self.link(A, hole[1], hole[2], 50)
        elif load.startswith('resistor'): k, ohm = LOADS[load]; self.link(A, hole[k], hole[2], 1/ohm)
        elif load.startswith('wire'): self.link(A, self.of('J5', 1), hole[LOADS[load]], 1e4)
        taps = [self.of(c, 4+tap) if c else 'NC' for c in self.chips]
        for t in taps: self.link(A, t, 'GND', 1/tester.COMMON[1])
        A = A[:n, :n]+np.eye(n)*1e-13; latched = self.of(self.dac, 4) == self.of('A1', LATCH+3) != 'NC'
        sources = [(self.of(self.dac, 6+k), v*1e-3*latched) for k, v in enumerate(drive)]+[('+5V', 5.)]; sources = [(self.at[s], v) for s, v in sources if self.at.get(s, -1) >= 0]
        amps = [[self.at.get(x, -1) for x in a[1:]] for a in self.amps]; amps = [a for a in amps if a[0] >= 0]; m = n+len(sources)+len(amps); state = [0]*len(amps)
        for _ in range(12):
            M = np.zeros((m, m)); y = np.zeros(m); M[:n, :n] = A
            for j, (s, v) in enumerate(sources): M[s, n+j] = M[n+j, s] = 1; y[n+j] = v
            for j, (out, minus, plus) in enumerate(amps):
                r = n+len(sources)+j; M[out, r] = 1
                if state[j]: M[r, out] = 1; y[r] = highest if state[j] > 0 else LOWEST
                else:
                    M[r, out] = 1e-6
                    if plus >= 0: M[r, plus] -= 1
                    if minus >= 0: M[r, minus] += 1
            x = np.linalg.solve(M, y); v = lambda k: x[k] if k >= 0 else 0.; new = []
            for s, (out, minus, plus) in zip(state, amps): d = v(plus)-v(minus); new.append(s if s*d > 0 else 0) if s else new.append(1 if x[out] > highest else -1 if x[out] < LOWEST else 0)
            if new == state: return np.array([v(self.at.get(t, -1)) if t != 'NC' else np.nan for t in taps])
            state = new
        return np.full(2, np.nan)
    def rightly_fed_back(self):
        """An output that rises must lower what drives it: the direct current alone does not tell the inputs of an amplifier apart."""
        n, out = self.n, []
        for ref, o, minus, plus in self.amps:
            if self.at.get(o, -1) < 0: continue
            A = self.fixed[:n, :n]+np.eye(n)*1e-12; y = np.zeros(n)
            for net in {'+5V', *(self.of(self.dac, 6+k) for k in range(4))}:
                if self.at.get(net, -1) >= 0: A[self.at[net]] = 0; A[self.at[net], self.at[net]] = 1
            k = self.at[o]; A[k] = 0; A[k, k] = 1; y[k] = 1; x = np.linalg.solve(A, y); v = lambda t: x[self.at[t]] if self.at.get(t, -1) >= 0 else 0.
            if not v(plus)-v(minus) < -.1: out.append(f'{ref}: the output {o} is not fed back to the inverting input')
        return out

def rules(p):
    """What direct current does not show."""
    bad = []; of = lambda ref, pin: p[ref]['pins'][str(pin)]
    def have(value, a, b, why, n=1, note=''):
        if sum(x['value'] == value and set(x['pins'].values()) == {a, b} and note in x.get('note', '') for x in p.values()) < n: bad.append(f'{why}: {n} x {value} between {a} and {b}')
    def need(ok, why): bad.extend([] if ok else [why])
    kinds = {k: [r for r, x in p.items() if x['kind'] == k] for k in ('LMC6484', 'ADS1115', 'MCP4728', 'RELAY', 'R')}
    for ref, pins in [(r, {4: '+12V', 11: 'GND'}) for r in kinds['LMC6484']]+[(r, {3: 'GND', 8: '+5V', 9: 'SDA', 10: 'SCL'}) for r in kinds['ADS1115']]+[(r, {1: '+5V', 2: 'SCL', 3: 'SDA', 10: 'GND'}) for r in kinds['MCP4728']]+[('A1', {4: 'GND', 19: 'S_V', 20: of(kinds['MCP4728'][0], 9), 23: 'SDA', 24: 'SCL', 27: '+5V', 29: 'GND'})]:
        for k, net in pins.items(): need(of(ref, k) == net, f'{ref} pin {k} is not on {net}')
    need(sorted(of(r, 1) for r in kinds['ADS1115']) == ['+5V', 'GND'], 'the converters need two addresses')
    need(of('J1', 2) == 'GND' and set(p['F1']['pins'].values()) == {of('J1', 1), of('D1', 2)} and of('D1', 1) == 'V12' and set(p['JP1']['pins'].values()) == {'V12', '+12V'}, 'the 12 V does not come through F1, D1 and JP1'); need(value(p['F1']['value'].split()[0]) <= .25, 'F1 is too large')
    have('100k', 'V12', 'S_V', 'what tells the Nano the supply'); have('33k', 'S_V', 'GND', 'what tells the Nano the supply'); have('100n', 'S_V', 'GND', 'what tells the Nano the supply')
    need(any(x['value'] == 'SMBJ12A' and x['pins'] == {'1': 'V12', '2': 'GND'} for x in p.values()), 'nothing holds a supply that is too high')
    for pin, k in ((1, 3), (2, 5)): have('10k', of('J2', pin), of('IC2', k), 'a follower without protection from the socket')
    have('100n', '+12V', 'GND', 'one at each amplifier', len(kinds['LMC6484'])); have('100n', '+5V', 'GND', 'one at each converter', 3)
    for net in ('V12', '+12V', '+5V'): have('22u', net, 'GND', 'the supply')
    for net in ('SDA', 'SCL'): have('2.2k', net, '+5V', 'pull-up')
    for k, plus in enumerate((3, 5, 10)): dac = of(kinds['MCP4728'][0], 6+k); have('100k', dac, 'GND', 'a DAC output without power'); have('10k', dac, of('IC1', plus), 'an amplifier without power loads the DAC')
    taps = {of(r, k) for r in kinds['ADS1115'] for k in range(4, 8)}-{of(kinds['MCP4728'][0], 9)}
    for net in taps: have('10n', net, 'GND', 'a converter input')
    for x in p.values():
        if x['kind'] == 'R' and set(x['pins'].values()) & (taps | {of('J5', 1)}): need('0.1 %' in x['note'], f'{x["value"]} between {" and ".join(x["pins"].values())} has to be 0.1 %')
    have('100p', of('IC1', 8), of('IC1', 9), 'the amplifier behind the 47 ohm swings without it')
    for k in (1, 2): have('100p', of('J2', k), of('J2', 3), 'the socket')
    need(p['NT1']['kind'] == 'TIE' and of('NT1', 1) == of('J2', 3) == of('R19', 2) != of('NT1', 2), 'the sensing of E does not begin at the socket')
    for r in ('R18', 'R28', 'R38'): need(of('NT1', 2) in p[r]['pins'].values(), f'{r} does not read E through NT1')
    need([of('J3', k) for k in range(1, 7)] == [of('J2', 1), 'GND', of('J2', 2), 'GND', of('J2', 3), 'GND'], 'J3 is not C, B and E with ground between')
    need([of('J4', k) for k in range(1, 7)] == ['V12', 'GND', '+5V', 'GND', 'SDA', 'SCL'], 'J4 is not 12 V, 5 V and the bus')
    for k, nano in zip(range(7, 11), (10, 11, 25, 26)): have('2.2k', of('A1', nano), of('J4', k), f'J4 pin {k}')
    for address, ready in zip(('GND', '+5V'), READY): need(any(of(r, 1) == address and of(r, 2) == of('A1', ready+3) != 'NC' for r in kinds['ADS1115']), f'D{ready} does not see the ALERT of its converter')
    for r in kinds['RELAY']:
        need(of(r, 3) == of(r, 6) and of(r, 4) == of(r, 5) and 'GND' not in (of(r, 3), of(r, 4)), f'{r}: its two contacts are not side by side')
        coil = of(r, 8); need(of(r, 1) == 'V12' and any(x['kind'] == 'D' and x['pins'] == {'1': 'V12', '2': coil} for x in p.values()), f'{r}: no diode across the coil')
        for q in p.values():
            if q['kind'] == 'Q_NMOS_GSD' and q['pins']['3'] == coil: have('100k', q['pins']['1'], 'GND', 'a gate without the Nano')
    return bad

def differs(p, seen):
    """The first thing about this schematic that is not as the simulated board, or None."""
    try:
        c = Circuit(p); bad = rules(p) or c.rightly_fed_back()
        if bad: return bad[0]
        for k, (state, want) in enumerate(zip(STATES, seen)):
            for tap in range(4):
                got = c.solve(*state, HOLES[k%3], tap)
                if not np.all(np.abs(got-want[:, tap]) < NEAR): return f'outputs {state[0]}, relays {state[1]}, {state[2]}: input {tap} of the converters has {got.round(4)} V in the schematic and {want[:, tap].round(4)} V in the simulator'
    except np.linalg.LinAlgError: return 'no solution'
    return None

def changes(p):
    """Every value a different one, every wire to ground or nowhere, every two pins of a part exchanged. The jack, test points and what is not in use stay out."""
    spare = {('IC1', k) for k in '12 13 14'.split()} | {('IC2', k) for k in '8 9 10 12 13 14'.split()}
    for ref, x in p.items():
        if x['kind'] in ('TEST', 'JACK_12V'): continue
        def with_(**new): q = dict(p); q[ref] = {**x, **new}; return q
        if x['kind'] in ('R', 'C'):
            for f in (.6, 1.6): yield f'{ref} {parts.text(value(x["value"])*f)} for {x["value"]}', with_(value=parts.text(value(x['value'])*f))
        pins = {k: v for k, v in x['pins'].items() if v != 'NC' and (ref, k) not in spare}
        for k, net in pins.items():
            for to in {'GND', 'nowhere'}-{net}: yield f'{ref} pin {k} to {to} instead of {net}', with_(pins={**x['pins'], k: to})
        for a, b in itertools.combinations(pins, 2):
            same = {frozenset('36'), frozenset('45')} if x['kind'] == 'RELAY' else set()
            if pins[a] != pins[b] and frozenset(a+b) not in same and not (x['kind'] in ('R', 'C', 'FUSE', 'JUMPER', 'TIE') or x['value'].startswith('NTC')): yield f'{ref} pins {a} and {b} exchanged', with_(pins={**x['pins'], a: pins[b], b: pins[a]})
    q = copy.deepcopy(p); q['K1']['pins'], q['K2']['pins'] = {**p['K1']['pins'], '3': 'CD', '6': 'CD'}, {**p['K2']['pins'], '3': 'CMID', '6': 'CMID'}; yield 'the contacts of K1 and K2 exchanged', q

def mistakes(seen, part=0, of=1):
    """How many changed schematics were tried, and which of them went unnoticed."""
    tried = [x for i, x in enumerate(changes(schematic())) if i%of == part]; return len(tried), [what for what, q in tried if differs(q, seen) is None]
