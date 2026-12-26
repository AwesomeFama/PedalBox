"""Builds the tester's circuit board from draw.py's parts and the schematic, checks it and writes JLCPCB's order files.

Run with KiCad's own Python after draw.py (which resets the project file that holds the board rules):
    "E:\\Ohjelmat\\KiCad\\9.0\\bin\\python.exe" board.py

Steps: sockets, jack and Nano at fixed places -> annealed placement of the small parts -> Freerouting -> names -> ground pours -> DRC with
schematic parity -> gerbers, BOM and CPL. SCORE=1 stops after the placement, TRIAL=1 after the DRC; SEED= picks the placement and
WORK= puts everything in another folder, so that several seeds can run at once (four; six ran out of memory).

Coordinates are mm from the board's top left corner. Cables leave at the top edge, the part under test sits at the bottom edge.
JLCPCB fits the surface-mount parts except the relays and F1, all on the top side. The relays, F1, the Nano's strips, the sockets, the
jack, the add-on headers and the thermistor's connector are soldered by hand.
"""
import os, re, sys, json, math, random, subprocess as sp, zipfile, csv, shutil
import xml.etree.ElementTree as ET
from pathlib import Path
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pcbnew as K
import draw

FPLIB = Path(sys.executable).resolve().parents[1]/'share'/'kicad'/'footprints'
CLI = str(Path(sys.executable).resolve().parent/'kicad-cli.exe')
FREEROUTING = draw.TOOLS.parent/'freerouting'/'freerouting-2.6.0.jar'
STEM = draw.STEM
OX, OY, W, H = 50.0, 50.0, 100.0, 80.0         # the board's corner on the page, and its size: up to 100 x 100 mm is JLCPCB's cheapest class
PITCH = 2.54
SEED = int(os.environ.get('SEED', 4))
WORK = Path(os.environ.get('WORK', HERE)).resolve()
if WORK != HERE:
    WORK.mkdir(parents=True, exist_ok=True)
    for n in (f'{STEM}.kicad_sch', f'{STEM}.kicad_pro', 'Pedal.kicad_sym', 'sym-lib-table'): shutil.copy(HERE/n, WORK/n)
os.chdir(WORK)
pcbfn, OUT = WORK/f'{STEM}.kicad_pcb', WORK/'route'; OUT.mkdir(exist_ok=True)
def mm(v): return K.FromMM(v)
def V(x, y): return K.VECTOR2I(mm(OX+x), mm(OY+y))
def back(v): return (round(K.ToMM(v.x)-OX, 4), round(K.ToMM(v.y)-OY, 4))
def box_of(it, *a): bb = it.GetBoundingBox(*a); p, q = back(bb.GetOrigin()), back(bb.GetEnd()); return (min(p[0], q[0]), min(p[1], q[1]), max(p[0], q[0]), max(p[1], q[1]))
def cli(*a): return sp.run([CLI, *a], capture_output=True, text=True)

# ---- parts and nets: names, fields and symbol ids come from KiCad's own netlist of the schematic
P = draw.parts()
for r, p in P.items(): p['pins'] = {k: f'NC_{r}_{k}' if n == 'NC' else n for k, n in p['pins'].items()}
r = cli('sch', 'export', 'netlist', '--format', 'kicadxml', '-o', str(OUT/'n.xml'), f'{STEM}.kicad_sch'); assert not r.returncode, r.stderr
XML = ET.parse(OUT/'n.xml').getroot()
COMP = {c.get('ref'): c for c in XML.iter('comp')}
assert set(COMP) == set(P), set(COMP) ^ set(P)
NETNAME = {}
for n in XML.iter('net'):
    nodes = {P[x.get('ref')]['pins'][x.get('pin')] for x in n.iter('node')}
    assert len(nodes) == 1, (n.get('name'), nodes)
    full = n.get('name'); full = full.replace('/', '{slash}') if full.startswith('unconnected-') else full        # as the schematic itself writes it
    assert NETNAME.setdefault(nodes.pop(), full) == full, full
FITTED = [r for r, p in P.items() if p.get('lcsc') and not p.get('hand')]                 # by JLCPCB
FIXED = {'A1': (26.0, 41.6, 180), 'J1': (38.0, 13.6, 270), 'J2': (56.0, 74.0, 90),
         'J5': (56.0+6*PITCH, 74.0, 0), 'J6': (47.5, 73.0, 0), 'J3': (80.5, 71.0, 90), 'J4': (86.0, 44.5, 0),
         'NT1': (56.0+2*PITCH, 71.5, 90)}      # CAL stands two holes away from the part's row; what reads E begins right at the part's E hole
HOLES = [(4.5, 4.5), (W-4.5, 4.5), (4.5, H-4.5), (W-4.5, H-4.5)]
movable = [r for r in P if r not in FIXED]

# ---- board and rules
if pcbfn.exists(): pcbfn.unlink()
board = K.NewBoard(str(pcbfn))
ds = board.GetDesignSettings()
ds.m_TentViasFront = ds.m_TentViasBack = True
ds.m_CopperEdgeClearance = mm(.3); ds.m_MinClearance = mm(.15); ds.m_TrackMinWidth = mm(.2)
ds.m_ViasMinSize = mm(.6); ds.m_ViasMinAnnularWidth = mm(.15); ds.m_MinThroughDrill = mm(.3); ds.m_HoleClearance = mm(.25); ds.m_HoleToHoleMin = mm(.5)
ds.SetBoardThickness(mm(1.6))
ds.m_MinResolvedSpokes = 1          # every ground pad has a routed track as well, so one spoke of the pour is enough
ns = ds.m_NetSettings
def rules(c, track, gap): c.SetTrackWidth(mm(track)); c.SetClearance(mm(gap)); c.SetViaDiameter(mm(.6)); c.SetViaDrill(mm(.3))
rules(ns.GetDefaultNetclass(), .25, .2)
# The ADCs' pads are 0.2 mm apart and the DAC's 0.15 mm (its pads get a rule of their own below), so +5V and GND keep to the default. The lines to the part keep half a millimetre from
# everything: leakage. What has 12 V, also only through the coil of an open relay, and the ground pours keep FAR from them. Only at IC2 are they closer: its inputs, behind R41 and R42, are the
# neighbours of its supply pin. The bus, which moves while the converters read, keeps ASIDE from what they read and from E.
FAR, ASIDE = 2., .5
CLASSES = {'Power': (.5, .25, ('IN', 'FUSED', 'V12', '+12V')), 'Coils': (.25, .2, ('L1', 'L2', 'L3', 'L4')), 'Pins': (.25, .5, ('PIN_C', 'PIN_B', 'CL', 'BL')), 'Inputs': (.25, .5, ('CI', 'BI')),
           'Bus': (.25, .2, ('SDA', 'SCL', 'SYNC')), 'Taps': (.25, .2, ('S_BD', 'S_BF', 'S_CD', 'S_CF', 'S_EC', 'S_EB', 'S_T', 'EM', 'E_SENSE')), 'Emitter': (.5, .2, ('PIN_E',))}
ASUNDER = [('Power', 'Pins', FAR), ('Coils', 'Pins', FAR), ('Coils', 'Inputs', FAR), ('Bus', 'Taps', ASIDE), ('Bus', 'Emitter', ASIDE)]
for name, (track, gap, members_) in CLASSES.items():
    c = K.NETCLASS(name); rules(c, track, gap); ns.SetNetclass(name, c)
    for n in members_: ns.SetNetclassPatternAssignment(NETNAME[n], name)
nets = {}
for n in sorted({n for p in P.values() for n in p['pins'].values()}): nets[n] = K.NETINFO_ITEM(board, NETNAME[n]); board.Add(nets[n])
board.SynchronizeNetsAndNetClasses(True)
edge = K.PCB_SHAPE(board); edge.SetShape(K.SHAPE_T_RECT); edge.SetStart(V(0, 0)); edge.SetEnd(V(W, H)); edge.SetLayer(K.Edge_Cuts); edge.SetWidth(mm(.1)); board.Add(edge)
def keepout(x0, y0, x1, y1, pour=True):        # no tracks or vias
    ka = K.ZONE(board); ka.SetIsRuleArea(True); ka.SetLayerSet(K.LSET.AllCuMask()); ka.SetDoNotAllowTracks(True); ka.SetDoNotAllowVias(True)
    ka.SetDoNotAllowCopperPour(not pour); ka.SetDoNotAllowPads(False); ka.SetDoNotAllowFootprints(False)
    o = ka.Outline(); o.NewOutline()
    for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)): o.Append(mm(OX+x), mm(OY+y))
    board.Add(ka)
for a in ((0, 0, W, .4), (0, H-.4, W, H), (0, 0, .4, H), (W-.4, 0, W, H)): keepout(*a)
for x, y in HOLES: keepout(x-3.3, y-3.3, x+3.3, y+3.3, False)                              # room for a screw head

# ---- footprints
F = {}
for ref, p in P.items():
    lib, name = p['fp'].split(':'); f = K.FootprintLoad(str(FPLIB/f'{lib}.pretty'), name); assert f, (ref, lib, name)
    c = COMP[ref]
    f.SetFPID(K.LIB_ID(lib, name)); f.SetReference(ref); f.SetValue(c.findtext('value')); f.SetPath(K.KIID_PATH('/'+c.findtext('tstamps').split()[0]))
    for fld in c.iter('field'):
        if fld.get('name') == 'Footprint': continue
        f.SetField(fld.get('name'), fld.text or ''); f.GetFieldByName(fld.get('name')).SetVisible(False)
    f.SetExcludedFromPosFiles(ref not in FITTED); f.SetExcludedFromBOM(False)
    pads = {pd.GetNumber(): pd for pd in f.Pads()}
    if P[ref].get('hand'):                                                                 # solder paste would leave lumps where JLCPCB fits nothing
        for pd in f.Pads(): ls = pd.GetLayerSet(); ls.RemoveLayer(K.F_Paste); pd.SetLayerSet(ls)
    assert set(pads)-set(p['pins']) == ({'3'} if ref == 'J1' else set()), (ref, set(pads) ^ set(p['pins']))   # the jack's switch is not used
    for num, n in p['pins'].items():
        pads[num].SetNet(nets[n])
        if n == 'GND' and ref in ('IC3', 'IC4', 'IC5'): pads[num].SetLocalZoneConnection(K.ZONE_CONNECTION_FULL)    # no room for spokes between these pads
    if ref == 'IC5':
        for pd in f.Pads(): pd.SetLocalClearance(mm(.15))
    f.Reference().SetVisible(False); f.Value().SetVisible(False); board.Add(f); F[ref] = f
for ref, (x, y, deg) in FIXED.items(): F[ref].SetOrientationDegrees(deg); F[ref].SetPosition(V(x, y))
for i, (x, y) in enumerate(HOLES, 1):
    f = K.FootprintLoad(str(FPLIB/'MountingHole.pretty'), 'MountingHole_3.2mm_M3'); f.SetFPID(K.LIB_ID('MountingHole', 'MountingHole_3.2mm_M3')); f.SetReference(f'H{i}'); f.SetValue('M3')
    f.SetBoardOnly(True); f.SetExcludedFromPosFiles(True); f.SetExcludedFromBOM(True); f.Reference().SetVisible(False); f.Value().SetVisible(False); f.SetPosition(V(x, y)); board.Add(f)
at = lambda ref, num: back(F[ref].FindPadByNumber(str(num)).GetPosition())
assert at('J2', 5)[1] == at('J5', 1)[1] == 74 and at('NT1', 1)[0] == at('J2', 3)[0] and at('NT1', 1)[1] > at('NT1', 2)[1] and at('J5', 1)[0] > at('J2', 5)[0] > at('J2', 1)[0] and at('J3', 5)[0] > at('J3', 1)[0] and at('J3', 2)[1] < at('J3', 1)[1] and at('A1', 16)[1] < 7 and at('J1', 2)[1] < at('J1', 1)[1]

# ---- names at the sockets: (text, x, y, size)
LABELS = [(t, at('J2', i)[0], 77.4, 1.2) for i, t in enumerate(('C', 'B', 'E', 'C', 'B'), 1)]+[('CAL', at('J5', 1)[0], 77.4, 1.2)]
# The add-on headers have a shroud, so the names stand outside it: J3's second row is all GND, J4 has its odd pins on the left.
LABELS += [(t, at('J3', i)[0], at('J3', i)[1]+5.8, 1.0) for i, t in ((1, 'C'), (3, 'B'), (5, 'E'))]+[('GND', at('J3', 4)[0], at('J3', 4)[1]-4.8, 1.0)]
LABELS += [(t, at('J4', i)[0]+(-6.6 if i % 2 else 5.8), at('J4', i)[1], 1.0) for i, t in enumerate(('12V', 'GND', '5V', 'GND', 'SDA', 'SCL', 'D7', 'D8', 'A6', 'A7'), 1)]
LABELS += [('12V DC', 38.0, 16.9, 1.0), ('CENTRE +', 38.0, 18.6, 1.0), ('NTC', at('J6', 1)[0]+1.25, 78.0, 1.0),
           ('ADD-ON SIGNALS', 83.0, 62.0, 1.0), ('ADD-ON POWER', 86.8, 37.9, 1.0), (f'PEDAL BOX TESTER {draw.REV}', 24.0, 77.0, 1.5)]
ink = {}
def ink_box(t, x, y, size):                    # the drawn size of a name
    if (t, size) not in ink:
        s = K.PCB_TEXT(board); s.SetText(t); s.SetTextSize(K.VECTOR2I(mm(size), mm(size))); s.SetTextThickness(mm(max(.15, size*.16)))
        ink[t, size] = K.ToMM(s.GetEffectiveTextShape().BBox().GetWidth())+.1
    w = ink[t, size]; return (x-w/2, y-size/2-.2, x+w/2, y+size/2+.2)

# ---- annealed placement of the small parts
idx = {r: i for i, r in enumerate(movable)}; RS = (0, 90, 180, 270); geo = {}
for r in movable:
    f = F[r]; geo[r] = {}; M = .45 if '_0603_' in P[r]['fp'] or r[:2] == 'TP' else .8       # room for tracks round the courtyard
    for ro in RS:
        f.SetOrientationDegrees(ro); f.SetPosition(V(0, 0)); x0, y0, x1, y1 = box_of(f, False)
        geo[r][ro] = ({pd.GetNumber(): back(pd.GetPosition()) for pd in f.Pads()}, (x0-M, y0-M, x1+M, y1+M))
KEEP = [(x0-1.0, y0-1.0, x1+1.0, y1+1.0) for x0, y0, x1, y1 in (box_of(F[r], False) for r in FIXED)]
KEEP += [(x-3.6, y-3.6, x+3.6, y+3.6) for x, y in HOLES]+[ink_box(*l) for l in LABELS]
LIM = (.8, .8, W-.8, H-.8)
fixed_pin = {(ref, pd.GetNumber()): back(pd.GetPosition()) for ref in FIXED for pd in F[ref].Pads()}
# Lines to the part and the op-amps' minus inputs stay short; the supplies are tied to the capacitors below instead.
WEIGHT = {'GND': 0, '+5V': 0, '+12V': .1, 'V12': .3, 'IN': .5, 'FUSED': .5, 'PIN_C': 4, 'PIN_B': 4, 'PIN_E': 1.5, 'E_SENSE': 1.5, 'CL': 3, 'BL': 3, 'CI': 10, 'BI': 10, 'S_V': .3, 'CM': 3, 'BM': 3, 'EM': 3, 'CP': 1.5, 'BP': 1.5, 'EP': 1.5, 'SDA': .3, 'SCL': .3,
          'DAC_A': .5, 'DAC_B': .5, 'DAC_C': .5, 'DAC_D': .5, 'SYNC': .3, 'D7': .1, 'D8': .1, 'A6': .1, 'A7': .1, 'J_D7': .3, 'J_D8': .3, 'J_A6': .3, 'J_A7': .3, 'RDY_B': .1, 'RDY_C': .1, **{f'K{i}_ON': .4 for i in range(1, 5)}}
members = {}
for ref, p in P.items():
    for num, n in p['pins'].items(): members.setdefault(n, []).append((ref, num))
def pad_on(ref, node): return ref, next(k for k, n in P[ref]['pins'].items() if n == node)
TERMS = [(WEIGHT.get(n, 1), m) for n, m in members.items() if WEIGHT.get(n, 1) > 0 and len(m) > 1]
TERMS += [(3 if n == 'GND' else 8, [pad_on(c, n), pad_on(r, n)]) for c, r, rail in (('C4', 'IC1', '+12V'), ('C5', 'IC2', '+12V'), ('C6', 'IC3', '+5V'), ('C7', 'IC4', '+5V'), ('C8', 'IC5', '+5V')) for n in (rail, 'GND')]
TERMS += [(1, [pad_on(f'D{i+1}', 'V12'), (f'K{i}', '1')]) for i in range(1, 5)]+[(.5, [pad_on('C3', '+5V'), ('A1', '27')])]+[(.3, [pad_on(r, '+5V'), ('A1', '27')]) for r in ('R31', 'R32')]
TERMS += [(.3, [pad_on(r, 'GND'), pad_on(q, 'GND')]) for r, q in (*((f'R{32+i}', f'Q{i}') for i in range(1, 5)), ('R21', 'C12'), ('R23', 'C13'), ('R25', 'C14'), ('R27', 'C15'), ('R29', 'C16'), ('R39', 'C18'))]
TERMS += [(3, [pad_on(c, n), ('J2', k)]) for c, n, k in (('C10', 'PIN_B', '2'), ('C10', 'PIN_E', '3'), ('C11', 'PIN_C', '4'), ('C11', 'PIN_E', '3'))]
TERMS += [(.5, [('TP2', '1'), ('TP3', '1')]), (.5, [('JP1', '1'), ('TP1', '1')])]      # 5 V beside its ground, 12 V beside JP1
PROBES, SLIP = [('TP1', '1'), ('TP2', '1')], 10.                          # millimetres between 12 V and 5 V, so that a probe that slips cannot join them
TERMS += [(-20, PROBES)]                                                  # a negative weight pushes apart, up to SLIP
TERMS += [(2, [pad_on('D6', 'V12'), pad_on('D1', 'V12')]), (1, [pad_on('D6', 'GND'), ('J1', '2')])]      # D6 holds back peaks where they come in
terms_of = {r: [k for k, t in enumerate(TERMS) if any(m[0] == r for m in t[1])] for r in movable}
rng = random.Random(SEED); n_ = len(movable); pos, rot, R = [None]*n_, [0]*n_, [None]*n_
def rect_at(i, x, y, ro): a, b, c, d = geo[movable[i]][ro][1]; return (x+a, y+b, x+c, y+d)
def pin(m):
    i = idx.get(m[0])
    if i is None: return fixed_pin[m]
    dx, dy = geo[m[0]][rot[i]][0][m[1]]; return pos[i][0]+dx, pos[i][1]+dy
def overlap(i, skip=-1):
    a0, a1, a2, a3 = R[i]; s = 0.
    for j, (b0, b1, b2, b3) in enumerate(R):
        if b0 < a2 and b2 > a0 and b1 < a3 and b3 > a1 and j != i and j != skip: ox, oy = min(a2, b2)-max(a0, b0), min(a3, b3)-max(a1, b1); s += min(ox, oy)+.15*ox*oy
    for b0, b1, b2, b3 in KEEP:
        if b0 < a2 and b2 > a0 and b1 < a3 and b3 > a1: ox, oy = min(a2, b2)-max(a0, b0), min(a3, b3)-max(a1, b1); s += min(ox, oy)+.15*ox*oy
    return s
def tcost(k):
    w, ms = TERMS[k]; q = [pin(m) for m in ms]; xs = [a for a, _ in q]; ys = [b for _, b in q]
    if w < 0: return -w*max(0., SLIP-math.dist(*q))
    return w*(max(xs)-min(xs)+max(ys)-min(ys))
def clamp(i, x, y, ro):
    a, b, c, d = geo[movable[i]][ro][1]; return (round(min(max(x, LIM[0]-a), LIM[2]-c)*4)/4, round(min(max(y, LIM[1]-b), LIM[3]-d)*4)/4)
def inside_board(q): return q[0] >= LIM[0]-.13 and q[1] >= LIM[1]-.13 and q[2] <= LIM[2]+.13 and q[3] <= LIM[3]+.13
for i in range(n_): rot[i] = rng.choice(RS); pos[i] = clamp(i, rng.uniform(0, W), rng.uniform(0, H), rot[i]); R[i] = rect_at(i, *pos[i], rot[i])
cost = [tcost(k) for k in range(len(TERMS))]
N, T0, T1 = int(os.environ.get('ITERS', '900000')), 25.0, .04
for it in range(N):
    u = it/N; T = T0*(T1/T0)**u; lam = 3*40**u; sig = max(.3, 25*(1-u)**2)
    mv = rng.random(); i = rng.randrange(n_); old = [(i, pos[i], rot[i], R[i])]
    if mv < .85:
        ro = rot[i] if rng.random() < .75 else rng.choice(RS)
        p_ = clamp(i, pos[i][0]+rng.gauss(0, sig), pos[i][1]+rng.gauss(0, sig), ro); rc = rect_at(i, *p_, ro)
        if not inside_board(rc): continue
        o0 = overlap(i); pos[i], rot[i], R[i] = p_, ro, rc; o1 = overlap(i); touched = terms_of[movable[i]]
    else:                                      # swap two parts by the centres of their bodies
        j = rng.randrange(n_)
        if j == i: continue
        old.append((j, pos[j], rot[j], R[j])); a, b = R[i], R[j]; dx, dy = (b[0]+b[2]-a[0]-a[2])/2, (b[1]+b[3]-a[1]-a[3])/2
        pi, pj = clamp(i, pos[i][0]+dx, pos[i][1]+dy, rot[i]), clamp(j, pos[j][0]-dx, pos[j][1]-dy, rot[j]); ra, rb = rect_at(i, *pi, rot[i]), rect_at(j, *pj, rot[j])
        if not (inside_board(ra) and inside_board(rb)): continue
        o0 = overlap(i)+overlap(j, i); pos[i], pos[j], R[i], R[j] = pi, pj, ra, rb; o1 = overlap(i)+overlap(j, i); touched = set(terms_of[movable[i]]) | set(terms_of[movable[j]])
    new = {k: tcost(k) for k in touched}; d = sum(new[k]-cost[k] for k in touched)+lam*(o1-o0)
    if d <= 0 or rng.random() < math.exp(-d/T):
        for k, c in new.items(): cost[k] = c
    else:
        for q, p_, r_, rc_ in old: pos[q] = p_; rot[q] = r_; R[q] = rc_
left = sum(overlap(i) for i in range(n_))
size = lambda n: tcost(next(k for k, t in enumerate(TERMS) if t[1] is members[n]))/WEIGHT[n]
print(f'seed {SEED}: cost {sum(cost):.0f}, overlap {left:.2f}, half the box round the C line {size("PIN_C"):.0f} mm, B line {size("PIN_B"):.0f} mm', flush=True)
gap = lambda a, b: math.dist(pin(a), pin(b)); slip = gap(*PROBES)
print(f'seed {SEED}: TP1 to TP2 {slip:.1f} mm, D6 to D1 {gap(pad_on("D6", "V12"), pad_on("D1", "V12")):.1f} mm, supply and ground pins to their capacitors: '+', '.join(f'{r} '+' and '.join(f'{gap(*m):.1f}' for _, m in TERMS if m[0][0] == c and m[1][0] == r) for c, r in (('C4', 'IC1'), ('C5', 'IC2'), ('C6', 'IC3'), ('C7', 'IC4'), ('C8', 'IC5')))+f' mm, R41 and R42 to IC2 {gap(*members["CI"]):.1f} and {gap(*members["BI"]):.1f} mm', flush=True)
if os.environ.get('SCORE'): raise SystemExit(0)
if slip < SLIP-.5: raise SystemExit('TP1 and TP2 are too close together, try another seed')
if left > .5: raise SystemExit('parts overlap, try another seed')    # the boxes include the track margin; DRC checks the courtyards
for r in movable: F[r].SetOrientationDegrees(rot[idx[r]]); F[r].SetPosition(V(*pos[idx[r]]))

# ---- routing. Tracks may narrow to 0.2 mm between fine pads; left to itself Freerouting goes down to 0.15 mm
K.SaveBoard(str(pcbfn), board)
dsn, ses = OUT/'board.dsn', OUT/'board.ses'; ses.unlink(missing_ok=True)
assert K.ExportSpecctraDSN(board, str(dsn))
s = dsn.read_text(encoding='utf-8'); k = s.index('(class '); dsn.write_text(s[:k]+''.join(f'(class_class (classes {a} {b}) (rule (clearance {gap*1000:g})))\n    ' for a, b, gap in ASUNDER)+s[k:], encoding='utf-8')
r = sp.run(['java', '-jar', str(FREEROUTING), '-de', str(dsn), '-do', str(ses), '-mp', os.environ.get('PASSES', '40'), '--gui.enabled=false', '--router.automatic_neckdown=true', '--router.neck_width_um=200', f'--router.optimizer.enabled={"false" if os.environ.get("TRIAL") else "true"}', '--usage_and_diagnostic_data.disable_analytics=true'], capture_output=True, text=True, timeout=1800)
(OUT/'freerouting.log').write_text(r.stdout+r.stderr, encoding='utf-8'); assert ses.exists(), 'Freerouting wrote no session; see route/freerouting.log'
assert K.ImportSpecctraSES(board, str(ses))
for t in board.GetTracks():                    # every via keeps a ring of 0.15 mm or more
    if t.GetClass() == 'PCB_VIA':
        w, d = t.GetWidth(K.F_Cu), t.GetDrillValue()
        if w-d < mm(.3): t.SetDrill(w-mm(.3)) if w >= mm(.6) else t.SetWidth(d+mm(.3))
smd = [(r_, pd.GetNumber(), pd.GetBoundingBox()) for r_, f in F.items() for pd in f.Pads() if pd.GetAttribute() == K.PAD_ATTRIB_SMD and r_[:2] not in ('TP', 'NT')]
drilled = [(r_, n) for t in board.GetTracks() if t.GetClass() == 'PCB_VIA' for r_, n, bb in smd if bb.GetInflated(t.GetDrillValue()//2).Contains(t.GetPosition())]; print('vias in solder pads:', drilled or 'none')     # they would drain the solder

# ---- names, where the parts left room
bodies = [box_of(F[r_], False) for r_ in movable]
busy = [box_of(pd) for f in F.values() for pd in f.Pads()]+[box_of(t) for t in board.GetTracks() if t.GetClass() == 'PCB_VIA']+bodies+[ink_box(*l) for l in LABELS]
busy += [box_of(F[r_], False) for r_ in FIXED if r_ != 'A1']+[(x-3.3, y-3.3, x+3.3, y+3.3) for x, y in HOLES]
grid = sorted(((i*.25, j*.25) for i in range(-60, 61) for j in range(-40, 41)), key=lambda q: math.hypot(*q))
missing = []
def name(t, x, y, size, reach, last=True):
    for dx, dy in grid:
        if math.hypot(dx, dy) > reach: break
        b = ink_box(t, x+dx, y+dy, size)
        if b[0] < .5 or b[2] > W-.5 or b[1] < .5 or b[3] > H-.5 or any(b[0] < o[2]+.12 and b[2] > o[0]-.12 and b[1] < o[3]+.12 and b[3] > o[1]-.12 for o in busy): continue
        LABELS.append((t, x+dx, y+dy, size)); busy.append((b[0]-.5, b[1], b[2]+.5, b[3])); return True    # names side by side must not read as one
    if last: missing.append(t)
def middle(r_): a, b, c, d = box_of(F[r_], False); return (a+c)/2, (b+d)/2
name('ARDUINO NANO', 18.4, 20, 1.0, 9); name('USB THIS END', 18.4, 13, 1.0, 7); busy.append(box_of(F['A1'], False))      # nothing else under the Nano, where nobody could read it
order = sorted(movable, key=lambda r_: (['JP', 'TP', 'IC', 'K', 'F', 'Q', 'D', 'C', 'R'].index(re.match('[A-Z]+', r_)[0]), int(re.sub(r'\D', '', r_))))
for r_ in order:
    (x, y), (a, b, c, d) = middle(r_), box_of(F[r_], False); reach = max(c-a, d-b)/2+(10 if r_ == 'JP1' else 5 if r_[:2] == 'TP' else 3.2)
    t = P[r_]['value'].upper() if r_[:2] == 'TP' else '12V ON: SOLDER LAST' if r_ == 'JP1' else r_
    if r_[0] in 'RC' or not name(t, x, y, 1.0, reach, False): name(t, x, y, .8, reach)
print('no room for the names of', ', '.join(missing) or 'none')
for t, x, y, size_ in LABELS:
    s = K.PCB_TEXT(board); s.SetText(t); s.SetPosition(V(x, y)); s.SetLayer(K.F_SilkS); s.SetTextSize(K.VECTOR2I(mm(size_), mm(size_))); s.SetTextThickness(mm(max(.15, size_*.16))); board.Add(s)

# ---- KiCad reads the net classes' clearances when it opens a board, and the pours need them
K.SaveBoard(str(pcbfn), board); board = K.LoadBoard(str(pcbfn))
F = {f.GetReference(): f for f in board.GetFootprints() if f.GetReference() in P}; nets = {'GND': board.FindNet(NETNAME['GND'])}

# ---- vias that tie the two ground pours together, 8 mm or more apart
def segd(px, py, ax, ay, bx, by):
    dx, dy = bx-ax, by-ay; L = dx*dx+dy*dy; u = 0 if L == 0 else max(0., min(1., ((px-ax)*dx+(py-ay)*dy)/L)); return math.hypot(px-ax-u*dx, py-ay-u*dy)
segs, gvias, lines = [], [], []
for t in board.GetTracks():
    if t.GetClass() == 'PCB_VIA':
        x, y = back(t.GetPosition()); segs.append((x, y, x, y, K.ToMM(t.GetWidth(K.F_Cu))/2))
        if t.GetNetname() == 'GND': gvias.append((x, y))
    else: segs.append((*back(t.GetStart()), *back(t.GetEnd()), K.ToMM(t.GetWidth())/2))
    if t.GetNetname() in {NETNAME[n] for n in ('PIN_C', 'PIN_B', 'CL', 'BL', 'CI', 'BI')}: lines.append(segs[-1])
pad_boxes = [(*box_of(pd), 1.0) for f in F.values() for pd in f.Pads()]
other_boxes = [(*b, .4) for b in bodies]+[(*ink_box(*l), .4) for l in LABELS]+[(x-3.3, y-3.3, x+3.3, y+3.3, .5) for x, y in HOLES]
def clear(x, y, less=0):
    return not any(x0-m+less < x < x1+m-less and y0-m+less < y < y1+m-less for x0, y0, x1, y1, m in pad_boxes) and not any(x0-m < x < x1+m and y0-m < y < y1+m for x0, y0, x1, y1, m in other_boxes)
cand = [(x, y) for x in range(2, int(W)-1) for y in range(2, int(H)-1) if clear(x, y) and all(segd(x, y, *s[:4]) > s[4]+1.2 for s in segs) and all(segd(x, y, *s[:4]) > s[4]+FAR+.4 for s in lines)]
stitch = []
while cand and len(stitch) < 40:
    best = max(cand, key=lambda c: min((math.dist(c, p) for p in stitch+gvias), default=0))
    if stitch+gvias and min(math.dist(best, p) for p in stitch+gvias) < 8: break
    stitch.append(best)
# no pour within FAR of the lines to the part (including CI/BI behind R41/R42). Ground is routed as tracks too, so nothing hangs on the copper that this takes away
SENSE = {NETNAME[n] for n in ('PIN_C', 'PIN_B', 'CL', 'BL')}
INPUTS = {NETNAME[n] for n in ('CI', 'BI')}
def bare(item, layer):
    q = K.SHAPE_POLY_SET(); item.TransformShapeToPolygon(q, layer, mm(FAR), mm(.02), K.ERROR_OUTSIDE); return q
sense = {l: [t for t in [*board.GetTracks(), *(pd for f in F.values() for pd in f.Pads())] if t.GetNetname() in SENSE and t.IsOnLayer(l)] for l in (K.F_Cu, K.B_Cu)}
inputs = {l: [t for t in [*board.GetTracks(), *(pd for f in F.values() for pd in f.Pads())] if t.GetNetname() in INPUTS and t.IsOnLayer(l)] for l in (K.F_Cu, K.B_Cu)}
for layer in (K.F_Cu, K.B_Cu):
    q = K.SHAPE_POLY_SET()
    for t in sense[layer]+inputs[layer]: q.BooleanAdd(bare(t, layer))
    for i in range(q.OutlineCount()):
        z = K.ZONE(board); z.SetIsRuleArea(True); z.SetZoneName('no pour: leakage'); z.SetDoNotAllowCopperPour(True); z.SetDoNotAllowTracks(False); z.SetDoNotAllowVias(False); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        z.SetLayer(layer); o = z.Outline(); o.AddOutline(q.Outline(i)); board.Add(z)
def via(x, y, w, d): v = K.PCB_VIA(board); v.SetViaType(K.VIATYPE_THROUGH); v.SetPosition(V(x, y)); v.SetWidth(mm(w)); v.SetDrill(mm(d)); v.SetNet(nets['GND']); board.Add(v)
for x, y in stitch: via(x, y, .8, .4)

# ---- ground pours; a piece that tracks cut off gets a via of its own to the other side
for layer in (K.F_Cu, K.B_Cu):
    z = K.ZONE(board); z.SetAssignedPriority(1); z.SetLayer(layer); z.SetNet(nets['GND']); o = z.Outline(); o.NewOutline()
    for x, y in ((.5, .5), (W-.5, .5), (W-.5, H-.5), (.5, H-.5)): o.Append(mm(OX+x), mm(OY+y))
    z.SetLocalClearance(mm(.3)); z.SetMinThickness(mm(.25)); z.SetPadConnection(K.ZONE_CONNECTION_THERMAL); z.SetThermalReliefGap(mm(.3)); z.SetThermalReliefSpokeWidth(mm(.45)); board.Add(z)
pours = [z for z in board.Zones() if not z.GetIsRuleArea()]
def fill(islands):
    for z in pours: z.SetIslandRemovalMode(K.ISLAND_REMOVAL_MODE_NEVER if islands else K.ISLAND_REMOVAL_MODE_ALWAYS)
    K.ZONE_FILLER(board).Fill(board.Zones()); r = {}
    for z in pours: ps = z.GetFilledPolysList(z.GetLayer()); r[z.GetLayer()] = [K.SHAPE_POLY_SET(ps.UnitSet(i)) for i in range(ps.OutlineCount())]
    return r
area = lambda q: q.Area()/1e12
RIM = [(.45*math.cos(i*math.pi/8), .45*math.sin(i*math.pi/8)) for i in range(16)]
def inside(q, x, y): return all(q.Contains(V(x+a, y+b)) for a, b in RIM)
fed = 0
for _ in range(3):
    key = lambda q: (round(area(q), 3), q.BBox().GetCenter().x, q.BBox().GetCenter().y)
    kept, every, new = fill(False), fill(True), []
    for layer, other in ((K.B_Cu, K.F_Cu), (K.F_Cu, K.B_Cu)):
        keys = {key(q) for q in kept[layer]}
        for q in every[layer]:
            if key(q) in keys or area(q) < 3: continue
            c = q.BBox(); (x0, y0), (x1, y1), (cx, cy) = back(c.GetOrigin()), back(c.GetEnd()), back(c.GetCenter())
            pts = [(x0+i*.5, y0+j*.5) for i in range(int((x1-x0)*2)+1) for j in range(int((y1-y0)*2)+1)]
            pts = [t for t in pts if clear(*t, .35) and inside(q, *t) and any(inside(k, *t) for k in kept[other])]
            if pts: new.append(min(pts, key=lambda t: math.dist(t, (cx, cy))))
    for x, y in new: via(x, y, .6, .3)
    fed += len(new)
    if not new: break
pour = {l: sum(map(area, ps))/(W*H)*100 for l, ps in fill(False).items()}
print(f'ground: {len(gvias)} routed vias, {len(stitch)} between the pours, {fed} for cut-off pieces; it covers {pour[K.F_Cu]:.0f} % of the top, {pour[K.B_Cu]:.0f} % of the bottom')
K.SaveBoard(str(pcbfn), board)

# ---- checks
if 'board' not in json.loads(pcbfn.with_suffix('.kicad_pro').read_text(encoding='utf-8')): raise SystemExit('the board rules were not saved: close KiCad, or remove a left-over ~*.lck, and run again')
cli('pcb', 'drc', '--schematic-parity', '--severity-all', '--format', 'json', '--units', 'mm', '-o', str(OUT/'drc.json'), str(pcbfn))
drc = json.loads((OUT/'drc.json').read_text(encoding='utf-8')); found = {}
for key in ('violations', 'unconnected_items', 'schematic_parity'):
    for v in drc.get(key, []): found.setdefault((key, v['severity'], v['type']), []).append(v)
for (key, sev, typ), vs in sorted(found.items()): print(f'DRC {key:18} {sev:8} {typ:28} {len(vs)}')
errors = sum(len(vs) for (key, sev, _), vs in found.items() if sev == 'error')
length = {l: sum(K.ToMM(t.GetLength()) for t in board.GetTracks() if t.GetClass() == 'PCB_TRACK' and t.GetLayer() == l) for l in (K.F_Cu, K.B_Cu)}
print(f'tracks {length[K.F_Cu]:.0f} mm on top, {length[K.B_Cu]:.0f} mm on the bottom, vias {sum(t.GetClass() == "PCB_VIA" for t in board.GetTracks())}, DRC errors {errors}')
# KiCad knows no rule for two classes, so the distance that the router was given, and that of the pours, are measured here
live = {NETNAME[n] for c in ('Power', 'Coils') for n in CLASSES[c][2]}; coils = {NETNAME[n] for n in CLASSES['Coils'][2]}; near = {'12 V': 99., 'coils to IC2 inputs': 99., 'the ground pour': 99.}
def apart(shape, other):          # millimetres; far apart is far enough
    return next((d/20 for d in range(80) if shape.Collide(other, mm(d/20))), 4.)
for layer, items in sense.items():
    powered = [t.GetEffectiveShape(layer) for t in [*board.GetTracks(), *(pd for f in F.values() for pd in f.Pads())] if t.GetNetname() in live and t.IsOnLayer(layer)]
    coil_shapes = [t.GetEffectiveShape(layer) for t in [*board.GetTracks(), *(pd for f in F.values() for pd in f.Pads())] if t.GetNetname() in coils and t.IsOnLayer(layer)]
    for t in items:
        own = t.GetEffectiveShape(layer)
        near['12 V'] = min([near['12 V'], *(apart(p, own) for p in powered)]); near['the ground pour'] = min([near['the ground pour'], *(apart(z.GetFilledPolysList(layer), own) for z in pours if z.GetLayer() == layer)])
    for t in inputs[layer]:
        own = t.GetEffectiveShape(layer)
        near['coils to IC2 inputs'] = min([near['coils to IC2 inputs'], *(apart(p, own) for p in coil_shapes)]); near['the ground pour'] = min([near['the ground pour'], *(apart(z.GetFilledPolysList(layer), own) for z in pours if z.GetLayer() == layer)])
print('nearest to the lines of C and B: '+', '.join(f'{k} {v:.2f} mm' for k, v in near.items()))
close = min(near.values()) < FAR-.1
def copper(names, layer): return [t.GetEffectiveShape(layer) for t in [*board.GetTracks(), *(pd for f in F.values() for pd in f.Pads())] if t.GetNetname() in {NETNAME[n] for n in names} and t.IsOnLayer(layer)]
aside = min(apart(a, b) for layer in (K.F_Cu, K.B_Cu) for a in copper(CLASSES['Bus'][2], layer) for b in copper(CLASSES['Taps'][2]+CLASSES['Emitter'][2], layer)); print(f'nearest the bus comes to what the converters read: {aside:.2f} mm')
# expected: hand-soldered SMD pads (relays and F1) have no paste, and two connectors reach the edge of the board
hand_fps = {f'Footprint {r_}' for r_, p in P.items() if p.get('hand')}
odd = [(typ, [i['description'] for i in v['items']]) for (_, sev, typ), vs in found.items() if sev != 'error' for v in vs if typ != 'silk_edge_clearance' and not (typ == 'lib_footprint_mismatch' and v['items'][0]['description'] in hand_fps)]
for o in odd: print('unexpected warning:', *o)
if os.environ.get('TRIAL'): raise SystemExit(0)
if errors or odd or drilled or close or aside < ASIDE-.1: raise SystemExit('no order files: see the errors, warnings, vias in pads and distances above')

# ---- order files and pictures
jlc, gb = WORK/'jlc', WORK/'jlc'/'gerbers'; shutil.rmtree(jlc, ignore_errors=True); gb.mkdir(parents=True)
cli('pcb', 'export', 'gerbers', '--layers', 'F.Cu,B.Cu,F.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts', '--subtract-soldermask', '-o', str(gb)+os.sep, str(pcbfn))
cli('pcb', 'export', 'drill', '--format', 'excellon', '--excellon-units', 'mm', '--drill-origin', 'absolute', '-o', str(gb)+os.sep, str(pcbfn))
for g in sorted(gb.glob('*_Cu.g?l')):
    q = [(int(a)/1e6-OX, -int(b)/1e6-OY) for a, b in re.findall(r'X(-?\d+)Y(-?\d+)D0[123]', g.read_text())]; xs, ys = zip(*q)
    margin = min(min(xs), W-max(xs), min(ys), H-max(ys)); print(f'{g.name}: copper stays {margin:.2f} mm from the edge'); assert margin >= .3
with zipfile.ZipFile(jlc/f'{STEM}-gerbers.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for f_ in sorted(gb.iterdir()): z.write(f_, f_.name)
shutil.rmtree(gb)
natural = lambda r_: (re.sub(r'\d', '', r_), int(re.sub(r'\D', '', r_)))
# KiCad's zero against that of the footprints EasyEDA draws for these LCSC part numbers (pads compared on 2026-12-26). Keyed by LCSC part,
# not package: IC5's MSOP-10 (C108207) needs no turn, ADS1115's VSSOP-10 (C37593) does. Verify C19077565 (D6) and all diodes in JLCPCB's placement preview.
TURN = {'C8545': 180, 'C67713': 270, 'C37593': 270, 'C108207': 0, 'C8598': 0, 'C81598': 0, 'C19077565': 0}
for r_ in FITTED:
    if P[r_]['kind'] not in ('R', 'C', 'FUSE'): assert P[r_]['lcsc'] in TURN, (r_, P[r_]['lcsc'])
pack = lambda r_: P[r_]['fp'].split(':')[1]
comment = lambda r_: f"{P[r_]['value']} {P[r_]['note']}" if P[r_].get('note') and P[r_]['kind'] in ('R', 'C') else P[r_]['value']
groups = {}
for r_ in FITTED: groups.setdefault((comment(r_), pack(r_), P[r_]['lcsc']), []).append(r_)
with open(jlc/f'{STEM}-BOM.csv', 'w', newline='', encoding='utf-8') as fh:
    w = csv.writer(fh); w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #'])
    for (val, fpn, lc), refs in sorted(groups.items(), key=lambda kv: natural(min(kv[1], key=natural))): w.writerow([val, ','.join(sorted(refs, key=natural)), fpn, lc])
with open(jlc/f'{STEM}-CPL.csv', 'w', newline='', encoding='utf-8') as fh:
    w = csv.writer(fh); w.writerow(['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
    for r_ in sorted(FITTED, key=natural):
        f = F[r_]; x, y = K.ToMM(f.GetPosition().x), K.ToMM(f.GetPosition().y); assert f.GetLayer() == K.F_Cu, r_
        w.writerow([r_, f'{x:.4f}mm', f'{-y:.4f}mm', 'Top', f'{(f.GetOrientationDegrees()+TURN.get(P[r_]["lcsc"], 0))%360:g}'])
for side in ('top', 'bottom'):
    r_ = cli('pcb', 'render', '--side', side, '--width', '2000', '--height', '1600', '--background', 'opaque', '--quality', 'basic', '-o', str(WORK/f'board-{side}.png'), str(pcbfn))
    if r_.returncode: print('render', side, 'failed:', r_.stderr.strip()[-300:])
print(f'JLCPCB: {len(FITTED)} placements, {len(groups)} part types, all on the top side')
raise SystemExit(1 if errors else 0)
