"""Our own designs as Pedal Box pedals, made from each design's part list.

    python designs.py status          which pedals are behind their design
    python designs.py build [Name]    write pedals/<category>/<Name R#>/pedal.txt and its faceplate spec again
    python designs.py face [Name]     draw the face pictures (FaceplateMaker)
    python designs.py check [Name]    play them and compare with ngspice running each design's own simulation deck

The folder and the name in the plugin carry the revision (Argus R1). The first lines of pedal.txt say which file and commit it was
made from, and the plugin shows the commit under the pedal. A new revision gets a new folder, so songs saved with the old one keep it.
Solder jumpers are as the board leaves the factory, except the Muff-TS gate (JP2), which is a switch. Trimmers are knobs here."""
import csv, hashlib, json, math, re, subprocess, sys
from pathlib import Path
from build import HERE, PCBSTUFF

BC847C = 'NPN IS=1.822E-14 BF=600 NF=.9932 ISE=2.894E-16 NE=1.4 IKF=.1357 VAF=82 NR=.9931 ISC=1.784E-14 NC=1.4 BR=10.04 IKR=.105 VAR=17 RB=10 RE=.649 RC=.7014 CJE=1.244E-11 VJE=.7579 MJE=.3656 TF=4.908E-10 CJC=3.347E-12 VJC=.5463 MJC=.391'
B5819W = 'D IS=31.7u N=1.373 RS=.051 CJO=110p M=.35'
L, M_, R_ = -20.32, 0, 20.32; TOP, LOW, IN_, LAMP = 38.1, 12.7, -10.16, -7.62   # columns and rows of the PedalPCB drilling, mm; IN_ = trimmers inside the box, drawn below the others

# A and C pots get the 15 % curve, 15A and 15C.
# knobs: name, part in the design, x, y, start.   switch: name, x, y, start, {position: contacts that are closed, as part:pin pin}
# swap: a second switch that puts another transistor in a socket: name, x, y, start, part, {position: (model, jumpers that are on)}
DESIGNS = {
 'Argus': dict(rev='R1', source='Argus-v1/build-r1/netlist.csv', about='Two-transistor fuzz with a gate and three tones',
    knobs=[('Gate', 'GATE', L, TOP, 0), ('Sustain', 'SUSTAIN', M_, TOP, 0.763), ('Body', 'BODY', R_, TOP, 0.61), ('Output', 'OUTPUT', L, LOW, 0.39), ('Input', 'INPUT', R_, LOW, 1)],
    switch=('Tone', M_, LOW, 'Scoop', {'Sine': ('TONE.1:23', 'TONE.2:56'), 'Square': ('TONE.1:23', 'TONE.2:45'), 'Scoop': ('TONE.1:12', 'TONE.2:45')}),
    models={'BC847C': BC847C, 'B5819W': 'D IS=3.2u N=1.04 RS=.05 CJO=190p'},
    face=dict(title='ARGUS', subtitle='SINE  /  SQUARE  /  SCOOP', background=['#2f5d7c', '#0d1d2b'], ink='#e9f1f4', lever=['SINE', 'SCOOP'])),
 'Arkaim': dict(rev='R1', source='Arkaim-Megalith-v1/build-r1/netlist.csv', about='Mountainking Megalith circuit, own board',
    knobs=[('Output', 'OUTPUT', L, TOP, .05), ('Slope', 'SLOPE', M_, TOP, 0.39), ('Input', 'INPUT', R_, TOP, 1), ('Notch', 'NOTCH', L, LOW, 0.39), ('"Low cut"', 'CUT', R_, LOW, 0), ('More', 'MORE', L, IN_, .5)],
    switch=('Shift', M_, LOW, '1060 Hz', {'600 Hz': ('SHIFT.1:12', 'SHIFT.2:45'), '1060 Hz': (), '710 Hz': ('SHIFT.1:23', 'SHIFT.2:56')}),
    models={'BC847C': BC847C, 'B5819W': B5819W, 'red': 'D IS=1.5e-19 N=1.84 RS=3 CJO=30p',
            'S8050': 'NPN IS=7.55e-14 BF=274 ISE=1.66e-13 NE=1.5 VAF=110 IKF=.438 RB=60 RC=.25 RE=.11 CJE=45p VJE=.75 MJE=.374 CJC=13.1p VJC=.49 MJC=.36 TF=.46n TR=50n'},
    face=dict(title='ARKAIM', subtitle='MEGALITH FUZZ', background=['#8a8577', '#33302a'], ink='#f4efe2', lever=['600', '710'])),
 'Percolator': dict(rev='R1', source='Percolator-v1/build-r1/netlist.csv', about='Harmonic Percolator with a riff and a chord sound', out='TOUT',
    knobs=[('Volume', 'VOLUME', L, TOP, 0.805), ('Gain', 'GAIN', R_, TOP, 1), ('Tilt', 'TILT', L, LOW, .5), ('Mid', 'MID', R_, LOW, .5), ('Boost', 'BOOST', L, IN_, .75), ('Sub', 'SUB', M_, IN_, 1), ('Level', 'LEVEL', R_, IN_, 1)],
    switch=('Sound', M_, 25.4, 'Riff', {'Riff': ('S1.1:23', 'S1.2:56', 'S1.3:89', 'S1.4:12 11'), 'Chord': ('S1.1:21', 'S1.2:54', 'S1.3:87', 'S1.4:10 11')}),
    swap=('Transistor', M_, 45.5, 'Germanium', 'Q1', {'Germanium': ('germanium', ('JP1',)), 'Silicon': ('2N3906', ())}),
    models={'B5819W': 'D IS=3u N=1.05 RS=.1 CJO=110p M=.4', 'BC847C': 'NPN IS=18.2f BF=525 NF=.9932 VAF=82 IKF=.109 ISE=.29f NE=1.4 BR=8.3 RB=10 RC=1 CJE=12.4p CJC=3.35p TF=.49n TR=90n',
            'zener': 'D IS=1f N=1 RS=10 CJO=40p', '1N34A': 'D IS=.2u N=1.3 RS=7 CJO=.5p VJ=.1 M=.27', '2N7002': 'NJF BETA=.075 VTO=-2.9 LAMBDA=.01 IS=1e-18', 'germanium': None,
            '2N3906': 'PNP IS=1.4f BF=200 VAF=19 IKF=80m RB=10 RC=2.5 CJE=8p CJC=9.7p TF=.18n TR=34n'},
    opamp=dict(gbw=2.2e6, low=.05, high=.05, ro=10, sections={'A': (3, 2, 1), 'B': (5, 6, 7), 'C': (10, 9, 8)}, supply=(4, 11), iq='4.4m'),
    led=(0, 7.62), face=dict(title='PERCOLATOR', subtitle='RIFF  /  CHORD', background=['#b98a4e', '#3a2110'], ink='#fbf0d9', lever=['RIFF', 'CHORD'], swap=['GERMANIUM', 'SILICON'])),
 'Hyper Fuzz': dict(rev='R1', source='Hyper-Fuzz-v1/build-r1/netlist.csv', about='Boss FZ-2 with a blend knob',
    knobs=[('Gain', 'GAIN', R_, LOW, 0.39), ('Blend', 'BLEND', R_, TOP, .5), ('Level', 'LEVEL', L, LOW, 0.657), ('Treble', 'TREBLE', M_, TOP, .5), ('Bass', 'BASS', L, TOP, .5)],      # places as on the board
    switch=('Octave', M_, LOW, 'On', {'On': ('OCTAVE:12',), 'Off': ()}),
    models={'BC847C': 'NPN IS=1e-14 BF=500 VAF=100 CJE=8p CJC=3p TF=.4n RB=100', '1N4148W': 'D IS=2.52n RS=.568 N=1.752 CJO=4p TT=20n', 'B5819W': 'D IS=390n RS=.115 N=1 CJO=200p'},
    opamp={u: dict(gbw=2.5e6, low=1.5, high=1.5, ro=100, sections={'A': (3, 2, 1), 'B': (5, 6, 7)}, supply=(8, 4), iq=iq) for u, iq in (('TL072', '2.8m'), ('NE5532', '8m'))},
    values={'C1': '12u', 'C25': '12u', 'C26': '12u', 'C3': '18u', 'C11': '44u'},      # what is left of the big ceramics at their DC voltage, as in the design's own simulation
    face=dict(title='HYPER FUZZ', subtitle='OCTAVE ON  /  OFF', background=['#7a3b8f', '#1f0d2b'], ink='#f3e6f7', lever=['OCT', 'OFF'])),
 'Muff-TS': dict(rev='R4', source='muff-ts-r1/circuit.py', about='Green Russian Big Muff with a blendable Tube Screamer in front and the gate mod',
    knobs=[('Volume', 'RV3', L, TOP, 0.657), ('Tone', 'RV2', M_, TOP, .5), ('Sustain', 'RV1', R_, TOP, 0.39), ('"TS tone"', 'RV4', L, LOW, .5), ('Blend', 'RV5', R_, LOW, .5), ('"TS drive"', 'RV6', L, IN_, .3), ('"TS level"', 'RV7', R_, IN_, .5), ('Gate', 'RV8', M_, IN_, 0)],      # Gate last: automation goes by place in this list
    switch=('"Gate mod"', M_, 10.16, 'On', {'On': ('JP2:12',), 'Off': ()}),      # a solder jumper on the board
    models={'BC847C': BC847C, '1N4148W': 'D IS=4.352n N=1.906 RS=.6458 CJO=7.048p VJ=.869 M=.03 TT=3.48n', 'B5819W': B5819W},
    opamp=dict(gbw=10e6, low=1.3, high=1.6, ro=75, rin='1Meg', sections={'A': (3, 2, 1), 'B': (5, 6, 7)}, supply=(8, 4), iq='8m'), closed=('JP1',),
    led=(0, 22.1), face=dict(title='MUFF-TS', subtitle='FUZZ  +  OVERDRIVE', background=['#2f6a45', '#0c1f13'], ink='#f3d27a', lever=['GATE MOD', 'OFF'])),
 'Clean Boost': dict(rev='R2', source='clean-boost-r2/circuit.py', about='Op-amp boost, 0 to +20.6 dB',
    knobs=[('Level', 'RV1', M_, 25.4, 0.39)], models={'B5819W': B5819W},
    opamp=dict(gbw=3e6, low=1.2, high=1.2, ro=300, sections={'A': (3, 2, 1)}, supply=(8, 4), iq='2.8m'), open=('JP1',),
    face=dict(title='CLEAN\nBOOST', subtitle='0  TO  +20 dB', background=['#e8e2d2', '#a79f8a'], ink='#2a2620')),
}

# ---------------------------------------------------------------- from a design's part list to parts
def value(v):
    """4k7, 100R, 2M, 390 as the engine reads them (its M is milli, as in Spice)."""
    v = re.sub(r'^(\d+)([RkMnpu])(\d+)$', r'\1.\3\2', v); return v.replace('M', 'Meg').replace('R', '')

def parts(d, text):
    """[(ref, kind, value, {pin: node})] of what makes sound. Bypass, jacks and the lamp are left out."""
    out = []; node = lambda n: {'GND': '0', 'DC': 'JACK9'}.get(n, n)          # DC is a word of its own in a V line
    if d['source'].endswith('.csv'):
        for r in csv.DictReader(text.splitlines()):
            p = r['part']; n = {k: node(v) for k, v in (q.split('=') for q in r['pins'].split())}
            if r['block'] == 'bypass' or p.startswith('DC jack') or 'LED1_A' in n.values() or 'not fitted' in p: continue
            kind = next(k for k, words in dict(R=('resistor',), C=('capacitor', 'electrolytic'), P=('pot', 'trimmer'), S=('switch', 'toggle', 'jumper'), Q=('Si NPN', 'Ge PNP', 'Ge or Si PNP'), M=('N-MOSFET',), U=('quad op-amp', 'dual op-amp'), D=('Schottky', 'zener', 'LED', 'Ge diode', 'Si diode')).items() if p.startswith(words))
            if kind == 'Q': n = [n[k] for k in 'CBE']
            elif kind == 'M': n = [n[k] for k in 'DGS']
            elif kind == 'D': n = [n[k] for k in 'AK']
            taper = p.split()[1][0] if kind == 'P' else ''
            out.append((r['ref'], kind, (taper if taper in 'ABC' else 'B')+r['value'] if kind == 'P' else 'germanium' if 'PNP' in p and p.startswith('Ge') else 'zener' if p == 'zener' else r['value'], n))
    else:
        for l in re.search(r'LINES = """\n(.*?)"""', text, re.S)[1].strip().splitlines():
            ref, v, foot, _, *n = l.split(); n = [node(q) for q in n]
            if ref[0] == 'J' and ref[1].isdigit() or 'LEDA' in n: continue
            kind = {'RV': 'P', 'JP': 'S'}.get(ref[:2], ref[0])
            if kind == 'P' and v[0] not in 'ABC': v = 'B'+v
            if kind == 'Q': n = [n[2], n[0], n[1]]                             # pads B E C
            elif kind == 'D': n = [n[1], n[0]]                                # pads K A
            else: n = {str(i+1): q for i, q in enumerate(n)}
            out.append((ref, kind, v, n))
    return out

def germanium():
    """The Percolator's germanium transistor, the best one measured so far: a TG5S with hFE 48.8 and 98 uA of leakage."""
    f = HERE/'results/germanium.json'
    if not f.exists():
        code = "import sys, json; sys.path.insert(0, sys.argv[1]); import models as m; print('@'+m.ge(*m.fit(48.8, 98)))"
        r = subprocess.run([sys.executable, '-c', code, str(PCBSTUFF/'Percolator-References-v1')], capture_output=True, text=True, check=True, cwd=PCBSTUFF/'Percolator-References-v1').stdout.split('@')[1]
        f.write_text(json.dumps(re.search(r'PNP\((.*)\)', r)[1]))
    return 'PNP '+' '.join(q for q in json.loads(f.read_text()).split() if q.split('=')[0] not in ('EG', 'XTI', 'TNOM'))

def amplifier(o, name='opamp'):
    """One op-amp: a single pole, an output that stops at its distance from each rail, an output resistance. .6 V is the drop of the limiting diodes."""
    return ['', f"* {'Op-amp' if name == 'opamp' else name}: {o['gbw']/1e6:g} MHz, output stops {o['low']} V above the lower and {o['high']} V below the upper supply",
            f'.subckt {name} plus minus out vcc vee', f"Rin plus minus {o.get('rin', '1e9')}", 'Ggain 0 stage plus minus 1m', 'Rgain stage 0 1e8', f"Cgain stage 0 {1e-3/(2*3.14159265*o['gbw']):.4g}",
            f"Vhigh vcc top {o['high']+.6:g}", 'Dhigh stage top opamp_limit', f"Vlow bottom vee {o['low']+.6:g}", 'Dlow bottom stage opamp_limit', f"Gout 0 out stage out {1/o['ro']:.4g}", '.ends']

def circuit(d, text):
    """Knob lines and circuit lines."""
    P = {p[0]: p for p in parts(d, text)}; c, used, seen = [], set(), set(); model = lambda v: re.sub(r'\W', '_', v)
    knob = {ref: name for name, ref, *_ in d['knobs']}; sw = d.get('switch')
    head = ['*       name        x mm   y mm   start', *(f'.knob   {n:10s} {x:7g} {y:6g}   {s:g}' for n, _, x, y, s in d['knobs'])]
    if sw: head.append(f'.switch {sw[0]:10s} {sw[1]:7g} {sw[2]:6g}   '+f'"{sw[3]}"  '+' '.join(f'"{q}"' for q in sw[4]))
    swap = d.get('swap'); inserts = {swap[4]: swap} if swap else {}; jumpers = {j: [p for p, (_, js) in swap[5].items() if j in js] for _, js in swap[5].values() for j in js} if swap else {}
    if swap: head.append(f'.switch {swap[0]:10s} {swap[1]:7g} {swap[2]:6g}   '+f'"{swap[3]}"  '+' '.join(f'"{q}"' for q in swap[5]))
    supply = next(n[0] for r, k, _, n in P.values() if k == 'D' and n[0] in ('V9', 'JACK9', 'BAT'))
    c += ['* The guitar side as a buffered pedal or an interface, a 9 V supply, and the next input', 'RSOURCE SRC IN 1k', f'VSUPPLY {supply} 0 9', f"RLOAD {d.get('out', 'OUT')} 0 1Meg", '']
    for ref, kind, v, n in P.values():
        if ref in d.get('open', ()): seen.add(ref); continue
        name = ref if ref[0] == kind else kind+'_'+ref
        if kind in 'RC':
            a, b = n.values(); v = value(d.get('values', {}).get(ref, v)); c.append(f'{ref} {a} {b} {".001" if v == "0" else v}')
        elif kind == 'P': c.append(f"{'P_'+ref} {n['1']} {n['2']} {n['3']} {value(v[1:])} {'B' if v[0] == 'B' else '15'+v[0]} {knob[ref]}"); seen.add(ref)
        elif kind == 'S':
            if ref in jumpers: c.append(f"S_{ref} {n['1']} {n['2']} {swap[0]} "+' '.join(f'"{p}"' for p in jumpers[ref]))
            if ref in d.get('closed', ()): c.append(f"{ref.replace('JP', 'R_JP')} {n['1']} {n['2']} .001")
        elif kind == 'D': c.append(f'{name} {n[0]} {n[1]} {model(v)}'); used.add(v)
        elif ref in inserts:
            for pos, (m, _) in swap[5].items(): c += [f'.only {swap[0]} "{pos}"', f'{name} {" ".join(n)} {model(m)}']; used.add(m)
            c.append('.always')
        elif kind == 'Q': c.append(f'{name} {" ".join(n)} {model(v)}'); used.add(v)
        elif kind == 'M':
            c += [f'* {ref} {v}: a JFET with 5 V in its gate follows the same curve as the MOSFET', f'J_{ref} {n[0]} {ref}_G {n[2]} {model(v)}', f'V_{ref} {n[1]} {ref}_G 5', f'C_{ref}GS {n[1]} {n[2]} 25p', f'C_{ref}GD {n[1]} {n[0]} 12p']; used.add(v)
        elif kind == 'U':
            many = v in d['opamp']; o = d['opamp'][v] if many else d['opamp']; up, down = (n[str(q)] for q in o['supply'])
            c += [f'X{ref}{s} {" ".join(n[str(q)] for q in pins)} {up} {down} {v if many else "opamp"}' for s, pins in o['sections'].items()]+[f"I_{ref} {up} {down} {o['iq']}"]
        else: raise ValueError(ref)
    assert set(knob) <= set(P) and not set(knob)-seen, (knob, seen)
    if sw:
        at = {}
        for pos, contacts in sw[4].items():
            for q in contacts: at.setdefault(q, []).append(pos)
        for i, (q, pos) in enumerate(at.items(), 1):
            ref, pins = q.split(':'); a, b = pins.split() if ' ' in pins else pins; n = P[ref][3]
            if len(pins) == 4: a, b = pins[:2], pins[2:]                       # two-digit pins
            if 'NC' not in (n[a], n[b]): c.append(f'S{i} {n[a]} {n[b]} {sw[0]} '+' '.join(f'"{p}"' for p in pos))
        assert {p[0] for p in P.values() if p[1] == 'S'}-set(d.get('open', ()))-set(d.get('closed', ()))-set(jumpers) == {q.split(':')[0] for q in at}
    c += ['']+[f'.model {model(k)} {m or germanium()}' for k, m in d['models'].items() if k in used]; assert used == set(d['models']), used
    o = d.get('opamp', {}); many = o if 'gbw' not in o else {'opamp': o}      # one op-amp for all of the design, or one for each part name
    return head, c+[l for n, q in many.items() for l in amplifier(q, n)]+(['.model opamp_limit D IS=1e-14 N=1'] if o else [])

# ---------------------------------------------------------------- the version marks
def git(*a): return subprocess.run(['git', *a], cwd=PCBSTUFF, capture_output=True, text=True, check=True).stdout.strip()
def folder(name):
    """The pedal's folder, in whichever category it is; a new one goes to Personal, which git ignores."""
    n = f"{name} {DESIGNS[name]['rev']}"; return next((HERE/'pedals').glob('*/'+n), HERE/'pedals/Personal'/n)
def digest(lines): return hashlib.sha1('\n'.join(lines).encode()).hexdigest()[:8]

def pedal(name):
    """The text of pedal.txt as the design is now, and its mark: commit, date and a check sum of the circuit."""
    d = DESIGNS[name]; text = (PCBSTUFF/d['source']).read_text(encoding='utf-8'); head, body = circuit(d, text); full = f"{name} {d['rev']}"
    commit, date = git('log', '-1', '--format=%h %ad', '--date=short', '--', d['source']).split(); edited = bool(git('status', '--porcelain', '--', d['source']))
    mark = commit+('+' if edited else ''); led = d.get('led', (0, LAMP)); lines = [*head, *body]
    return '\n'.join([f"* Made by designs.py from the design's own part list. Change it there and run: python designs.py build", f"* design {d['source']}", f"* revision {d['rev']}", f'* commit {mark} {date}', f'* circuit {digest(lines)}',
        f'.pedal "{full}"', f'.version "{d["rev"]} {mark}"', f'.about "{d["rev"]}, {date}, {mark}. {d["about"]}"', '.face face.png 56 111', f'.led {led[0]:g} {led[1]:g}', '.foot 0 -45.1', '.in SRC', f".out {d.get('out', 'OUT')}", '', *lines, ''])

def marks(text): return {k: re.search(rf'^\* {k} (.*)$', text, re.M)[1] for k in ('design', 'revision', 'commit', 'circuit')}

def status(names):
    """One line per pedal; returns the names that need work."""
    behind = []
    for n in names:
        f = folder(n)/'pedal.txt'; d = DESIGNS[n]; now = marks(pedal(n)); src = PCBSTUFF/d['source']
        if not f.exists(): print(f'{n:12s} not made yet'); behind.append(n); continue
        text = f.read_text(encoding='utf-8'); was = marks(text); notes = []; lines = text.rstrip('\n').split('\n'); body = lines[lines.index('')+1:]
        if digest(body) != was['circuit']: notes.append('pedal.txt was edited by hand'); behind.append(n)
        if was['circuit'] != now['circuit']: notes.append(f"BEHIND: the circuit has changed, design is at {now['commit']}"); behind.append(n)
        elif was['commit'] != now['commit']: notes.append(f"same circuit, design file is at {now['commit']}")
        if src.parent.name.startswith('build-r'): newer = [q.name for q in src.parent.parent.glob('build-r*') if int(re.search(r'\d+$', q.name)[0]) > int(src.parent.name[7:])]
        else: newer = [f"title says {t}" for t in re.findall(r'^# .*\b(R\d+)\b', (src.parent/'README.md').read_text(encoding='utf-8'), re.M)[:1] if t != d['rev']]
        if newer: notes.append('NEWER REVISION: '+', '.join(newer)); behind.append(n)
        print(f"{n:12s} {was['revision']}  {was['commit']:20s} "+('; '.join(notes) or 'up to date'))
    return list(dict.fromkeys(behind))

def faceplate(name):
    d = DESIGNS[name]; f = d['face']; inside = lambda y: y == IN_; label = lambda q: q.strip('"').upper(); ks = sorted(d['knobs'], key=lambda k: (-k[3], k[2])); sw, swap = d.get('switch'), d.get('swap')      # Faceplate Maker numbers them in reading order
    layout = dict(pots=[[x, y] for _, _, x, y, _ in ks], led=list(d.get('led', (0, LAMP))))
    labels = {f'K{i}': label(n)+('\n(INSIDE)' if inside(y) else '') for i, (n, _, _, y, _) in enumerate(ks, 1)}
    at = [k[2:4] for k in ks]+([sw[1:3]] if sw else [])+([swap[1:3]] if swap else []); apart = min([30]+[math.dist(a, b) for i, a in enumerate(at) for b in at[:i]])       # knob size as in the plugin's window
    levers = sorted([(q[1:3], f[k]) for q, k in ((sw, 'lever'), (swap, 'swap')) if q], key=lambda t: (-t[0][1], t[0][0]))
    if levers: layout['toggles'] = [list(xy) for xy, _ in levers]; labels |= {f'T{i}': l for i, (_, l) in enumerate(levers, 1)}
    return dict(name=f"{name} {d['rev']}".replace(' ', '-'), enclosure='125B', layout=layout, knob_d=round(min(max(.74*apart, 9), 19), 1), notes='For the plugin, made by designs.py. Knobs marked INSIDE are trimmers on the board.', labels=labels,
                front=dict(title=f['title'], subtitle=f"{f['subtitle']}   {d['rev']}", background=dict(gradient=f['background'], direction='vertical'), grain=6, label_color=f['ink'], title_color=f['ink'], subtitle_color=f['ink'], shadow=f['ink'][1] in 'ef' and name != 'Clean Boost'))

def build(names):
    for n in names:
        p = folder(n); (p/'faceplate').mkdir(parents=True, exist_ok=True); (p/'pedal.txt').write_text(pedal(n), encoding='utf-8', newline='\n')
        (p/'faceplate/faceplate.json').write_text(json.dumps(faceplate(n), indent=1), encoding='utf-8', newline='\n'); print('wrote', (p/'pedal.txt').relative_to(HERE))

if __name__ == '__main__':
    what, name = (sys.argv[1:]+['status', ''])[0] if len(sys.argv) > 1 else 'status', ' '.join(sys.argv[2:])
    names = [n for n in DESIGNS if not name or n.lower() == name.lower()]; assert names, f'no design called {name}'
    if what == 'status': sys.exit(bool(status(names)))
    elif what == 'build': build(names)
    elif what == 'face':
        for n in names: subprocess.run([sys.executable, str(HERE/'build.py'), 'face', folder(n).name], check=True)
    elif what == 'check': import designs_check; designs_check.main(names)
    else: print(__doc__)
