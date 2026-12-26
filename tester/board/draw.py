"""The tester's circuit: every part with its connections, footprint and JLCPCB part number, and the drawing of it.

    python draw.py        writes the KiCad schematic and Easily-readable.pdf/png here; needs pymupdf, KiCad 9 and the schematic tool of PCBstuff

board.py takes its parts from parts(). References are those of tester.py's messages and README.md.
"""
import os, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = Path(os.environ.get('PCBSTUFF', HERE.parents[2]/'PCBstuff'))/'tools'/'schematic'
STEM, TITLE, REV = 'pedal-box-tester', 'Pedal Box Tester', 'R2'

R0603, C0603, C1206 = 'Resistor_SMD:R_0603_1608Metric', 'Capacitor_SMD:C_0603_1608Metric', 'Capacitor_SMD:C_1206_3216Metric'
SOD123, SMB, SOT23, SOIC14 = 'Diode_SMD:D_SOD-123', 'Diode_SMD:D_SMB', 'Package_TO_SOT_SMD:SOT-23', 'Package_SO:SOIC-14_3.9x8.7mm_P1.27mm'
STOCK = {'100k': 'C25803', '10k': 'C25804', '15k': 'C22809', '1M': 'C22935', '33k': 'C4216', '47': 'C23182', '2.2k': 'C4190',
         '100n': 'C14663', '100p': 'C14858', '10n': 'C57112', '22u': 'C12891'}
EXACT = {'10k': 'C95204', '15k': 'C326733'}
SPARE = {'C23182': 'C114623'}          # C23182 is Basic and in stock at JLCPCB (826k on 2026-12-26); C114623 is an Extended fallback if it runs out
# rails are joined by name; the rest of a net's name is what the drawing says beside its port
SIGNALS = ('+5V', '+12V', 'V12', 'SDA', 'SCL', 'SYNC', 'K1_ON', 'K2_ON', 'K3_ON', 'K4_ON', 'D7', 'D8', 'RDY_B', 'RDY_C', 'DAC_A', 'DAC_B', 'DAC_C', 'DAC_D',
           'PIN_C', 'PIN_B', 'PIN_E', 'E_SENSE', 'S_CD', 'S_CF', 'S_BD', 'S_BF', 'S_EC', 'S_EB', 'S_T', 'S_V', 'A6', 'A7')
NANO = {5: 'K1_ON', 6: 'K2_ON', 7: 'K3_ON', 8: 'K4_ON', 9: 'SYNC', 10: 'D7', 11: 'D8', 12: 'RDY_B', 13: 'RDY_C', 19: 'S_V', 20: 'DAC_D', 23: 'SDA', 24: 'SCL', 25: 'A6', 26: 'A7', 27: '+5V', 4: 'GND', 29: 'GND'}
TEST_POINTS = {'TP1': ('V12', '12V'), 'TP2': ('+5V', '5V'), 'TP3': ('GND', 'GND'), 'TP4': ('DAC_A', 'DAC A'), 'TP5': ('DAC_B', 'DAC B'), 'TP6': ('DAC_C', 'DAC C'),
               'TP7': ('CD', 'C drive'), 'TP8': ('CF', 'C sense'), 'TP9': ('BD', 'B drive'), 'TP10': ('BF', 'B sense'), 'TP11': ('EO', 'E drive'), 'TP12': ('SDA', 'SDA'), 'TP13': ('SCL', 'SCL')}

def parts():
    p = {}
    def two(ref, kind, value, a, b, fp, lcsc='', **more): p[ref] = dict(kind=kind, value=value, pins={'1': a, '2': b}, fp=fp, lcsc=lcsc, **more)
    def r(n, value, a, b, exact=False): two(f'R{n}', 'R', value, a, b, R0603, (EXACT if exact else STOCK)[value], note='0.1 %' if exact else '')
    def c(n, value, a, b='GND'): two(f'C{n}', 'C', value, a, b, C1206 if value == '22u' else C0603, STOCK[value], note='25 V' if value == '22u' else 'C0G' if value == '100p' else '')
    def chip(ref, kind, fp, lcsc, pins, n): p[ref] = dict(kind=kind, value=kind, pins={str(i): pins.get(i, 'NC') for i in range(1, n+1)}, fp=fp, lcsc=lcsc)

    # 12 V in: fuse, diode against a reversed plug, then a jumper that keeps the op-amps off until the voltage is checked
    p['J1'] = dict(kind='JACK_12V', value='12 V in', note='centre +', pins={'1': 'IN', '2': 'GND'}, fp='Connector_BarrelJack:BarrelJack_Horizontal', desc='2.1 mm DC socket')
    two('F1', 'FUSE', '0.2 A', 'IN', 'FUSED', 'Fuse:Fuse_1206_3216Metric', 'C69680', note='resets itself', hand=True)     # hand-soldered with K1-K4 to avoid an Extended feeder fee
    two('D1', 'D', 'B5819W', 'V12', 'FUSED', SOD123, 'C8598')
    two('JP1', 'JUMPER', 'POWER', 'V12', '+12V', 'Jumper:SolderJumper-2_P1.3mm_Open_Pad1.0x1.5mm', note='solder last')
    two('D6', 'ZENER', 'SMBJ12A', 'V12', 'GND', SMB, 'C19077565', note='13.3-14.7 V')      # JLCPCB Preferred ($0 fee); holds a supply that is too high under the op-amps' 16 V until F1 lets go
    r(43, '100k', 'V12', 'S_V'); r(44, '33k', 'S_V', 'GND'); c(19, '100n', 'S_V')          # tells the Nano the voltage before JP1 is closed. It reads DAC_D too, which IC3 knows exactly, because its own 5 V is no reference
    c(1, '22u', 'V12'); c(2, '22u', '+12V'); c(3, '22u', '+5V')
    for n, rail in ((4, '+12V'), (5, '+12V'), (6, '+5V'), (7, '+5V'), (8, '+5V')): c(n, '100n', rail)

    # op-amps: IC1 drives, IC2 follows; three of the eight are spare
    chip('IC1', 'LMC6484', SOIC14, 'C67713', {1: 'CD', 2: 'CM', 3: 'CP', 4: '+12V', 5: 'BP', 6: 'BM', 7: 'BD', 8: 'EO', 9: 'EM', 10: 'EP', 11: 'GND', 12: 'GND', 13: 'X1', 14: 'X1'}, 14)
    chip('IC2', 'LMC6484', SOIC14, 'C67713', {1: 'CF', 2: 'CF', 3: 'CI', 4: '+12V', 5: 'BI', 6: 'BF', 7: 'BF', 8: 'X2', 9: 'X2', 10: 'GND', 11: 'GND', 12: 'GND', 13: 'X3', 14: 'X3'}, 14)
    chip('IC3', 'ADS1115', 'Package_SO:VSSOP-10_3x3mm_P0.5mm', 'C37593', {1: 'GND', 2: 'RDY_B', 3: 'GND', 4: 'S_BD', 5: 'S_BF', 6: 'DAC_D', 7: 'S_EB', 8: '+5V', 9: 'SDA', 10: 'SCL'}, 10)
    chip('IC4', 'ADS1115', 'Package_SO:VSSOP-10_3x3mm_P0.5mm', 'C37593', {1: '+5V', 2: 'RDY_C', 3: 'GND', 4: 'S_CD', 5: 'S_CF', 6: 'S_T', 7: 'S_EC', 8: '+5V', 9: 'SDA', 10: 'SCL'}, 10)
    chip('IC5', 'MCP4728', 'Package_SO:MSOP-10_3x3mm_P0.5mm', 'C108207', {1: '+5V', 2: 'SCL', 3: 'SDA', 4: 'SYNC', 6: 'DAC_A', 7: 'DAC_B', 8: 'DAC_C', 9: 'DAC_D', 10: 'GND'}, 10)
    chip('A1', 'NANO', 'Module:Arduino_Nano', '', NANO, 30); p['A1']['value'] = 'Arduino Nano'
    for ref, address in (('IC3', '0x48'), ('IC4', '0x49'), ('IC5', '0x60')): p[ref]['note'] = 'address '+address

    # No relay can bypass R7 and R40 or R14, even with both coils driven or a welded contact. R7 and R40 share the heat: JLCPCB has no 1.5k in its basic range that takes 250 mW.
    for n, dac, s, k in ((1, 'DAC_A', 'C', 1), (8, 'DAC_B', 'B', 3)):
        r(n, '100k', dac, 'GND'); r(n+1, '10k', dac, s+'P'); r(n+2, '10k', s+'M', 'GND'); r(n+3, '15k', s+'M', s+'D')
        r(n+4, '1M', s+'D', s+'L')
        r(n+5, '10k' if s == 'C' else '100k', s+'D', s+'MID')          # on the driver's side of the relay: an open relay leaves nothing of it on the sensitive line
        if s == 'C':
            for ref in ('R7', 'R40'): two(ref, 'R', '3k', 'CL', 'PIN_C', 'Resistor_SMD:R_0805_2012Metric', 'C17661', note='125 mW')
        else: r(14, '33k', 'BL', 'PIN_B')
        r(41 if s == 'C' else 42, '10k', 'PIN_'+s, s+'I')                  # what comes in through the socket reaches the follower with a milliampere at most
        for j, at in ((k, s+'MID'), (k+1, s+'D')):
            p[f'K{j}'] = dict(kind='RELAY', value='G6K-2F-Y', note='12 V', pins={'1': 'V12', '8': f'L{j}', '3': at, '6': at, '4': s+'L', '5': s+'L', '2': 'NC', '7': 'NC'},
                              fp='Relay_SMD:Relay_DPDT_Omron_G6K-2F-Y', lcsc='C397192', hand=True)      # Economic assembly's oven is too hot for it
            p[f'Q{j}'] = dict(kind='Q_NMOS_GSD', value='2N7002', pins={'1': f'K{j}_ON', '2': 'GND', '3': f'L{j}'}, fp=SOT23, lcsc='C8545')
            two(f'D{j+1}', 'D', '1N4148W', 'V12', f'L{j}', SOD123, 'C81598'); r(32+j, '100k', f'K{j}_ON', 'GND')
    # emitter: the feedback comes from the pin itself, so the 47 ohm is inside the loop. NT1 is only copper, beside J2's E hole: what reads E gets a track of its own
    # from there, and the current through R19 leaves no voltage on it
    p['NT1'] = dict(kind='TIE', value='Tie', pins={'1': 'PIN_E', '2': 'E_SENSE'}, fp='NetTie:NetTie-2_SMD_Pad0.5mm')
    r(15, '100k', 'DAC_C', 'GND'); r(16, '10k', 'DAC_C', 'EP'); r(17, '10k', 'EM', 'GND'); r(18, '15k', 'EM', 'E_SENSE'); r(19, '47', 'EO', 'PIN_E'); c(9, '100p', 'EM', 'EO')
    for i, (top, tap) in enumerate((('CD', 'S_CD'), ('CF', 'S_CF'), ('BD', 'S_BD'), ('BF', 'S_BF'), ('E_SENSE', 'S_EC'))):
        r(20+2*i, '15k', top, tap, True); r(21+2*i, '10k', tap, 'GND', True); c(12+i, '10n', tap)
    r(38, '15k', 'E_SENSE', 'S_EB', True); r(39, '10k', 'S_EB', 'GND', True); c(18, '10n', 'S_EB')
    r(30, '10k', 'DAC_D', 'S_T', True); c(17, '10n', 'S_T'); r(31, '2.2k', '+5V', 'SDA'); r(32, '2.2k', '+5V', 'SCL'); r(37, '10k', 'PIN_E', 'CAL', True)
    c(10, '100p', 'PIN_B', 'PIN_E'); c(11, '100p', 'PIN_C', 'PIN_E')
    def socket(ref, value, nets, note=''): p[ref] = dict(kind=f'SOCKET{len(nets)}', value=value, note=note, pins={str(i+1): n for i, n in enumerate(nets)}, fp=f'Connector_PinSocket_2.54mm:PinSocket_1x{len(nets):02d}_P2.54mm_Vertical')
    # Three neighbouring holes take a part's legs in any of their six orders, if the part may be turned round. CAL is no part of the row.
    socket('J2', 'Part', ('PIN_C', 'PIN_B', 'PIN_E', 'PIN_C', 'PIN_B'), 'C B E C B'); socket('J5', 'CAL', ('CAL',))
    socket('J6', 'NTC 10k', ('S_T', 'GND'), 'B 3950'); p['J6']['fp'] = 'Connector_JST:JST_XH_B2B-XH-A_1x02_P2.50mm_Vertical'
    for n, net in enumerate(('D7', 'D8', 'A6', 'A7'), 45): r(n, '2.2k', net, 'J_'+net)      # a wrong wire on an add-on does not break the Nano
    # Separate keyed cables. Unplug J3 to disconnect all three sensitive lines.
    for ref, label, nets in (('J3', 'Signals', ('PIN_C', 'GND', 'PIN_B', 'GND', 'PIN_E', 'GND')),
                             ('J4', 'Power + I/O', ('V12', 'GND', '+5V', 'GND', 'SDA', 'SCL', 'J_D7', 'J_D8', 'J_A6', 'J_A7'))):
        socket(ref, label, nets, 'Keyed IDC')
        p[ref]['fp'] = f'Connector_IDC:IDC-Header_2x{len(nets)//2:02}_P2.54mm_Vertical'
    for ref, (net, name) in TEST_POINTS.items(): p[ref] = dict(kind='TEST', value=name, pins={'1': net}, fp='TestPoint:TestPoint_Pad_D1.5mm')
    p['TP3']['fp'] = 'TestPoint:TestPoint_Loop_D2.50mm_Drill1.0mm'            # a loop of wire for a scope's clip
    return p

def symbols_here(S):
    """Symbols the schematic tool lacks. Boxes with pin names inside get a small bbox, because the tool lets no text sit on a bbox."""
    pin, W, G = S._pin, S.W_BODY, S.G
    out, small = {}, (-1, -1, 1, 1)
    def box(kind, w, h, left=(), right=(), top=(), bottom=()):
        names[kind] = []; pins = []
        for side, rows in ((-1, left), (1, right)):
            for num, name, y in rows:
                pins.append(pin(str(num), name, (side*(w+2)*G, y*G), (-side, 0), 2*G)); names[kind].append((name, side*(w-.4), y, 'l' if side < 0 else 'r'))
        for side, cols in ((-1, top), (1, bottom)):
            for num, name, x in cols:
                pins.append(pin(str(num), name, (x*G, side*(h+1)*G), (0, -side), G)); names[kind].append((name, x, side*(h-.7), 'c'))
        out[kind] = dict(ref='U', show_pin_numbers=True, units=1, body=[('rect', (-w*G, -h*G), (w*G, h*G), W, None)], pins=pins, bbox=small)
    names = {}
    box('ADS1115', 4, 5, [(4, 'A0', -3), (5, 'A1', -1), (6, 'A2', 1), (7, 'A3', 3)], [(9, 'SDA', -3), (10, 'SCL', -1), (1, 'ADDR', 1), (2, 'ALERT', 3)], [(8, 'VDD', 0)], [(3, 'GND', 0)])
    box('MCP4728', 4, 5, [(2, 'SCL', -3), (3, 'SDA', -1), (4, 'LDAC', 1), (5, 'RDY', 3)], [(6, 'A', -3), (7, 'B', -1), (8, 'C', 1), (9, 'D', 3)], [(1, 'VDD', 0)], [(10, 'VSS', 0)])
    box('NANO', 5, 12, [(5, 'D2', -10), (6, 'D3', -8), (7, 'D4', -6), (8, 'D5', -4), (9, 'D6', -2), (10, 'D7', 0), (11, 'D8', 2), (12, 'D9', 4), (13, 'D10', 6), *((n, s, 7+i) for i, (n, s) in enumerate(((1, 'D1/TX'), (2, 'D0/RX'), (14, 'D11'), (15, 'D12'), (16, 'D13'))))],
        [(23, 'A4', -10), (24, 'A5', -8), (27, '5V', -6), (4, 'GND', -4), (29, 'GND', -2), *((n, s, 1+i) for i, (n, s) in enumerate(((19, 'A0'), (21, 'A2'), (20, 'A1'), (22, 'A3'), (25, 'A6'), (17, '3V3'), (26, 'A7'), (18, 'AREF'), (3, 'RESET'), (28, 'RESET'), (30, 'VIN'))))])
    for n in (1, 2, 5, 6, 10):
        out[f'SOCKET{n}'] = dict(ref='J', show_pin_numbers=True, units=1, bbox=(-1.27, -2.2, 1.6, (2*n-2)*G+2.2),
            body=[('rect', (-1.27, -2.54), (1.6, (2*n-2)*G+2.54), W, None)]+[('circle', (.17, 2*i*G), .55, W, None) for i in range(n)], pins=[pin(str(i+1), '~', (-2*G, 2*i*G), (1, 0), 2*G-1.27) for i in range(n)])
    coil = [('rect', (-1.4, -2.0), (1.4, 2.0), W, None), ('poly', [(-1.4, 1.0), (1.4, -1.0)], W, None), ('poly', [(-1.0, -2.9), (-.4, -2.9)], W, None), ('poly', [(-.7, -3.2), (-.7, -2.6)], W, None)]
    u2, u3 = S._pole('3', '2', '4', False, '2'), S._pole('6', '7', '5', False, '7')
    out['RELAY'] = dict(ref='K', show_pin_numbers=True, units=3, unit_body={1: coil, 2: u2[0], 3: u3[0]}, unit_pins={1: [pin('1', '+', (0, -5.08), (0, 1), 3.08), pin('8', '-', (0, 5.08), (0, -1), 3.08)], 2: u2[1], 3: u3[1]}, bbox=(-1.4, -2.7, 1.4, 2.7))
    ends = [pin('1', '~', (0, -3.81), (0, 1), 1.27), pin('2', '~', (0, 3.81), (0, -1), 1.27)]
    out['FUSE'] = dict(ref='F', show_pin_numbers=False, units=1, body=[('rect', (-.9, -2.54), (.9, 2.54), W, None), ('poly', [(0, -2.54), (0, 2.54)], W, None)], pins=ends, bbox=(-1, -2.6, 1, 2.6))
    out['JUMPER'] = dict(ref='JP', show_pin_numbers=False, units=1, body=[('circle', (0, -1.6), .94, W, None), ('circle', (0, 1.6), .94, W, None)], pins=ends, bbox=(-1, -2.6, 1, 2.6))
    out['TIE'] = dict(ref='NT', show_pin_numbers=False, units=1, body=[('poly', [(0, -2.54), (0, 2.54)], W, None), ('circle', (0, -1.6), .5, W, None), ('circle', (0, 1.6), .5, W, None)], pins=ends, bbox=(-1, -2.6, 1, 2.6))
    out['TEST'] = dict(ref='TP', show_pin_numbers=False, units=1, body=[('circle', (0, -2.0), .73, W, None)], pins=[pin('1', '~', (0, 0), (0, -1), 1.27)], bbox=(-.8, -2.8, .8, -1.2))
    out['LMC6484'] = S.SYMBOLS['OPAMP4']
    plus = lambda x, y: [('poly', [(x-.5, y), (x+.5, y)], W, None), ('poly', [(x, y-.5), (x, y+.5)], W, None)]
    out['JACK_12V'] = dict(S.SYMBOLS['JACK_DC'], body=S.SYMBOLS['JACK_DC']['body'][:2]+plus(1.4, 2.9)+[('poly', [(3.1, .4), (4.1, .4)], W, None)])   # a pedal's jack has its plus outside, this one in the centre
    S.SYMBOLS.update(out)
    return names

def build():
    sys.path.insert(0, str(TOOLS))
    import symbols, wired
    names = symbols_here(symbols)
    L = wired.Layout(parts(), rails=SIGNALS)
    flagged = {'GND'}
    def port(net, p):
        L.port(net, p)
        if net not in flagged: flagged.add(net); L.flag(p, 180)
    def at(net, a, b): L.w(a, b); (L.gnd if net == 'GND' else lambda q: port(net, q))(b)
    def box(ref, x, y, lab):
        L.place(ref, x, y, lab=lab)
        for name, dx, dy, al in names[L.components[ref]['kind']]: L.text(name, x+dx, y+dy, .55, 'key', al)
        for num, net in L.components[ref]['pins'].items():
            (px, py), dx = L.pin(ref, num), None
            if net == 'NC': L.open((px, py)); continue
            if px == x: L.gnd((px, py)) if net == 'GND' else port(net, (px, py)); continue
            s = -1 if px < x else 1
            at(net, (px, py), (px+s*(1 if net == 'GND' else 2.5), py))
    def tap(x, y, rt, rb, cap, net, side):
        """Divider from (x, y) down, with its capacitor and port on one side."""
        far = 'l' if side < 0 else 'r'
        L.v(rt, x, y, lab=far); L.v(rb, x, y+3, lab=far if side < 0 else 'l'); L.gnd((x, y+6)); L.w((x, y+3), (x+side*6, y+3)); L.v(cap, x+side*6, y+3, lab=far); L.gnd((x+side*6, y+6))
        at(net, (x+side*6, y+3), (x+side*10, y+3))
    def dac_in(x, y, dac, rd, rs):
        port(dac, (x, y+1)); L.w((x, y+1), (x+2, y+1), (x+4, y+1)); L.v(rd, x+2, y+1, lab='l'); L.gnd((x+2, y+4)); L.h(rs, x+4, y+1, lab='b'); L.w((x+7, y+1), (x+10, y+1))

    # ---- power
    L.text('12 V supply', 0, -1, 1.1, 'head')
    L.place('J1', 2, 5, lab='l'); L.gnd((4, 8)); L.flag((4, 6), 90); L.w((4, 4.5), (4, 6), (4, 8)); L.w((2, 7), (2, 11), (6, 11), (6, 4), (7, 4)); L.h('F1', 7, 4)
    L.w((10, 4), (12, 4)); L.place('D1', 13.5, 4, lab='t'); L.w((15, 4), (17, 4), (23, 4), (25, 4), (27, 4)); port('V12', (25, 4)); L.w((17, 4), (17, 4.5)); L.place('D6', 17, 6, 90, lab='r'); L.w((17, 7.5), (17, 8)); L.gnd((17, 8)); L.v('C1', 23, 4); L.gnd((23, 7))
    L.h('JP1', 27, 4, lab='b'); L.w((30, 4), (32, 4), (34, 4)); port('+12V', (32, 4)); L.v('C2', 34, 4); L.gnd((34, 7))
    for i, (ic, cap) in enumerate((('IC1', 'C4'), ('IC2', 'C5'))):
        x = 43+i*14; port('+12V', (x, 1)); L.w((x, 1), (x, 2), (x+5, 2), (x+5, 3)); L.place(ic, x, 5, unit=5, lab='l'); L.gnd((x, 8)); L.v(cap, x+5, 3); L.gnd((x+5, 6))
    for i, (ic, u) in enumerate((('IC1', 4), ('IC2', 3), ('IC2', 4))):
        x, y = 4+i*15, 17; L.place(ic, x, y, unit=u, lab='b'); L.w((x-3, y+1), (x-4, y+1)); L.gnd((x-4, y+1)); L.w((x-3, y-1), (x-4, y-1), (x-4, y-3), (x+4, y-3), (x+4, y), (x+3, y))
    L.text('Spare amplifiers', 0, 12.4, .74)
    L.text('12 V supply, for the Nano', 42, 23.4, .74); port('V12', (44, 25)); tap(44, 25, 'R43', 'R44', 'C19', 'S_V', 1)

    # ---- Nano, converters
    L.text('Arduino Nano and the bus', 66, -1, 1.1, 'head'); box('A1', 76, 14, ('t', 0, -11.6))
    port('+5V', (92, 18)); L.w((90, 18), (92, 18), (94, 18), (98, 18)); L.v('C3', 90, 18, lab='l'); L.gnd((90, 21))
    for ref, x, net, tp in (('R31', 94, 'SDA', 'TP12'), ('R32', 98, 'SCL', 'TP13')):
        L.v(ref, x, 18); L.w((x, 21), (x, 22.5), (x, 24)); L.place(tp, x, 24, 180, lab='b'); at(net, (x, 22.5), (x-2, 22.5))
    L.text('Converters', 100, -1, 1.1, 'head')
    for ref, x, cap in (('IC5', 107, 'C8'), ('IC3', 131, 'C6'), ('IC4', 155, 'C7')):
        box(ref, x, 8, ('t', 3.6, -4.5)); port('+5V', (x+11.5, 5)); L.v(cap, x+11.5, 5); L.gnd((x+11.5, 8))
    L.text('Thermometer: on a plug, touches the part', 42, 15, .74)
    port('DAC_D', (43, 18)); L.w((43, 18), (44, 18)); L.h('R30', 44, 18, lab='b'); L.w((47, 18), (50, 18), (55, 18), (58, 18)); port('S_T', (55, 18))
    L.v('C17', 50, 18); L.gnd((50, 21)); L.place('J6', 60, 18, lab='r'); L.w((58, 20), (57, 20)); L.gnd((57, 20))
    for i in range(4):
        n, x, y = i+1, 109+17*i, 18
        port('V12', (x, y)); L.w((x, y), (x, y+1), (x+4, y+1), (x+4, y+1.5)); L.place(f'K{n}', x, y+3, unit=1, lab='l'); L.place(f'D{n+1}', x+4, y+3, 90); L.w((x+4, y+4.5), (x+4, y+5), (x, y+5), (x, y+6))
        L.place(f'Q{n}', x-1, y+8); L.gnd((x, y+10)); L.w((x-3, y+8), (x-5, y+8), (x-7, y+8)); L.v(f'R{32+n}', x-5, y+8, lab='l'); L.gnd((x-5, y+11)); port(f'K{n}_ON', (x-7, y+8))

    # ---- collector and base: driver, sense resistors, follower
    Y = 40
    for X, s, r1, k, ics, icf, uf, r5, rt, tps in ((0, 'C', 1, 1, 1, 'IC2', 1, 5, 20, ('TP7', 'TP8')), (70, 'B', 8, 3, 2, 'IC2', 2, 12, 24, ('TP9', 'TP10'))):
        L.text('Collector' if s == 'C' else 'Base', X, Y-7, 1.1, 'head')
        dac_in(X, Y, 'DAC_A' if s == 'C' else 'DAC_B', f'R{r1}', f'R{r1+1}'); L.place('IC1', X+13, Y, unit=ics, lab='b')
        L.w((X+10, Y-1), (X+9, Y-1), (X+9, Y-4), (X+11.5, Y-4)); L.h(f'R{r1+3}', X+11.5, Y-4); L.w((X+14.5, Y-4), (X+17, Y-4), (X+17, Y)); L.w((X+9, Y-4), (X+8, Y-4)); L.h(f'R{r1+2}', X+5, Y-4, 'r'); L.w((X+5, Y-4), (X+4, Y-4)); L.gnd((X+4, Y-4))
        L.w((X+16, Y), (X+17, Y), (X+18.5, Y), (X+20, Y)); L.place(tps[0], X+18.5, Y, lab='t'); L.w((X+17, Y), (X+17, Y+6)); tap(X+17, Y+6, f'R{rt}', f'R{rt+1}', f'C{12+(rt-20)//2}', f'S_{s}D', -1)
        L.w((X+20, Y), (X+26, Y)); L.h(f'R{r5}', X+26, Y); L.w((X+29, Y), (X+34, Y))
        L.w((X+20, Y), (X+20, Y+1)); L.v(f'R{r5+1}', X+20, Y+1); L.w((X+20, Y+4), (X+20, Y+5), (X+24, Y+5)); L.w((X+20, Y+5), (X+20, Y+11), (X+24, Y+11))
        L.w((X+18.5, Y), (X+18.5, Y+17), (X+24, Y+17)); L.w((X+18.5, Y+17), (X+18.5, Y+23), (X+24, Y+23))
        for j, y in enumerate((5, 11, 17, 23)): L.place(f'K{k+j//2}', X+26, Y+y, unit=2+j % 2, lab='t'); L.open((X+28, Y+y-1))
        for y in (6, 18): L.w((X+28, Y+y), (X+30, Y+y), (X+34, Y+y)); L.w((X+28, Y+y+6), (X+30, Y+y+6), (X+30, Y+y))
        L.w((X+34, Y), (X+34, Y+3), (X+34, Y+6), (X+34, Y+18))
        if s == 'C': L.w((X+34, Y+3), (X+35, Y+3)); L.h('R40', X+35, Y+3, lab='b'); L.w((X+38, Y+3), (X+38, Y))
        L.w((X+34, Y), (X+35, Y)); L.h(f'R{r5+2}', X+35, Y)
        port('PIN_'+s, (X+39, Y)); L.w((X+38, Y), (X+39, Y), (X+39, Y+1)); L.h('R41' if s == 'C' else 'R42', X+39, Y+1, lab='b'); L.place(icf, X+45, Y, unit=uf, lab='b')
        L.w((X+42, Y-1), (X+41, Y-1), (X+41, Y-3), (X+49, Y-3), (X+49, Y), (X+48, Y)); L.w((X+49, Y), (X+50.5, Y), (X+53, Y)); L.place(tps[1], X+50.5, Y, lab='t')
        tap(X+53, Y, f'R{rt+2}', f'R{rt+3}', f'C{13+(rt-20)//2}', f'S_{s}F', 1)

    # ---- emitter
    X, Y = 0, 82
    L.text('Emitter', X, Y-12, 1.1, 'head'); dac_in(X, Y, 'DAC_C', 'R15', 'R16'); L.place('IC1', X+13, Y, unit=3, lab='b')
    L.w((X+10, Y-1), (X+9, Y-1), (X+9, Y-4), (X+9, Y-9), (X+11.5, Y-9)); L.w((X+9, Y-4), (X+11.5, Y-4)); L.h('C9', X+11.5, Y-4); L.h('R18', X+11.5, Y-9); L.w((X+9, Y-4), (X+8, Y-4)); L.h('R17', X+5, Y-4, 'r'); L.w((X+5, Y-4), (X+4, Y-4)); L.gnd((X+4, Y-4))
    L.w((X+14.5, Y-4), (X+17, Y-4), (X+17, Y)); L.w((X+16, Y), (X+17, Y), (X+19, Y)); L.place('TP11', X+17, Y, 180, lab='b'); L.h('R19', X+19, Y)
    L.w((X+14.5, Y-9), (X+26, Y-9), (X+26, Y)); L.w((X+22, Y), (X+23, Y)); port('PIN_E', (X+23, Y)); L.h('NT1', X+23, Y, lab='b'); L.w((X+26, Y), (X+28, Y)); port('E_SENSE', (X+28, Y)); tap(X+26, Y, 'R28', 'R29', 'C16', 'S_EC', 1)

    port('E_SENSE', (40, Y)); tap(40, Y, 'R38', 'R39', 'C18', 'S_EB', 1)

    # ---- sockets
    X, Y = 46, 76
    L.text('Part under test', X, 70, 1.1, 'head'); L.place('J2', X+14, Y, lab='r')
    for num, net in L.components['J2']['pins'].items(): px, py = L.pin('J2', num); at(net, (px, py), (px-3, py))
    L.place('J5', X+24, Y+13, lab='r'); port('PIN_E', (X+13, Y+13)); L.w((X+13, Y+13), (X+14, Y+13)); L.h('R37', X+14, Y+13); L.w((X+17, Y+13), (X+22, Y+13))
    for i, s in enumerate(('Any order of legs fits:', 'use three neighbouring holes,', 'turn the part round if needed')): L.text(s, X+17.5, Y+6.2+1.2*i, .74)
    for cap, net, y in (('C10', 'PIN_B', Y+13), ('C11', 'PIN_C', Y+18)): port(net, (X+3, y)); L.w((X+3, y), (X+4, y)); L.h(cap, X+4, y); L.w((X+7, y), (X+8, y)); port('PIN_E', (X+8, y))
    L.text('To calibrate: one wire from CAL', X+13, Y+16, .74); L.text('to C, then one from CAL to B', X+13, Y+17.2, .74)
    for ref, x in (('J3', 86), ('J4', 106)):
        L.text('Add-on: lines' if ref == 'J3' else 'Add-on: power, bus', x-8, 70, 1.1, 'head'); L.place(ref, x, Y, lab='r')
        for num, net in L.components[ref]['pins'].items():
            px, py = L.pin(ref, num)
            if net[:2] == 'J_':
                x0 = px-4-5*(int(num)-7); L.w((px, py), (x0, py)); L.h(next(r for r, c in L.components.items() if r[0] == 'R' and net in c['pins'].values()), x0-3, py); at(net[2:], (x0-3, py), (x0-4, py))
            else: at(net, (px, py), (px-(1.5 if net == 'GND' else 4), py))
    L.text('Test points', 124, 70, 1.1, 'head')
    for i, ref in enumerate(('TP1', 'TP2', 'TP3', 'TP4', 'TP5', 'TP6')):
        x, y = 126+i % 3*8, Y+i//3*8; net = TEST_POINTS[ref][0]
        L.place(ref, x, y, 0 if net == 'GND' else 180, lab='r'); L.gnd((x, y)) if net == 'GND' else port(net, (x, y))
    return L

if __name__ == '__main__':
    L = build()
    import wired
    wired.write(L, HERE, STEM, TITLE, REV, 'Measures transistors, JFETs and diodes for Pedal Box. Unplug J3 for discrete parts.', date='2026-12-26', offset=(3, 4))
