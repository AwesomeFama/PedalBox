"""A tiny plugin host for checking the built plugin. Usage: python host.py sound|stereo|twice|pickup|guitar|live|gate|state|hands|processor|reaper|window [pedal]   (python build.py first)"""
import ctypes as C, os, sys, time, re
from ctypes import wintypes as W
from pathlib import Path
import numpy as np
from build import HERE, OUT, where

CLAP = Path(os.environ.get('PEDALBOX_CLAP', HERE/'plugin/Pedal Box.clap'))   # another one to check, such as that of an unpacked package
u32, vp, cp, dbl = C.c_uint32, C.c_void_p, C.c_char_p, C.c_double
F = C.CFUNCTYPE

class Host(C.Structure): _fields_ = [('version', u32*3), ('data', vp), ('name', cp), ('vendor', cp), ('url', cp), ('release', cp), ('get_extension', F(vp, vp, cp)), ('request_restart', F(None, vp)), ('request_process', F(None, vp)), ('request_callback', F(None, vp))]
class HostParams(C.Structure): _fields_ = [('rescan', F(None, vp, u32)), ('clear', F(None, vp, u32, u32)), ('request_flush', F(None, vp))]
class HostState(C.Structure): _fields_ = [('mark_dirty', F(None, vp))]
class HostGui(C.Structure): _fields_ = [('hints', F(None, vp)), ('resize', F(C.c_bool, vp, u32, u32)), ('show', F(C.c_bool, vp)), ('hide', F(C.c_bool, vp)), ('closed', F(None, vp, C.c_bool))]
class Header(C.Structure): _fields_ = [('size', u32), ('time', u32), ('space', C.c_uint16), ('type', C.c_uint16), ('flags', u32)]
class Value(C.Structure): _fields_ = [('header', Header), ('id', u32), ('cookie', vp), ('note', C.c_int32), ('port', C.c_int16), ('channel', C.c_int16), ('key', C.c_int16), ('value', dbl)]
class InEvents(C.Structure): _fields_ = [('ctx', vp), ('size', F(u32, vp)), ('get', F(vp, vp, u32))]
class OutEvents(C.Structure): _fields_ = [('ctx', vp), ('push', F(C.c_bool, vp, vp))]
class Buffer(C.Structure): _fields_ = [('data32', C.POINTER(C.POINTER(C.c_float))), ('data64', vp), ('channels', u32), ('latency', u32), ('constant', C.c_uint64)]
class Process(C.Structure): _fields_ = [('steady', C.c_int64), ('frames', u32), ('transport', vp), ('ins', C.POINTER(Buffer)), ('outs', C.POINTER(Buffer)), ('nin', u32), ('nout', u32), ('in_events', C.POINTER(InEvents)), ('out_events', C.POINTER(OutEvents))]
class Plugin(C.Structure): _fields_ = [('desc', vp), ('data', vp), ('init', F(C.c_bool, vp)), ('destroy', F(None, vp)), ('activate', F(C.c_bool, vp, dbl, u32, u32)), ('deactivate', F(None, vp)), ('start', F(C.c_bool, vp)), ('stop', F(None, vp)), ('reset', F(None, vp)), ('process', F(C.c_int32, vp, C.POINTER(Process))), ('get_extension', F(vp, vp, cp)), ('on_main_thread', F(None, vp))]
class Factory(C.Structure): _fields_ = [('count', F(u32, vp)), ('descriptor', F(vp, vp, u32)), ('create', F(vp, vp, C.POINTER(Host), cp))]
class Entry(C.Structure): _fields_ = [('version', u32*3), ('init', F(C.c_bool, cp)), ('deinit', F(None)), ('get_factory', F(vp, cp))]
class Info(C.Structure): _fields_ = [('id', u32), ('flags', u32), ('cookie', vp), ('name', C.c_char*256), ('module', C.c_char*1024), ('min', dbl), ('max', dbl), ('default', dbl)]
class Params(C.Structure): _fields_ = [('count', F(u32, vp)), ('info', F(C.c_bool, vp, u32, C.POINTER(Info))), ('value', F(C.c_bool, vp, u32, C.POINTER(dbl))), ('text', F(C.c_bool, vp, u32, dbl, vp, u32)), ('parse', F(C.c_bool, vp, u32, cp, C.POINTER(dbl))), ('flush', F(None, vp, C.POINTER(InEvents), C.POINTER(OutEvents)))]
class Stream(C.Structure): _fields_ = [('ctx', vp), ('move', F(C.c_int64, vp, vp, C.c_uint64))]
class State(C.Structure): _fields_ = [('save', F(C.c_bool, vp, C.POINTER(Stream))), ('load', F(C.c_bool, vp, C.POINTER(Stream)))]
class Latency(C.Structure): _fields_ = [('get', F(u32, vp))]
class HostLatency(C.Structure): _fields_ = [('changed', F(None, vp))]
class Render(C.Structure): _fields_ = [('hard', F(C.c_bool, vp)), ('set', F(C.c_bool, vp, C.c_int32))]
class Window(C.Structure): _fields_ = [('api', cp), ('handle', vp)]
class Gui(C.Structure): _fields_ = [('supported', F(C.c_bool, vp, cp, C.c_bool)), ('preferred', vp), ('create', F(C.c_bool, vp, cp, C.c_bool)), ('destroy', F(None, vp)), ('set_scale', F(C.c_bool, vp, dbl)), ('get_size', F(C.c_bool, vp, C.POINTER(u32), C.POINTER(u32))), ('can_resize', F(C.c_bool, vp)), ('hints', vp), ('adjust', F(C.c_bool, vp, C.POINTER(u32), C.POINTER(u32))), ('set_size', F(C.c_bool, vp, u32, u32)), ('set_parent', F(C.c_bool, vp, C.POINTER(Window))), ('transient', vp), ('title', vp), ('show', F(C.c_bool, vp)), ('hide', F(C.c_bool, vp))]

USER = OUT/'user'; os.environ['APPDATA'] = str(USER); CHOICES = USER/'Pedal Box/settings.txt'   # what is chosen under Advanced here stays away from the user's own choice
os.environ['PEDALBOX_LINK'] = LINK = f'Local\\PedalBoxCheck{os.getpid()}'                  # and what is measured here away from a plugin that somebody plays
LIB = C.CDLL(str(CLAP)); ENTRY = Entry.in_dll(LIB, 'clap_entry'); assert ENTRY.init(str(CLAP).encode())

class Box:
    """One plugin the way a host sees it."""
    def __init__(self):
        self.log, self.callback, self.told, self.resized, self.again = [], False, [], None, 0
        self.hp = HostParams(F(None, vp, u32)(lambda h, f: self.log.append(f'rescan {f}')), F(None, vp, u32, u32)(lambda h, a, b: None), F(None, vp)(lambda h: self.log.append('flush')))
        self.hs = HostState(F(None, vp)(lambda h: self.log.append('dirty')))
        def resize(h, w, q): self.resized = (w, q); return True
        self.hg = HostGui(F(None, vp)(lambda h: None), F(C.c_bool, vp, u32, u32)(resize), F(C.c_bool, vp)(lambda h: True), F(C.c_bool, vp)(lambda h: True), F(None, vp, C.c_bool)(lambda h, b: None))
        self.hl = HostLatency(F(None, vp)(lambda h: self.log.append('latency'))); ext = {b'clap.params': self.hp, b'clap.state': self.hs, b'clap.gui': self.hg, b'clap.latency': self.hl}
        def again(h): self.callback = True
        def restart(h): self.again += 1
        nothing = F(None, vp)(lambda h: None); self.host = Host((1, 2, 0), None, b'check', b'', b'', b'1', F(vp, vp, cp)(lambda h, n: C.addressof(ext[n]) if n in ext else None), F(None, vp)(restart), nothing, F(None, vp)(again))
        f = C.cast(ENTRY.get_factory(b'clap.plugin-factory'), C.POINTER(Factory)); assert f.contents.count(f) == 1
        self.p = f.contents.create(f, C.byref(self.host), b'pcbstuff.pedal-box'); self.v = Plugin.from_address(self.p); assert self.v.init(self.p)
        e = lambda n, t: C.cast(self.v.get_extension(self.p, n), C.POINTER(t)).contents
        self.params, self.stateful, self.latency, self.gui, self.render = e(b'clap.params', Params), e(b'clap.state', State), e(b'clap.latency', Latency), e(b'clap.gui', Gui), e(b'clap.render', Render); self.running = False
        def push(o, h):
            t = Header.from_address(h).type; self.told.append((t, Value.from_address(h).id if t == 5 else C.c_uint32.from_address(h+16).value, Value.from_address(h).value if t == 5 else None)); return True
        self.out = OutEvents(None, F(C.c_bool, vp, vp)(push))
    def names(self):
        r = {}
        for i in range(self.params.count(self.p)):
            q = Info(); assert self.params.info(self.p, i, C.byref(q)); 
            if not q.flags & 4: r[q.name.decode()] = q
        return r
    def get(self, name): x = dbl(); assert self.params.value(self.p, self.names()[name].id, C.byref(x)); return x.value
    def text(self, name, x=None): b = C.create_string_buffer(256); assert self.params.text(self.p, self.names()[name].id, self.get(name) if x is None else x, b, 256); return b.value.decode()
    def events(self, items):
        self.vals = [Value(Header(C.sizeof(Value), t, 0, 5, 0), i, None, -1, -1, -1, -1, x) for t, i, x in items]
        return InEvents(None, F(u32, vp)(lambda s: len(self.vals)), F(vp, vp, u32)(lambda s, i: C.addressof(self.vals[i])))
    def put(self, **k): n = self.names(); ev = self.events([(0, n[q.replace('_', ' ')].id, x) for q, x in k.items()]); self.params.flush(self.p, C.byref(ev), C.byref(self.out))
    def start(self, rate=48000, block=512): assert self.v.activate(self.p, rate, 1, block) and self.v.start(self.p); self.running = True
    def stop(self): self.v.stop(self.p); self.v.deactivate(self.p); self.running = False
    def run(self, x, block=512, moves=(), right=None, wires=2):
        """moves: (sample, knob name, value); right: the right channel, else it is .5; wires: channels in and out"""
        x = np.asarray(x, np.float32); right = np.full(len(x), .5, np.float32) if right is None else np.asarray(right, np.float32); y = np.zeros((2, len(x)), np.float32); ids = {q: i.id for q, i in self.names().items()}; self.peak = 0; t0 = time.perf_counter(); inside = 0
        for a in range(0, len(x), block):
            n = min(block, len(x)-a); i = (np.ascontiguousarray(x[a:a+n]), np.ascontiguousarray(right[a:a+n])); o = np.zeros((2, n), np.float32)
            P = C.POINTER(C.c_float); ip = (P*2)(*(q.ctypes.data_as(P) for q in i)); op = (P*2)(*(q.ctypes.data_as(P) for q in o)); bi, bo = Buffer(ip, None, wires, 0, 0), Buffer(op, None, wires, 0, 0)
            ev = self.events([(t-a, ids[q], v) for t, q, v in moves if a <= t < a+n]); c = Process(a, n, None, C.pointer(bi), C.pointer(bo), 1, 1, C.pointer(ev), C.pointer(self.out))
            t = time.perf_counter(); assert self.v.process(self.p, C.byref(c)) == 1; t = time.perf_counter()-t; inside += t; self.peak = max(self.peak, t); y[:, a:a+n] = o
            if self.callback: self.callback = False; self.v.on_main_thread(self.p)
        self.took = inside; return y
    def save(self):
        b = bytearray()
        def w(s, q, n): n = min(n, 1000); b.extend(C.string_at(q, n)); return n
        s = Stream(None, F(C.c_int64, vp, vp, C.c_uint64)(w)); assert self.stateful.save(self.p, C.byref(s)); return bytes(b)
    def load(self, d):
        at = [0]
        def r(s, q, n): n = min(n, 777, len(d)-at[0]); C.memmove(q, d[at[0]:at[0]+n], n); at[0] += n; return n
        s = Stream(None, F(C.c_int64, vp, vp, C.c_uint64)(r)); return self.stateful.load(self.p, C.byref(s))
    def close(self):
        if self.running: self.stop()
        self.v.destroy(self.p)
    @classmethod
    def knobs(cls, folder): b = cls(); b.load(pedal(folder)); r = [q for q, i in b.names().items() if i.id >= 10]; b.close(); return r

def pedal(folder):
    """The project data of a freshly chosen pedal: what the plugin would have saved."""
    return f'PEDALBOX 1\nfile {folder}\nbypass 0\ninput 0\noutput 0\ntext\n'.encode()+re.sub(rb'(?m)^\.circuit "(.+?)"\r?\n', lambda m: b'.spice "'+m[1]+b'"\n'+(where(folder)/m[1].decode()).read_bytes()+b'.endspice\n', (where(folder)/'pedal.txt').read_bytes())

def raw_pedal(folder):
    return re.sub(rb'(?m)^\.circuit "(.+?)"\r?\n', lambda m: b'.spice "'+m[1]+b'"\n'+(where(folder)/m[1].decode()).read_bytes()+b'.endspice\n', (where(folder)/'pedal.txt').read_bytes())

def chain(*folders, stereo=(), bypass=(), selected=0, twice=0, pickup=0, gate=0):
    """PEDALBOX 2 project data for 2 or 3 chained models."""
    out = bytearray(f'PEDALBOX 2\npickup {pickup}\ngate {gate}\nvolume 1\ntone 1\ndouble {twice}\nslots {len(folders)}\nselected {selected}\n'.encode())
    for i, f in enumerate(folders):
        txt = raw_pedal(f)
        st = stereo[i] if i < len(stereo) else 0
        bp = bypass[i] if i < len(bypass) else 0
        out.extend(f'slot\nfile {f}\nbypass {bp}\ninput 0\noutput 0\nstereo {st}\ntext {len(txt)}\n'.encode())
        out.extend(txt)
    return bytes(out)

def top(folder):
    """Volts that come out as digital full scale."""
    m = re.search(r'(?m)^\.volts\s+(\S+)(?:[ \t]+(\S+))?', (where(folder)/'pedal.txt').read_text(encoding='utf-8')); return float(m[2] or m[1]) if m else 5.

def diff(a, b): return float(np.sum((a-b)**2)/np.sum(b**2))

def sound():
    sys.path.insert(0, str(HERE)); from check import play, feed, SPANS
    u = feed(SPANS['second chord'])[:96000]; x = (u/5).astype(np.float32); fine = lambda ok: 'ok ' if ok else 'BAD'
    def same(label, file, folder, rate=48000, block=512, **k):
        b = Box(); assert b.load(pedal(folder)); b.start(rate, block)
        n = b.names(); b.put(**{q: (v/2 if q == 'Mode' else v) for q, v in k.items()}); b.v.reset(b.p); b.run(np.zeros(rate//5, np.float32), block); y = b.run(x, block)
        ref, s = play(file, np.concatenate([np.zeros(rate//5), x.astype(float)*5]), 'host', rate=rate, **k); ref = ref[rate//5:]; late = b.latency.get(b.p); e = diff(y[0][late:], ref[:len(x)-late]/top(folder))
        print(fine(e < 1e-9 and np.array_equal(y[0], y[1]) and not s['stuck']), f'{label}: differs from the test program by {e:.1e}, {s["stuck"]} samples unsolved, delay {late}, load {100*b.took/(len(x)/rate):.1f} %, slowest block {100*b.peak/(block/rate):.0f} %'); b.close()
    for m in range(3): same(f'FZ-2 mode {m}', where('FZ-2')/'pedal.txt', 'FZ-2', Mode=m, Gain=.5, Bass=.3, Treble=1, Level=.7)
    same('Fuzz Face, blocks of 37', where('Fuzz Face')/'pedal.txt', 'Fuzz Face', block=37, Fuzz=.8, Volume=.5); same('96 kHz', where('FZ-2')/'pedal.txt', 'FZ-2', rate=96000, Mode=1, Gain=.3, Bass=.6, Treble=.5, Level=.7)

    box = lambda n: next(where(n).glob('*.cir'), where(n)/'pedal.txt')   # op-amp pedals: the plugin's pedal.txt against the bare netlist, if there is one
    same('TS9', box('TS9'), 'TS9', Drive=.8, Tone=.3, Level=.6); same('Centaur', box('Centaur'), 'Centaur', Gain=.7, Treble=.6, Output=.4)
    same('Orange Squeezer, knobs renamed', where('Orange Squeezer')/'pedal.txt', 'Orange Squeezer', Bias=.3, Volume=.8); same('Phase 90', box('Phase 90'), 'Phase 90', Speed=.9, Trimmer=.56)
    tube = lambda n, **k: same(n, where(n)/'pedal.txt', n, **k)   # tubes, MOSFETs and coils
    tube('Cry Baby', Pedal=.8); tube('OCD', Drive=.9); tube('JCM800 Preamp', Gain=.8); tube('5E3', Volume=.6); tube('5E3 Iron', Volume=1); tube('ODS', Channel=1); tube('AC30', Cut=.7); tube('JCM800', Master=.4); tube('Rockerverb 50', Reverb=.6); tube('BE-100', Gain=.8); tube('Express', Tubes=1); tube('1959 Super Lead', Input=2); tube('JCM800 2204', Gain=.8); tube('1962 Bluesbreaker', Tremolo=1)
    tube('AC30-6 Top Boost', Input=2); tube('SLO-100', Channel=0); tube('Dual Rectifier', Rectifier=1); tube('Mark IIC+', Power=0); tube('DR103', Input=2); tube('OR120', Volume=1); tube('5150', Channel=0); tube('Deluxe Reverb', Tremolo=1); tube('Twin Reverb', Channel=0); tube('Princeton Reverb', Volume=.8); tube('Bassman 5F6-A', Input=2); tube('Champ 5F1', Volume=1); tube('100W Power Amp', Presence=.8); tube('Dual Rectifier Power Amp', Presence=.8); tube('Twin Reverb Power Amp', Volume=.5); tube('VH4 Power Amp', Tubes=2, Depth=.8); tube('B-15N', Bass=.8); tube('SVT', Input=2); tube('1992 Super Bass', Input=2); tube('DR201', Input=2); tube('360-361', Fuzz=1); tube('Bass 400', Input=2); tube('800RB', Output=2, Biamp=1)
    for n, k in {'Analog Delay': dict(Time=.3), 'Chorus': {}, 'Tape Echo': {}, 'Ambient Reverb': dict(Mod=1), 'PT2399 Echo': dict(Time=.2), 'Optical Tremolo': {}, 'Optical Compressor': {}, 'Transformer Octave': dict(Boost=.9), 'Ring Modulator': dict(Mix=1)}.items(): same(n, where(n)/'pedal.txt', n, **k)   # delay lines, chips, oscillators, photocells, transformers
    same('Special Porpoise', where('Special Porpoise')/'pedal.txt', 'Special Porpoise')   # a node that only transistors and a capacitor reach
    for n, k in {'TTTSNB Preamp': {'Volume 1': .9, 'L-Bright': 1}, 'TTTSNB EQ': {'Low': .6, '80 Hz': .9, '750 Hz': .1}, 'TTTSNB': {'Low boost': .6, 'Graphic': 1}}.items(): same(n, where(n)/'pedal.txt', n, **k)   # knob names with spaces

    same('Flock', where('Flock')/'pedal.txt', 'Flock', Track=.4)        # logic

    # knob events, block size must not matter; a switch flipped while playing settles into the other circuit
    def moved(block):
        b = Box(); b.load(pedal('FZ-2')); b.start(48000, block); y = b.run(x, block, [(10000, 'Gain', .1), (20000, 'Mode', 1), (30000, 'Mode', .5), (30010, 'Mode', 0), (50000, 'Bypass', 1), (60000, 'Bypass', 0), (70000, 'Output trim', -6), (80000, 'Gain', .9)])[0]; b.close(); return y
    a, c = moved(512), moved(480); print(fine(diff(a, c) < 1e-3), f'same moves in blocks of 512 and 480: {diff(a, c):.1e}'); d = x[50000-31:60000-31]
    print(fine(np.array_equal(a[51000:60000], d[1000:])), 'bypassed: the dry signal, untouched, with the same delay'); print(fine(np.isfinite(a).all() and abs(a).max() < 2), f'peak {abs(a).max():.2f}')
    jump = np.abs(np.diff(a)); print(fine(jump[49990:50600].max() < 1.2*jump.max()), 'no click at bypass')
    b = Box(); b.load(pedal('FZ-2')); b.start(); b.run(x[:20000]); b.put(Mode=.5); s = b.run(x[20000:])[0]; q = Box(); q.load(pedal('FZ-2')); q.start(); q.put(Mode=.5); q.v.reset(q.p); q.run(x[:20000]); r = q.run(x[20000:])[0]
    print(fine(diff(s[-40000:], r[-40000:]) < 1e-3), f'switched to Fuzz II while playing against Fuzz II all along, last part: {diff(s[-40000:], r[-40000:]):.1e}')
    b.load(pedal('Fuzz Face')); s = b.run(x)[0]; r = Box(); r.load(pedal('Fuzz Face')); r.start(); r = r.run(x)[0]; print(fine(diff(s[-40000:], r[-40000:]) < 1e-3 and sorted(b.names()) == sorted(['Bypass', 'Plugin bypass', 'Input trim', 'Output trim', 'Volume', 'Fuzz', 'Input cap', 'Transistors', 'Stereo', 'Pickup loading', 'Input gate', 'Guitar volume', 'Guitar tone', 'Double rate', 'Supply voltage'])), f'another pedal put on while playing: {diff(s[-40000:], r[-40000:]):.1e}, knobs {list(b.names())}')
    def flock(moves=(), **k): b = Box(); b.load(pedal('Flock')); b.put(Base=0, Oct1=1, Oct2=0, Track=.1, **k); b.start(); y = b.run((.02*np.sin(2*np.pi*200*np.arange(432000)/48000)).astype(np.float32), 512, moves)[0]; b.close(); return y
    level = lambda y: y-np.convolve(y, np.ones(960)/960, 'same'); pitch = lambda y: (lambda k: 48000*(len(k)-1)/(k[-1]-k[0]))(np.flatnonzero((y[:-1] < 0) & (y[1:] >= 0))); y = flock([(144000, 'Harmony', 6/8), (288000, 'Harmony', 1/8)], Harmony=2/8); hz = [pitch(level(y)[q-19200:q-960]) for q in (144000, 288000, 432000)]
    print(fine(np.allclose(hz, [300, 700, 200], rtol=1e-3)), f'Flock at 200 Hz, Harmony turned from 3 to 7 to 2 while playing: Oct1 at {hz[0]:.1f}, {hz[1]:.1f}, {hz[2]:.1f} Hz')
    n = b.run(np.full(20000, np.nan, np.float32))[0]; print(fine(np.isfinite(n).all()), 'broken input (not a number) gives silence, not noise')

def stereo():
    """Two pedals under one set of knobs: each side against the same pedal in mono. The solver takes both at once, so they agree as closely as it solves, not to the bit."""
    sys.path.insert(0, str(HERE)); from check import feed, SPANS
    ok = lambda y, t: print('ok ' if y else 'BAD', t); u = feed(SPANS['second chord'])/5; x, z = u[:96000].astype(np.float32), (.6*u[24000:120000][::-1]).astype(np.float32); same = np.array_equal; far = lambda *p: max(diff(a, b) for a, b in p); near = lambda *p: far(*p) < 1e-9
    def one(n, left, right=None, two=0, rate=48000, moves=(), **k): b = Box(); assert b.load(pedal(n)); b.put(Stereo=two, **k); b.start(rate); y = b.run(left, 512, moves, right); t = 100*b.took*rate/len(left); b.close(); return y, t
    shift = lambda k, top: [(10000, k, .1), (20000, k, .9), (30000, 'Input trim', -6), (50000, 'Bypass', 1), (60000, 'Bypass', 0), (70000, 'Output trim', 3)]+([(40000, top, 0), (40010, top, 1)] if top else [])
    for n, k, top in (('FZ-2', 'Gain', 'Mode'), ('Fuzz Face', None, None), ('Phase 90', 'Speed', None), ('Optical Tremolo', None, None), ('Chorus', None, None), ('PT2399 Echo', 'Time', None), ('5E3 Iron', 'Volume', None), ('Flock', 'Track', None)):
        k = k or next(q for q in Box.knobs(n)); m = shift(k, top); (a, t1), (b, _), (c, t2) = one(n, x, moves=m), one(n, z, moves=m), one(n, x, z, 1, moves=m)
        ok(far((c[0], a[0]), (c[1], b[0])) < (1e-6 if n == 'Phase 90' else 1e-9) and same(a[0], a[1]) and not same(c[0], c[1]), f'{n}: with knobs, trims and bypass moving, each side differs from the mono pedal by {far((c[0], a[0]), (c[1], b[0])):.1e}; load {t1:.1f} % mono, {t2:.1f} % stereo')
    # Back from bypass its oscillator starts at a resting point where it can only balance, so the last bits decide within a sample when it falls off, and the sweep keeps that shift. Without bypass it has to agree like the others.
    m = [q for q in shift('Speed', None) if q[1] != 'Bypass']; a, b, c = one('Phase 90', x, moves=m)[0], one('Phase 90', z, moves=m)[0], one('Phase 90', x, z, 1, moves=m)[0]; ok(near((c[0], a[0]), (c[1], b[0])), f'MXR Phase 90 without bypass: {far((c[0], a[0]), (c[1], b[0])):.1e}')
    y = one('Phase 90', x, x, 1)[0]; ok(same(y[0], y[1]), 'the same signal on both sides stays the same: the phasers swing together'); y = one('FZ-2', x, z, 1, 96000)[0]; e = far((y[0], one('FZ-2', x, rate=96000)[0][0]), (y[1], one('FZ-2', z, rate=96000)[0][0])); ok(e < 1e-9, f'at 96 kHz too: {e:.1e}')

    # turned on and off while playing
    n = 'FZ-2'; mono, other = one(n, x)[0][0], one(n, z)[0][0]; y = one(n, x, z, moves=[(20000, 'Stereo', 1), (60000, 'Stereo', 0)])[0]
    ok(same(y[:, :20000], np.stack([mono]*2)[:, :20000]), 'mono until it is turned on'); ok(diff(y[0][40000:60000], mono[40000:60000]) < 1e-3 and diff(y[1][40000:60000], other[40000:60000]) < 1e-3, f'then stereo: {diff(y[0][40000:60000], mono[40000:60000]):.1e} left, {diff(y[1][40000:60000], other[40000:60000]):.1e} right'); ok(same(y[0][64000:], y[1][64000:]) and diff(y[0][80000:], mono[80000:]) < 1e-3, f'and mono again: {diff(y[0][80000:], mono[80000:]):.1e}')
    jump = lambda q: np.abs(np.diff(q)).max(); ok(all(max(jump(y[s][19990:23000]), jump(y[s][59990:63000])) < 1.2*max(jump(mono), jump(other)) for s in (0, 1)), 'without a click')
    b = Box(); b.load(pedal(n)); b.start(); b.put(Bypass=1); b.run(x[:4000], right=z[:4000]); b.put(Stereo=1); b.run(x[:4000], right=z[:4000]); y = b.run(x[4000:9000], right=z[4000:9000]); ok(same(y[0][31:], x[4000:8969]) and same(y[1][31:], z[4000:8969]), 'bypassed in stereo: both dry signals, untouched')
    b.put(Stereo=0); b.run(x[:4000], right=z[:4000]); b.put(Stereo=1); b.run(x[:600], right=z[:600]); b.put(Stereo=0); b.run(x[:4000], right=z[:4000]); y = b.run(x[4000:9000], right=z[4000:9000]); ok(same(y[0], y[1]) and same(y[0][31:], x[4000:8969]), 'and in mono the left one on both')
    b.put(Bypass=0, Stereo=1); b.load(pedal('Fuzz Face')); ok(b.get('Stereo') == 0, 'project data without the line means mono'); b.put(Stereo=1); b.run(x[:2000]); s = b.save(); b.close(); b = Box(); b.load(s); ok(b.get('Stereo') == 1 and b.text('Stereo') == 'Stereo' and b.save() == s, 'stereo is saved'); b.load(b'broken'); ok(b.get('Stereo') == 1, 'refused data leaves it')
    b.start(); y = b.run(x, right=z); ok(near((y[0], one('Fuzz Face', x)[0][0]), (y[1], one('Fuzz Face', z)[0][0])), 'and plays in stereo when opened'); b.stop(); b.start(96000); y = b.run(x, right=z); ok(near((y[1], one('Fuzz Face', z, rate=96000)[0][0])), 'also after the sample rate changes'); b.stop(); b.put(Stereo=0); b.start(96000); y = b.run(x, right=z); ok(same(y[0], y[1]), 'turned off while nothing plays'); b.close()
    b = Box(); b.load(pedal(n)); b.put(Stereo=1); b.start(); y = b.run(x, wires=1); ok(near((y[0], mono)) and not y[1].any(), 'a host with one channel gets the left side'); b.close()

    # two outputs: the second is the first one's treble. Each against a pedal that has it as its only output
    for n in ('Fuzz Face', 'PT2399 Echo'):
        text = pedal(n); node = re.search(rb'(?m)^\.out (\S+)', text)[1]; out = lambda o: re.sub(rb'(?m)^\.out .*$', b'.out '+o, text)+b'\nCSECOND '+node+b' SECOND 1n\nRSECOND SECOND 0 100k\n'; both = node+b' SECOND'
        def play(o, left, right=None, two=0, moves=()): b = Box(); assert b.load(out(o)); b.put(Stereo=two); b.start(); y = b.run(left, 512, moves, right); b.close(); return y
        m = [(20000, 'Output trim', -6), (50000, 'Bypass', 1), (60000, 'Bypass', 0)]; y, l, r = play(both, x, z, moves=m), play(node, x, moves=m), play(b'SECOND', x, moves=m); ok(near((y[0], l[0]), (y[1], r[0])) and not same(y[0], y[1]), f'{n} with two outputs, mono: left the first, right the second, {far((y[0], l[0]), (y[1], r[0])):.1e}')
        y, r = play(both, x, z, 1), play(b'SECOND', z); l = play(node, x); ok(near((y[0], l[0]), (y[1], r[0])), f"in stereo: the left side's first and the right side's second, {far((y[0], l[0]), (y[1], r[0])):.1e}")

def twice():
    """The 2x button: the plugin against the engine at double the internal rate, switched while it plays, in stereo, at every sample rate, saved."""
    sys.path.insert(0, str(HERE)); from check import feed, play, SPANS
    ok = lambda y, t: print('ok ' if y else 'BAD', t); x = (feed(SPANS['second chord'])[:96000]/5).astype(np.float32); z = (.6*x[::-1]).astype(np.float32); same = np.array_equal
    def one(n, left=x, right=None, two=0, rate=48000, moves=(), **k): b = Box(); assert b.load(pedal(n)); b.put(Stereo=two, **k); b.start(rate); y = b.run(left, 512, moves, right); t = 100*b.took*rate/len(left); late = b.latency.get(b.p); b.close(); return y, t, late
    for n in ('FZ-2', 'Express', 'PT2399 Echo', 'Flock'):
        (a, t1, _), (b, t2, late), (c, t3, _), (l, _, _), (d, _, _) = one(n), one(n, Double_rate=1), one(n, x, z, 1, Double_rate=1), one(n, z, Double_rate=1), one(n, x, z, 1)
        y, s = play(where(n)/'pedal.txt', 5*x.astype(float), f'twice {n}', extra=['twice']); m = len(x)-31; e = diff(b[0][31:], y[:m]/top(n))
        ok(e < 1e-9 and s['over'] == 8 and late == 31 and not same(a[0], b[0]), f'{n}: with 2x the plugin plays what the engine does at 384 kHz, {e:.1e}; it differs from normal by {diff(b[0], a[0]):.1e}'); e = max(diff(c[0], b[0]), diff(c[1], l[0])); ok(e < 1e-6, f'    each side in stereo is that pedal in mono: {e:.1e}; load {t1:.1f} % normal, {t2:.1f} % with 2x, {t3:.1f} % in stereo')
    n = 'FZ-2'; a, b = one(n)[0][0], one(n, Double_rate=1)[0][0]; ok(same(one(n, Double_rate=0)[0][0], a), 'off is the default'); y = one(n, moves=[(20000, 'Double rate', 1), (60000, 'Double rate', 0)])[0][0]
    ok(same(y[:20000], a[:20000]) and diff(y[40000:60000], b[40000:60000]) < 1e-3 and diff(y[80000:], a[80000:]) < 1e-3, f'switched while it plays: {diff(y[40000:60000], b[40000:60000]):.1e} from the start with 2x, {diff(y[80000:], a[80000:]):.1e} back at normal'); jump = lambda q: np.abs(np.diff(q)).max(); ok(max(jump(y[19990:23000]), jump(y[59990:63000])) < 1.2*jump(a), 'without a click')
    for rate, late in ((44100, 31), (96000, 31), (192000, 31)): y, _, got = one(n, rate=rate, Double_rate=1); ok(got == late and np.isfinite(y).all() and np.abs(y).max() > .001, f'at {rate} Hz it plays, {got} samples late')
    b = Box(); b.load(pedal(n)); b.start(192000); ok(b.latency.get(b.p) == 0, 'at 192 kHz without 2x nothing is late'); b.put(Double_rate=1); b.run(x[:20000]); ok(b.again == 1 and 'latency' not in b.log, 'turning it on asks the host for a restart, since the delay changes'); b.stop(); b.start(192000); ok(b.latency.get(b.p) == 31 and b.log.count('latency') == 1, 'which then hears of the new delay'); b.stop(); b.start(192000); ok(b.log.count('latency') == 1, 'once'); b.put(Bypass=1); b.run(x[:20000]); y = b.run(x[20000:30000]); ok(same(y[0][31:], x[20000:29969]), 'the bypassed signal is as late'); b.close()
    b = Box(); b.load(pedal(n)); b.start(); b.put(Double_rate=1); b.run(x[:20000]); ok(b.again == 0, 'at 48 kHz it needs no restart'); s = b.save(); b.close(); b = Box(); ok(b.load(s) and b.get('Double rate') == 1 and b.text('Double rate') == 'On' and b.save() == s, 'it is saved with the project'); b.load(b'broken'); ok(b.get('Double rate') == 1, 'refused data leaves it'); b.load(re.sub(rb'\ndouble \S+', b'', s)); ok(b.get('Double rate') == 0, 'a project from before it opens with it off'); b.close()

def switches():
    """A pedal with too many switches to work out every combination at once: against the same pedal without the extra ones."""
    sys.path.insert(0, str(HERE)); from check import feed, SPANS
    ok = lambda y, t: print('ok ' if y else 'BAD', t); x = (feed(SPANS['second chord'])[:96000]/5).astype(np.float32); z = (.6*x[::-1]).astype(np.float32); same = np.array_equal; few = pedal('FZ-2')
    many = few+''.join(f'\n.switch X{k} 0 0 "Off" "Off" "On"\nRX{k} X{k} 0 1k\nSX{k} X{k} 0 X{k} "On"' for k in range(1, 23)).encode()+b'\n'   # 22 more: 12 million combinations that sound like three
    def one(d, moves=(), offline=False, two=0, block=512, calls=True, **k):
        b = Box(); assert b.load(d); b.put(Stereo=two, **k); b.render.set(b.p, offline); b.start(48000, block); y = []
        for a in range(0, len(x), block): y.append(b.run(x[a:a+block], block, [(t-a, q, v) for t, q, v in moves if a <= t < a+block], z[a:a+block])); b.callback &= calls
        t = b.text('Mode' if 'Mode' in b.names() else 'Load'); b.close(); return np.concatenate(y, 1), t
    m = [(20000, 'Mode', 1), (30000, 'Gain', .9), (45000, 'Mode', .5)]; more = [(33000, 'X3', 1), (60000, 'X22', 1), (60000, 'X1', 1)]
    ok(diff(one(many)[0][0], one(few)[0][0]) < 1e-9, 'it opens and plays the same'); ok(diff(one(many, Mode=1)[0][0], one(few, Mode=1)[0][0]) < 1e-9, 'also with a switch set before it plays')
    (a, _), (c, t) = one(few, m), one(many, m); far = lambda s, e: diff(c[0][s:e], a[0][s:e]); ok(t == 'Fuzz II' and far(0, 20000) < 1e-9 and max(far(38000, 45000), far(80000, 96000)) < 1e-3, f'switched while playing: {far(38000, 45000):.1e} and {far(80000, 96000):.1e} once it has settled'); jump = lambda q: np.abs(np.diff(q)).max(); ok(jump(c[0]) < 1.2*jump(a[0]), 'without a click')
    r, _ = one(many, m, True); ok(diff(r[0], a[0]) < 1e-9, f'rendered offline it switches at the same sample: {diff(r[0], a[0]):.1e} all the way'); q, _ = one(many, m, True, block=333); ok(diff(q[0], r[0]) < 1e-3, f'in blocks of 333 too: {diff(q[0], r[0]):.1e}')
    r, _ = one(many, m+more, True, 1); a, _ = one(few, m, two=1); e = [diff(r[s][80000:], a[s][80000:]) for s in (0, 1)]; ok(max(e) < 1e-3, f'in stereo, with the extra switches moving as well: {max(e):.1e}')
    b = Box(); b.load(many); b.start(); b.run(x[:4000]); b.put(Mode=1); b.stop(); b.start(); b.v.reset(b.p); y = b.run(x)[0]; ok(not b.log.count('BAD') and diff(y, one(few, Mode=1)[0][0]) < 1e-3, 'switched while nothing plays'); b.put(Bypass=1); b.run(x[:4000]); b.put(Mode=0); b.run(x[:4000]); b.put(Bypass=0); y = b.run(x)[0]; ok(diff(y[20000:], one(few)[0][0][20000:]) < 1e-3, 'and while bypassed')
    g = dict(Pickup_loading=2, Guitar_volume=.6, Guitar_tone=.3); r, _ = one(many, m, True, **g); a, _ = one(few, m, **g); ok(diff(r[0], a[0]) < 1e-9 and diff(a[0], one(few, m)[0][0]) > .1, f"the next circuit keeps the guitar's pickup, volume and tone: {diff(r[0], a[0]):.1e}")
    s = b.save(); c = Box(); ok(c.load(s) and c.save() == s and c.text('X1') == 'Off', 'saved and loaded'); c.close()
    rng = np.random.default_rng(1); n = [q for q in b.names() if q[0] == 'X' or q == 'Mode']; y = b.run(x, 64, [(int(t), n[rng.integers(len(n))], float(rng.integers(2))) for t in np.sort(rng.integers(0, 90000, 400))])[0]; ok(np.isfinite(y).all() and abs(y).max() < 2, f'400 random flips in two seconds: peak {abs(y).max():.2f}, slowest block {100*b.peak*48000/64:.0f} %'); b.close()
    for amp, other in (('360-361', 'Fuzz'), ('SVT', 'Ultra high I')):       # one speaker's circuits at a time, and one circuit at a time
        d = pedal(amp); f = d.decode(); to = place_of(f, 'Load', 'Veteran 30'); start = one(d, offline=True)[0][0]; b = Box(); b.load(d); b.put(Load=to); b.put(**{other.replace(' ', '_'): 1}); b.start(); alone = b.run(x, right=z)[0]; b.close(); r = one(d, [(20000, 'Load', to), (30000, other, 1)], True)[0][0]
        ok(np.array_equal(r[:20000], start[:20000]) and diff(r[70000:], alone[70000:]) < 1e-3 and diff(start[70000:], alone[70000:]) > 1e-3, f'{amp}: another speaker and {other} while playing: {diff(r[70000:], alone[70000:]):.1e} from having them all along, {diff(start[70000:], alone[70000:]):.1e} from neither'); ok(jump(r) < 1.5*max(jump(start), jump(alone)), f'{amp}: without a click')

def pickup():
    """Pickup loading: against the test program with the same guitar in front, switched while playing, and kept by the project."""
    sys.path.insert(0, str(HERE)); from check import play, feed, SPANS, GUITARS
    ok = lambda y, t: print('ok ' if y else 'BAD', t); x = (feed(SPANS['second chord'])[:96000]/5).astype(np.float32); z = (.6*x[::-1]).astype(np.float32); same = np.array_equal; P = 'Pickup loading'; names = ['Off', *GUITARS]
    def one(n, left, right=None, guitar=0, two=0, rate=48000, moves=()): b = Box(); assert b.load(pedal(n)); b.put(Stereo=two, Pickup_loading=guitar); b.start(rate); b.run(np.zeros(rate//5, np.float32), right=np.zeros(rate//5)); y = b.run(left, 512, moves, right); b.close(); return y
    b = Box(); b.load(pedal('Kewpie Fuzz')); ok([b.text(P, k) for k in range(4)] == names and b.get(P) == 0, f'the choices are {names}, off at first'); q = b.names()[P]; ok((q.min, q.max, q.flags) == (0, 3, 1), 'four steps, not automatable'); v = dbl(); ok(all(b.params.parse(b.p, q.id, t.encode(), C.byref(v)) and v.value == k for k, t in enumerate(names)), 'typed by name'); b.close()
    for n in ('Kewpie Fuzz', 'Fuzz Face', 'TS9', '5E3'):
        off = one(n, x)[0]
        for k, g in enumerate(GUITARS, 1):
            y = one(n, x, guitar=k)[0]; ref, s = play(where(n)/'pedal.txt', np.concatenate([np.zeros(9600), x.astype(float)*5]), 'host pickup', extra=['pickup='+':'.join(map(repr, GUITARS[g]))]); late = s['latency']; e = diff(y[late:], ref[9600:][:len(x)-late]/top(n))
            ok(e < 1e-9 and not s['stuck'], f'{n}, {g}: differs from the test program by {e:.1e}, and from the same pedal without loading by {diff(off, y):.1e}')
    n = 'Kewpie Fuzz'; both = one(n, x, z, 2, 1); left, right, plain = one(n, x, guitar=2)[0], one(n, z, guitar=2)[0], one(n, x)[0]; e = max(diff(both[0], left), diff(both[1], right)); ok(e < 1e-9, f'in stereo each side has a guitar of its own: {e:.1e}')

    y = one(n, x, moves=[(20000, P, 2), (60000, P, 0)])[0]; ok(same(y[:20000], plain[:20000]), 'nothing changes until it is turned on'); ok(diff(y[40000:60000], left[40000:60000]) < 1e-3, f'turned on while playing: {diff(y[40000:60000], left[40000:60000]):.1e}'); ok(diff(y[80000:], plain[80000:]) < 1e-3, f'and off again: {diff(y[80000:], plain[80000:]):.1e}')
    jump = lambda q: np.abs(np.diff(q)).max(); ok(max(jump(y[19990:23000]), jump(y[59990:63000])) < 1.2*max(jump(plain), jump(left)), 'without a click')
    b = Box(); b.load(pedal(n)); b.put(Pickup_loading=3, Stereo=1); s = b.save(); c = Box(); c.load(s); ok(c.text(P) == 'Hot humbucker' and c.save() == s, 'saved with the project'); ok(not c.load(b'broken') and c.get(P) == 3, 'refused data leaves it'); c.load(s.replace(b'pickup 3', b'pickup 99')); ok(c.get(P) == 3, 'a number past the last one becomes the last'); c.load(s.replace(b'pickup 3', b'pickup nan')); ok(c.get(P) == 0, 'and no number means off'); c.load(s); c.load(pedal(n)); ok(c.get(P) == 0, 'older projects open without loading'); c.close(); b.close()
    b = Box(); b.load(pedal(n)); b.put(Pickup_loading=2); b.start(); b.run(np.zeros(9600, np.float32)); ok(diff(b.run(x)[0], left) < 1e-9, 'turned on while nothing plays'); b.stop(); b.start(96000); b.run(np.zeros(19200, np.float32)); ok(diff(b.run(x)[0], one(n, x, guitar=2, rate=96000)[0]) < 1e-9, 'and still on after the sample rate changes'); b.close()

def guitar():
    """The guitar's own volume and tone behind its pickup: against the test program, turned while playing, and what the project keeps."""
    sys.path.insert(0, str(HERE)); from check import play, feed, SPANS, GUITARS
    ok = lambda y, t: print('ok ' if y else 'BAD', t); x = (feed(SPANS['second chord'])[:96000]/5).astype(np.float32); z = (.6*x[::-1]).astype(np.float32); same = np.array_equal; V, T = 'Guitar volume', 'Guitar tone'; names = list(GUITARS)
    def one(n, left, right=None, at=(1, 1), guitar=2, two=0, moves=(), block=512, **k): b = Box(); assert b.load(pedal(n)); b.put(Stereo=two, Pickup_loading=guitar, Guitar_volume=at[0], Guitar_tone=at[1], **k); b.start(); b.run(np.zeros(9600, np.float32), right=np.zeros(9600)); y = b.run(left, block, moves, right); b.close(); return y
    b = Box(); b.load(pedal('Kewpie Fuzz')); q = [b.names()[n] for n in (V, T)]; ok(all((i.min, i.max, i.default, i.flags) == (0, 1, 1, 32) for i in q) and b.get(V) == b.get(T) == 1, 'both go from 0 to 1, are automatable and full up at first'); v = dbl(); ok(b.text(V, .7) == '70 %' and all(b.params.parse(b.p, i.id, b'35', C.byref(v)) and abs(v.value-.35) < 1e-12 for i in q), 'shown and typed in percent'); b.close()
    for n, k, at in (('Kewpie Fuzz', 1, (.8, 1)), ('Kewpie Fuzz', 2, (.5, 0)), ('Fuzz Face', 3, (.6, .3)), ('5E3', 1, (0, .5)), ('TS9', 2, (.7, .2))):
        y = one(n, x, at=at, guitar=k)[0]; ref, s = play(where(n)/'pedal.txt', np.concatenate([np.zeros(9600), x.astype(float)*5]), 'host guitar', extra=['pickup='+':'.join(map(repr, (*GUITARS[names[k-1]], *at)))]); late = s['latency']; r = ref[9600:][:len(x)-late]/top(n); e = np.abs(y[late:]-r).max()
        ok(e < 1e-5*max(1, np.abs(r).max()) and not s['stuck'], f'{n}, {names[k-1]}, volume {at[0]:.0%}, tone {at[1]:.0%}: at most {e:.1e} from the test program, whose peak is {np.abs(r).max():.2g}')
    n = 'Kewpie Fuzz'; full = one(n, x)[0]; down = one(n, x, at=(.6, .3))[0]; off = one(n, x, guitar=0)[0]; ok(same(one(n, x, at=(.6, .3), guitar=0)[0], off), 'without a pickup in front they change nothing')
    both = one(n, x, z, (.6, .3), two=1); e = max(diff(both[0], down), diff(both[1], one(n, z, at=(.6, .3))[0])); ok(e < 1e-9, f'in stereo they turn on both sides: {e:.1e}')
    m = [(20000, V, .6), (20000, T, .3), (60000, V, 1), (60000, T, 1)]; y = one(n, x, moves=m)[0]; ok(same(y[:20000], full[:20000]) and diff(y[40000:60000], down[40000:60000]) < 1e-3 and diff(y[80000:], full[80000:]) < 1e-3, f'turned down and up again while playing: {diff(y[40000:60000], down[40000:60000]):.1e} and {diff(y[80000:], full[80000:]):.1e}')
    jump = lambda q: np.abs(np.diff(q)).max(); ok(jump(y) < 1.2*max(jump(full), jump(down)), 'without a click'); e = diff(one(n, x, moves=m, block=480)[0], y); ok(e < 1e-3, f'the same in blocks of 480: {e:.1e}')
    s = 'FZ-2'; y = one(s, x, moves=[(10000, V, .6), (10000, T, .3), (30000, 'Mode', 0)], Mode=1)[0]; r = one(s, x, at=(.6, .3), Mode=0)[0]; ok(diff(y[-40000:], r[-40000:]) < 1e-3, f'a switch flipped after that keeps them: {diff(y[-40000:], r[-40000:]):.1e}'); y = one(n, x, guitar=0, moves=[(10000, V, .6), (10000, T, .3), (20000, 'Pickup loading', 2)])[0]; ok(diff(y[40000:], down[40000:]) < 1e-3, f'and so does a pickup chosen after that: {diff(y[40000:], down[40000:]):.1e}')
    b = Box(); b.load(pedal(n)); b.put(Pickup_loading=2, Guitar_volume=.6, Guitar_tone=.3); s = b.save(); c = Box(); c.load(s); ok((c.get(V), c.get(T)) == (.6, .3) and c.save() == s, 'saved with the project'); c.start(); c.run(np.zeros(9600, np.float32)); ok(diff(c.run(x)[0], down) < 1e-9, 'and heard when it is opened again'); c.stop(); ok(not c.load(b'broken') and (c.get(V), c.get(T)) == (.6, .3), 'refused data leaves them')
    line = lambda a, t: re.sub(rb'\n'+a+rb' [^\n]*', b'\n'+a+b' '+t, s, count=1); c.load(line(b'volume', b'7')); ok(c.get(V) == 1, 'a number past the end becomes the end'); c.load(line(b'tone', b'nan')); ok(c.get(T) == 1, 'and no number means full up'); c.load(s); c.load(pedal(n)); ok(c.get(V) == c.get(T) == 1, 'older projects open with both full up'); c.close(); b.close()

def live():
    """The guitar that impedance/ measures: the line from that program, what the plugin makes of it, and the filter against the tones."""
    sys.path.insert(0, str(HERE)); sys.path.append(str(HERE/'impedance')); from check import play, feed, SPANS, MEASURED, LOAD; import link
    ok = lambda y, t: print('ok ' if y else 'BAD', t); same = np.array_equal; P = 'Pickup loading'; SR = 48000; x = (feed(SPANS['second chord'])[:96000]/5).astype(np.float32); z = (.6*x[::-1]).astype(np.float32); none = np.zeros(480, np.float32); db = lambda y: 20*np.log10(np.abs(y).max()+1e-12); jump = lambda q: np.abs(np.diff(q)).max()
    rich = MEASURED[4:] or (0, 0, 1e4); numbers = dict(zip(link.NUMBERS, (*MEASURED[:4], *rich, *LOAD))); line = link.Link(LINK)
    def rest(b, seconds=.35):                                             # the line lives by the clock on the wall, and nothing else here does
        t = time.monotonic()
        while time.monotonic()-t < seconds: b.run(none, right=none); time.sleep(.01)
    def box(n, two=0, guitar=2, rate=SR, **k): b = Box(); assert b.load(pedal(n)); b.put(Stereo=two, Pickup_loading=guitar, **k); b.start(rate); rest(b); return b
    def one(n, left, right=None, moves=(), block=512, **k): b = box(n, **k); y = b.run(left, block, moves, right); b.close(); return y
    n = 'Kewpie Fuzz'; plain, bare = one(n, x)[0], one(n, x, guitar=0)[0]
    line.tell(link.PLAYING, **numbers, volume=1, tone=1); ok(diff(one(n, x, guitar=0)[0], bare) < 1e-12, 'with Pickup loading off the measured guitar changes nothing')
    dry = one(n, x, Bypass=1)[0][31:]; print(f'    the filter alone changes this chord by {diff(dry, x[:-31]):.1e}')
    for q in (n, 'Fuzz Face', '5E3', 'TS9'):
        for at in ((1, 1), (.6, .3)):
            line.tell(link.PLAYING, volume=at[0], tone=at[1]); y = one(q, x)[0]; u = one(q, np.append(x, np.zeros(31, np.float32)), Bypass=1)[0][31:]
            r, s = play(where(q)/'pedal.txt', np.concatenate([np.zeros(9600), u.astype(float)*5]), 'host live', extra=['pickup='+':'.join(map(repr, (*MEASURED[:4], *at))), 'live='+':'.join(map(repr, (*rich, *LOAD)))]); late = s['latency']; r = r[9600:][:len(x)-late]/top(q); e = diff(y[late:], r); ok(e < 1e-6 and not s['stuck'], f'{q}, volume {at[0]:.0%}, tone {at[1]:.0%}: differs from the test program by {e:.1e}')
    down = one(n, x)[0]; line.tell(link.PLAYING, volume=1, tone=1); up = one(n, x)[0]; ok(diff(up, down) > .01, f'volume and tone matter: {diff(up, down):.1e}')
    both = one(n, x, z, two=1); e = max(diff(both[0], up), diff(both[1], one(n, z)[0])); ok(e < 1e-9, f'in stereo both sides have the guitar: {e:.1e}')

    b = box(n); y = [b.run(x[:20000])[0]]; line.tell(link.PLAYING, volume=.6, tone=.3); y = np.concatenate([*y, b.run(x[20000:60000])[0]]); line.tell(link.PLAYING, volume=1, tone=1); y = np.concatenate([y, b.run(x[60000:])[0]]); b.close(); e = diff(y[40000:60000], down[40000:60000]), diff(y[80000:], up[80000:]); ok(diff(y[:20000], up[:20000]) < 1e-12 and max(e) < 1e-2 and jump(y) < 1.2*max(jump(up), jump(down)), f'the real knobs turned while playing: {e[0]:.1e}, and back up: {e[1]:.1e}, without a click')
    tones = sum(a*np.sin(2*np.pi*f*np.arange(SR+len(x))/SR+f) for f, a in ((21.875, .0065), (34.375, .0065), (17000, .01), (19500, .01), (21500, .01)))/5; left = one(n, tones, Bypass=1)[0][SR:]; ok(db(left) < -90, f'the tones, {db(tones):.0f} dB, come out at {db(left):.0f} dB'); lead = lambda q, more, **k: one(n, np.concatenate([np.zeros(SR), q])+more, **k)[0][SR:]   # the tones are there before the first note
    e, bad = diff(lead(x, tones), lead(x, 0)), diff(lead(x, tones, guitar=0), lead(x, 0, guitar=0)); ok(e < 1e-3 < bad, f'tones under the chord change the fuzz by {e:.1e}, unfiltered by {bad:.1e}')
    y = one(n, tones, Input_gate=2)[0]; ok(db(y[SR:]) < -100, f'a gate at -70 dB closes in spite of them: {db(y[SR:]):.0f} dB')
    after = np.concatenate([np.zeros(SR), x]).astype(np.float32); clean = one(n, np.append(after, np.zeros(31, np.float32)), Bypass=1)[0][31:].astype(np.float32)   # what the filter leaves of the chord
    line.tell(link.NOTHING)                                               # from here to the next line.tell nobody measures: a recording that still has the tones is played back or rendered
    def later(q, off=1, guitar=1): b = Box(); assert b.load(pedal(n)); b.put(Pickup_loading=guitar); b.render.set(b.p, off); b.start(SR); y = b.run(q)[0]; b.close(); return y
    both_ = (after+tones).astype(np.float32); dry = later(clean)
    for off in (1, 0): e = diff(later(both_, off)[SR:], dry[SR:]); ok(e < 1e-3, f'a recording with the tones, {"rendered" if off else "played back"} without the program: they change the fuzz by {e:.1e}')
    q = tones.astype(np.float32); y, u = later(q)[3*SR//2:], later(q, guitar=0)[3*SR//2:]; ok(db(y) < db(u)-40, f'alone they are down to {db(y):.0f} dB after 1.5 seconds, unfiltered {db(u):.0f} dB')
    for q, what in ((after, 'a chord'), (np.random.default_rng(1).normal(0, .01, 4*SR).astype(np.float32), 'noise')): b = Box(); assert b.load(pedal(n)); b.put(Pickup_loading=1, Bypass=1); b.render.set(b.p, 1); b.start(SR); y = b.run(q)[0]; b.close(); ok(same(y[31:], q[:-31]), f'{what} without the tones is not filtered')
    line.tell(link.PLAYING)
    for rate in (44100, 96000): b = box(n, rate=rate); t = np.arange(2*rate)/rate; f = (17000, 19500, 21500) if rate < 88000 else (21000, 27000, 33000); b.put(Bypass=1); y = b.run(sum(.002*np.sin(2*np.pi*q*t) for q in (21.875, 34.375, *f)))[0][rate:]; b.close(); ok(db(y) < -90, f'at {rate} Hz they come out at {db(y):.0f} dB')

    for off in (0, 1):
        b = box(n, Bypass=off); a = b.run(x)[0]; line.tell(link.SWEEPING); y = b.run(x)[0]; line.tell(link.PLAYING); c = b.run(x)[0]; b.close(); first = np.flatnonzero(np.abs(c) > 1e-6)[0]/SR; ok(same(y[600:], 0*y[600:]) and .4 < first < .6 and jump(np.concatenate([a, y, c])) < 1.2*jump(a), f'silent during a sweep{" even when bypassed" if off else ""}, and again there {first:.2f} s after it, without a click')
    b = box(n); line.tell(link.PLAYING, henry=2.5); rest(b); y = b.run(x)[0]; b.close(); r = one(n, x)[0]; ok(diff(y, r) < 1e-6 and diff(y, up) > 1e-3, f'another guitar measured: {diff(y, r):.1e}, from the first one {diff(y, up):.1e}'); line.tell(link.PLAYING, **numbers)
    b = box(n); s = b.save(); c = box(n, guitar=0); c.put(Pickup_loading=2); ok(s == c.save(), 'nothing of it is saved with the project'); c.close()
    b.stop(); b.render.set(b.p, 1); b.start(); rest(b); ok(diff(b.run(x)[0], plain) < 1e-9, 'an offline render leaves it out'); b.stop(); b.render.set(b.p, 0); b.start(); rest(b, 2.5); e = diff(b.run(x)[0], up); ok(e < 1e-6, f'and afterwards it is back: {e:.1e}')
    b.render.set(b.p, 1); y = b.run(x)[0]; ok(diff(y[48000:], plain[48000:]) < 1e-3 and jump(y) < 1.2*max(jump(plain), jump(up)), f'the same when the host does not stop in between: {diff(y[48000:], plain[48000:]):.1e}'); b.close()
    for what, v in (('henry', float('nan')), ('farads', -1.), ('pots', 0.), ('volume', 7.), ('version', 5), ('mode', 9), ('serial', 0)):
        good = getattr(line.block, what); setattr(line.block, what, v); ok(diff(one(n, x)[0], plain) < 1e-9, f'{what} {v} is not believed'); setattr(line.block, what, good)
    line.block.turn += 1; ok(diff(one(n, x)[0], plain) < 1e-9, 'numbers that are being written for ever are not used either'); line.block.turn += 1
    b = box(n); line.over.set(); line.heart.join(); rest(b, 1.5); y = b.run(x)[0]; ok(diff(y, plain) < 1e-9, f'a program that died is noticed, then the chosen pickup is back: {diff(y, plain):.1e}'); b.close(); ok(diff(one(n, x)[0], plain) < 1e-9, 'and what it left behind is not taken for a guitar')
    line = link.Link(LINK); b = box(n); line.tell(link.PLAYING); rest(b); y = [b.run(x[:48000])[0]]; line.close(); y = np.concatenate([*y, b.run(x[48000:])[0]]); ok(diff(y[:48000], up[:48000]) < 1e-9 and diff(y[80000:], plain[80000:]) < 1e-2 and jump(y) < 1.2*max(jump(up), jump(plain)), f'closed while playing: over to the chosen pickup without a click, {diff(y[80000:], plain[80000:]):.1e}')
    b.run(x); a = b.took/2; line = link.Link(LINK); line.tell(link.PLAYING); rest(b); b.run(x); c = b.took/2; line.tell(link.PLAYING); b.run(x, 64); print(f'    share of one core: {a:.1%} with a pickup from the list, {c:.1%} with the measured guitar'); b.close()

    CHOICES.parent.mkdir(parents=True, exist_ok=True); CHOICES.write_text('guitar 1\n'); b, send, shot, (w, h), end = window('Kewpie Fuzz'); CHOICES.unlink(); s = h/726; W_ = w/s; at = {'Volume': ((W_-150)*s, 687*s), 'Pickup': (108*s, 687*s)}; b.start(SR); say = lambda **k: (line.tell(k.pop('mode', link.PLAYING), **k), rest(b), send(0x113)); hover = lambda q: send(0x200, *at[q])
    say(volume=.6, tone=.3); hover('Pickup'); shot('window-live-off'); b.put(Pickup_loading=2); rest(b); hover('Volume'); send(0x113); shot('window-live'); v = b.get('Guitar volume'); send(0x201, *at['Volume'], 1); send(0x200, at['Volume'][0], at['Volume'][1]+60*s, 1); send(0x202, at['Volume'][0], at['Volume'][1]+60*s); ok(b.get('Guitar volume') == v == 1, 'the window shows the real knobs, and a hand cannot turn them there')
    send(0x200, 5*s, 300*s); say(mode=link.SWEEPING); shot('window-live-sweep'); say(mode=link.NOTHING); shot('window-live-over'); end(); CHOICES.write_text('guitar 0\n'); b, send, shot, _, end = window('Kewpie Fuzz'); CHOICES.unlink(); b.start(SR); b.put(Pickup_loading=2); say(); shot('window-live-plain'); end(); line.close()

def gate():
    """The noise gate: what it lets through and what not, and what the project keeps."""
    ok = lambda y, t: print('ok ' if y else 'BAD', t); same = np.array_equal; G = 'Input gate'; names = ['Off', '-80 dB', '-70 dB', '-60 dB', '-50 dB', '-40 dB']; SR = 48000; rng = np.random.default_rng(1)
    def one(n, left, right=None, level=0, two=0, moves=(), **k): b = Box(); assert b.load(pedal(n)); b.put(Input_gate=level, Stereo=two, **k); b.start(); y = b.run(left, 512, moves, right); b.close(); return y
    t = np.arange(4*SR)/SR; hiss = 10**(-72/20)*rng.uniform(-1, 1, len(t)); note = np.where((t > 1) & (t < 2), .2*np.sin(2*np.pi*196*t)*np.exp(-2*(t-1)), 0); x = note+hiss; db = lambda y: 20*np.log10(np.abs(y).max()+1e-12); part = lambda y, a, b: y[int(a*SR)+31:int(b*SR)+31]
    b = Box(); b.load(pedal('FZ-2')); ok([b.text(G, k) for k in range(6)] == names and b.get(G) == 0, f'the choices are {names}, off at first'); q = b.names()[G]; ok((q.min, q.max, q.flags) == (0, 5, 33), 'six steps, automatable'); v = dbl(); ok(all(b.params.parse(b.p, q.id, s.encode(), C.byref(v)) and v.value == k for k, n in enumerate(names) for s in (n, n.removesuffix(' dB'))) and not b.params.parse(b.p, q.id, b'-65', C.byref(v)), 'typed by name'); b.close()
    for n in ('FZ-2', 'JCM800 Preamp'):
        plain, y, clean = one(n, x)[0], one(n, x, level=3)[0], one(n, note)[0]; w = lambda q: [db(part(q, a, b)) for a, b in ((.5, .999), (1, 2), (2.6, 4))]; a, g = w(plain), w(y)
        ok(g[0] < a[0]-60 and g[2] < a[2]-20 and abs(g[1]-a[1]) < .1, f'{n}, hiss at -72 dB, a note, hiss, gate at -60 dB: {g[0]:.0f}, {g[1]:.0f}, {g[2]:.0f} dB out, without the gate {a[0]:.0f}, {a[1]:.0f}, {a[2]:.0f}'); e = diff(part(y, 1.01, 2), part(plain, 1.01, 2)); ok(e < 1e-3, f'the note itself changes by {e:.1e}')
        z = one(n, x, level=1)[0]; e = diff(part(z, .1, 4), part(plain, .1, 4)); ok(e < 1e-3, f'hiss above a gate at -80 dB goes through: {e:.1e}')
    n = 'PT2399 Echo'; u = np.where(t < 1.3, note, 0); y, plain = one(n, u, level=3, Time=.8)[0], one(n, u, Time=.8)[0]; e = diff(part(y, 1.5, 4), part(plain, 1.5, 4)); ok(e < .01 and db(part(plain, 1.5, 4)) > -60, f'an echo rings out after the gate has closed: {db(part(y, 1.5, 4)):.0f} dB, differs by {e:.1e}')
    n = 'Centaur'; low = .3*np.sin(2*np.pi*41.2*t)*np.exp(-2.2*t); y, plain = one(n, low, level=4, Gain=0)[0], one(n, low, Gain=0)[0]; r = np.array([np.abs(part(y, a, a+.03)).max()/np.abs(part(plain, a, a+.03)).max() for a in np.arange(.1, 3.9, .03)]); shut = np.flatnonzero((r[:-1] > .5) & (r[1:] <= .5)); ok(len(shut) == 1 and r[:shut[0]-4].min() > .95, f'a low E of a bass dying away: open until {.1+.03*shut[0]:.2f} s, then shut once, without chatter')
    jump = lambda q: np.abs(np.diff(q)).max(); y = one(n, low+hiss, level=0, moves=[(40000, G, 5), (150000, G, 0)])[0]; plain = one(n, low+hiss)[0]; ok(same(y[:40000], plain[:40000]) and jump(y) < 1.2*jump(plain), 'turned on and off while it plays, without a click')
    y = one('FZ-2', x, hiss, 3, 1); ok(db(part(y[0], 1, 2)) > -35 and db(part(y[1], .5, 4)) < -60, f'in stereo each side has a gate of its own: {db(part(y[0], 1, 2)):.0f} and {db(part(y[1], .5, 4)):.0f} dB'); y = one('FZ-2', x, level=5, Bypass=1)[0]; ok(same(y[31:], x.astype(np.float32)[:-31]), 'bypassed: the dry signal, not gated')
    b = Box(); b.load(pedal('FZ-2')); b.put(Input_gate=3); s = b.save(); c = Box(); c.load(s); ok(c.text(G) == '-60 dB' and c.save() == s, 'saved with the project'); ok(not c.load(b'broken') and c.get(G) == 3, 'refused data leaves it'); c.load(s.replace(b'\ngate 3', b'\ngate 99')); ok(c.get(G) == 5, 'a number past the last one becomes the last'); c.load(s.replace(b'\ngate 3', b'\ngate nan')); ok(c.get(G) == 0, 'and no number means off'); c.load(s); c.load(pedal('FZ-2')); ok(c.get(G) == 0, 'older projects open without it'); c.close(); b.close()

def state():
    ok = lambda y, t: print('ok ' if y else 'BAD', t); file = lambda s: re.search(rb'\nfile (.*)\n', s)[1].decode()
    b = Box(); q = Info(); ids = [b.params.info(b.p, i, C.byref(q)) and q.id for i in range(b.params.count(b.p))]; expected = [0, 1, 2, *range(10, 26), 3, 4, 5, 6, 7, *range(26, 42), 8, 100, 101, 102, 103, *range(110, 142), 200, 201, 202, 203, *range(210, 242), 9, 42, 104, 204]; ok(ids == expected, 'every parameter is in its old place, the newest last')
    ok(len(b.names()) > 3, f'opens with the first pedal in the folder: {list(b.names())}, delay {b.latency.get(b.p)}')
    b.load(pedal('FZ-2')); ok(b.names().keys() >= {'Bypass', 'Level', 'Gain', 'Bass', 'Treble', 'Balance', 'Mode'}, f'FZ-2 put on: {list(b.names())}')
    print('   ', {q: b.text(q) for q in b.names()}); b.put(Gain=.33, Mode=.5, Bypass=1, Input_trim=-3.5); s = b.save(); c = Box(); ok(c.load(s) and c.save() == s, f'saved and loaded: the same {len(s)} bytes'); ok(c.text('Mode') == 'Fuzz II' and abs(c.get('Gain')-.33) < 1e-12 and c.get('Bypass') == 1, 'knobs come back')
    x = dbl(); ok(c.params.parse(c.p, c.names()['Mode'].id, b'fuzz i', C.byref(x)) and x.value == 0, 'typed switch position'); ok(c.params.parse(c.p, c.names()['Bass'].id, b'25 %', C.byref(x)) and x.value == .25, 'typed knob value')
    gone = s.replace(b'file Fuzzes/FZ-2\n', b'file Nowhere\n'); ok(s != gone and c.load(gone) and 'Gain' in c.names() and file(c.save()) == '', 'plays from the project when the file is gone')
    for name, to in (('FZ-2', 'Fuzzes/FZ-2'), ('Distortions/FZ-2', 'Fuzzes/FZ-2'), ('Gone/FZ-2', 'Fuzzes/FZ-2'), ('Fuzz Face', 'Fuzzes/Fuzz Face'), ('Fuzzes', ''), ('..\\..', ''), ('../pedals/Fuzzes/FZ-2', ''), ('../FZ-2', ''), ('Fuzzes/..', ''), ('/', ''), ('', '')):
        ok(c.load(s.replace(b'file Fuzzes/FZ-2\n', f'file {name}\n'.encode())) and file(c.save()) == to, f'saved as "{name}": '+(f'found in {to}' if to else 'ignored, plays from the project'))
    for label, d in (('empty', b''), ('other data', b'hello'), ('cut short', s[:60]), ('broken pedal', s[:s.index(b'text\n')+5]+b'.pedal X\nR1 a b\n')): ok(not c.load(d) and c.get('Gain') == b.get('Gain'), f'{label} is refused and the pedal stays')
    c.start(); c.run(np.zeros(2000, np.float32)); c.close(); b.close()

def multi():
    """Multi-slot chaining (2 and 3 models): bit-exact pipelining vs offline, accuracy vs separate plugins, per-slot bypass/stereo/trim, state save/load, speedup, and UI shots."""
    ok = lambda y, t: print('ok ' if y else 'BAD', t); same = np.array_equal; SR = 48000
    raw = np.fromfile(OUT/'bench.in', np.float64) if (OUT/'bench.in').exists() else np.sin(2*np.pi*220*np.arange(96000)/SR)
    raw = (raw / max(np.abs(raw).max(), 1e-9) * 0.15).astype(np.float32)
    x = raw[:48000]; z = (np.roll(raw, 17)[:48000] * 0.92).astype(np.float32)
    CHOICES.unlink(missing_ok=True)

    # 1. 2-slot state, params, latency, bit-exact pipelined vs offline, accuracy vs 2 separate plugins
    d2 = chain('Muff-TS R4', 'Rockerverb 50', stereo=(1, 1))
    b = Box(); ok(b.load(d2), '2-slot PEDALBOX 2 state loads')
    names2 = b.names()
    ok('1: Bypass' in names2 and '2: Bypass' in names2 and 'Plugin bypass' in names2 and '1: Stereo' in names2 and '2: Stereo' in names2 and '1: Input trim' in names2 and '2: Output trim' in names2, f'2-slot prefixed parameter names exposed ({len(names2)} visible)')
    ok(not (names2['1: Bypass'].flags & 16) and bool(names2['Plugin bypass'].flags & 16), 'CLAP_PARAM_IS_BYPASS is on Plugin bypass, NOT Slot 1 Bypass')
    s2 = b.save(); c = Box(); ok(c.load(s2) and c.save() == s2, f'2-slot PEDALBOX 2 round-trips byte-exact ({len(s2)} bytes)')
    ok(not c.load(b'PEDALBOX 2\nbroken') and c.save() == s2, 'broken PEDALBOX 2 refused and chain stays')
    c.close()

    b.start(SR, 128)
    late2 = b.latency.get(b.p)
    ok(late2 == 63, f'2-slot pipelined latency is {late2} samples (expected 63)')
    y_rt = b.run(x, 128, right=z)
    b.close()
    bo = Box(); assert bo.load(d2); bo.render.set(bo.p, 1); bo.start(SR, 128)
    y_off = bo.run(x, 128, right=z)
    bo.close()
    diff_rt_off = float(np.abs(y_rt - y_off).max())
    ok(diff_rt_off == 0.0, f'2-slot real-time pipelined matches offline sequential bit-for-bit: max_diff={diff_rt_off:.1e}')

    # Reference: two separate 1-slot plugins (latency 31 + 31 = 62)
    p1 = Box(); assert p1.load(pedal('Muff-TS R4')); p1.put(Stereo=1); p1.start(SR, 128); mid = p1.run(x, 128, right=z); p1.close()
    p2 = Box(); assert p2.load(pedal('Rockerverb 50')); p2.put(Stereo=1); p2.start(SR, 128); ref2 = p2.run(mid[0], 128, right=mid[1]); p2.close()
    e2L = diff(y_rt[0][1000:], ref2[0][999:-1]); e2R = diff(y_rt[1][1000:], ref2[1][999:-1])
    ok(max(e2L, e2R) < 1e-6, f'2-slot Muff-TS R4 -> Rockerverb 50 vs 2 separate plugins: ESR L={e2L:.1e}, R={e2R:.1e}')

    # 2. Per-slot bypass (Slot 1 bypassed -> Slot 2 solo; Slot 2 bypassed -> Slot 1 solo; both bypassed -> dry)
    b = Box(); assert b.load(chain('Muff-TS R4', 'Rockerverb 50', stereo=(1, 1), bypass=(1, 0))); b.start(SR, 128); y_b1 = b.run(x, 128, right=z); b.close()
    p2s = Box(); assert p2s.load(pedal('Rockerverb 50')); p2s.put(Stereo=1); p2s.start(SR, 128); r2s = p2s.run(x, 128, right=z); p2s.close()
    ok(diff(y_b1[0][1000:], r2s[0][968:-32]) < 1e-7, f'Slot 1 bypassed matches Slot 2 solo: ESR={diff(y_b1[0][1000:], r2s[0][968:-32]):.1e}')

    b = Box(); assert b.load(chain('Muff-TS R4', 'Rockerverb 50', stereo=(1, 1), bypass=(0, 1))); b.start(SR, 128); y_b2 = b.run(x, 128, right=z); b.close()
    ok(diff(y_b2[0][1000:], mid[0][968:-32]) < 1e-7, f'Slot 2 bypassed matches Slot 1 solo: ESR={diff(y_b2[0][1000:], mid[0][968:-32]):.1e}')

    b = Box(); assert b.load(chain('Muff-TS R4', 'Rockerverb 50', stereo=(1, 1), bypass=(1, 1))); b.start(SR, 128); y_both = b.run(x, 128, right=z); b.close()
    ok(diff(y_both[0][1000:], x[1000-63:-63]) < 1e-5 and diff(y_both[1][1000:], z[1000-63:-63]) < 1e-5, f'both slots bypassed passes dry stereo at exact 63-sample delay: ESR={diff(y_both[0][1000:], x[1000-63:-63]):.1e}')

    b = Box(); assert b.load(chain('Muff-TS R4', 'Rockerverb 50', stereo=(1, 1))); b.put(Plugin_bypass=1); b.start(SR, 128); y_mb = b.run(x, 128, right=z); b.close()
    ok(same(y_mb[0][63:], x[:-63]) and same(y_mb[1][63:], z[:-63]), 'Plugin bypass passes untouched dry stereo at exact 63-sample delay')

    # 3. Mono -> Stereo (Muff-TS R4 mono -> JC-120 stereo)
    b = Box(); assert b.load(chain('Muff-TS R4', 'JC-120', stereo=(0, 1))); b.start(SR, 128); y_ms = b.run(x, 128, right=z); b.close()
    p1 = Box(); assert p1.load(pedal('Muff-TS R4')); p1.put(Stereo=0); p1.start(SR, 128); m1 = p1.run(x, 128, right=z); p1.close()
    p2 = Box(); assert p2.load(pedal('JC-120')); p2.put(Stereo=1); p2.start(SR, 128); r_ms = p2.run(m1[0], 128, right=m1[1]); p2.close()
    ems = max(diff(y_ms[0][1000:], r_ms[0][999:-1]), diff(y_ms[1][1000:], r_ms[1][999:-1]))
    ok(ems < 1e-5 and not same(y_ms[0], y_ms[1]), f'Mono->Stereo Muff-TS R4 -> JC-120 matches 2 plugins: ESR={ems:.1e}')

    # 4. 3-slot chain (TS9 -> Uni-Vibe -> Rockerverb 50): latency 95, bit-exact RT vs offline, accuracy vs 3 plugins
    d3 = chain('TS9', 'Uni-Vibe', 'Rockerverb 50', stereo=(1, 1, 1))
    b = Box(); assert b.load(d3); b.start(SR, 128)
    late3 = b.latency.get(b.p); ok(late3 == 95, f'3-slot pipelined latency is {late3} samples (expected 95)')
    y3_rt = b.run(x, 128, right=z)
    ok(b.load(pedal('FZ-2')) and b.again >= 1, 'loading PEDALBOX 1 while active requests host restart for latency change')
    b.stop(); b.start(SR, 128)
    ok(b.latency.get(b.p) == 31 and 'Gain' in b.names(), f'after restart, collapses cleanly back to 1 slot (delay {b.latency.get(b.p)})')
    b.close()
    bo3 = Box(); assert bo3.load(d3); bo3.render.set(bo3.p, 1); bo3.start(SR, 128); y3_off = bo3.run(x, 128, right=z); bo3.close()
    ok(float(np.abs(y3_rt - y3_off).max()) == 0.0, f'3-slot RT pipelined matches offline bit-for-bit: max_diff={float(np.abs(y3_rt - y3_off).max()):.1e}')
    q1 = Box(); assert q1.load(pedal('TS9')); q1.put(Stereo=1); q1.start(SR, 128); a1 = q1.run(x, 128, right=z); q1.close()
    q2 = Box(); assert q2.load(pedal('Uni-Vibe')); q2.put(Stereo=1); q2.start(SR, 128); a2 = q2.run(a1[0], 128, right=a1[1]); q2.close()
    q3 = Box(); assert q3.load(pedal('Rockerverb 50')); q3.put(Stereo=1); q3.start(SR, 128); r3 = q3.run(a2[0], 128, right=a2[1]); q3.close()
    e3 = max(diff(y3_rt[0][1000:], r3[0][998:-2]), diff(y3_rt[1][1000:], r3[1][998:-2]))
    ok(e3 < 1e-5, f'3-slot TS9 -> Uni-Vibe -> Rockerverb 50 vs 3 separate plugins: ESR={e3:.1e}')

    # 5. Global 2x in 2-slot mode
    b = Box(); assert b.load(chain('TS9', 'Rockerverb 50', stereo=(1, 1), twice=1)); b.start(SR, 128); y2x = b.run(x[:16000], 128, right=z[:16000]); b.close()
    ok(np.isfinite(y2x).all() and np.abs(y2x).max() > 0.01, f'2-slot with global 2x plays cleanly (peak={np.abs(y2x).max():.2f})')

    # 6. Multi-core off fallback (31-sample latency)
    CHOICES.parent.mkdir(parents=True, exist_ok=True); CHOICES.write_text('guitar 0\nmulticore 0\n')
    b = Box(); assert b.load(d2); b.start(SR, 128); late_nomc = b.latency.get(b.p); y_nomc = b.run(x[:16000], 128, right=z[:16000]); b.close()
    CHOICES.unlink(missing_ok=True)
    ok(late_nomc == 31 and diff(y_nomc[0][1000:], y_rt[0][1032:16000+32][:15000]) < 1e-7, f'Multi-core off falls back to 31-sample single-core chunked (delay={late_nomc})')

    # 7. Speedup check: Uni-Vibe -> Mark IIC+ (stereo, 128-sample blocks, 2.0s)
    x2 = raw[:96000]; z2 = (np.roll(raw, 17)[:96000] * 0.92).astype(np.float32)
    sA = Box(); assert sA.load(pedal('Uni-Vibe')); sA.put(Stereo=1); sA.start(SR, 128); sA.run(x2[:4096], 128, right=z2[:4096]); mA = sA.run(x2, 128, right=z2); tA = sA.took; sA.close()
    sB = Box(); assert sB.load(pedal('Mark IIC+')); sB.put(Stereo=1); sB.start(SR, 128); sB.run(mA[0][:4096], 128, right=mA[1][:4096]); sB.run(mA[0], 128, right=mA[1]); tB = sB.took; sB.close()
    mAB = Box(); assert mAB.load(chain('Uni-Vibe', 'Mark IIC+', stereo=(1, 1))); mAB.start(SR, 128); mAB.run(x2[:4096], 128, right=z2[:4096]); mAB.run(x2, 128, right=z2); tM = mAB.took; mAB.close()
    sep_load = 100*(tA+tB)/(len(x2)/SR); pipe_load = 100*tM/(len(x2)/SR)
    ok(pipe_load < sep_load * 0.85, f'Uni-Vibe -> Mark IIC+ stereo load: {sep_load:.1f}% (2 plugins) -> {pipe_load:.1f}% (1 pipelined plugin, {sep_load/pipe_load:.2f}x faster)')

    # 8. Visual shots of 1-slot, 2-slot, and 3-slot windows (sized cleanly to each chain's active model)
    def shot_state(data, name):
        b, send, shot, _, end = window('FZ-2')
        if data is not None:
            assert b.load(data); send(0x113)
            if b.resized:
                w, h = b.resized; b.gui.set_size(b.p, w, h)
        shot(name); end()
    shot_state(None, 'window-1slot')
    shot_state(chain('Muff-TS R4', 'Rockerverb 50', stereo=(1, 1), selected=1), 'window-2slot')
    shot_state(chain('TS9', 'Uni-Vibe', 'Rockerverb 50', stereo=(1, 1, 1), bypass=(0, 1, 0), selected=0), 'window-3slot')

def voltage():
    """Per-slot supply voltage (50%-200%): against render.exe, clickless crossfade while playing, per-slot chain independence, state save/load, and UI shots."""
    import json, subprocess
    ok = lambda y, t: print('ok ' if y else 'BAD', t); SR = 48000; S = 'Supply voltage'
    raw = np.fromfile(OUT/'bench.in', np.float64) if (OUT/'bench.in').exists() else np.sin(2*np.pi*220*np.arange(96000)/SR)
    x = (raw[:48000] / max(np.abs(raw[:48000]).max(), 1e-9) * 0.2).astype(np.float32)
    def render_ref(folder, sup):
        inp, outp = OUT/'volt_in.f64', OUT/'volt_out.f64'
        np.concatenate([np.zeros(SR//5), x.astype(np.float64)*5]).tofile(inp)
        r = subprocess.run([str(OUT/'render.exe'), str(where(folder)/'pedal.txt'), str(inp), str(outp), str(SR), f'supply={sup}'], capture_output=True, text=True, check=True)
        return np.fromfile(outp, np.float64)[SR//5:], json.loads(r.stdout.strip())
    def one(n, sup=1.0, moves=(), rate=SR):
        b = Box(); assert b.load(pedal(n)); b.put(Supply_voltage=sup); b.start(rate); b.run(np.zeros(rate//5, np.float32)); y = b.run(x, 512, moves); b.close(); return y[0]
    b = Box(); b.load(pedal('Fuzz Face')); q = b.names()[S]
    ok((q.min, q.max, q.default, q.flags) == (.33, 2.0, 1.0, 32) and b.get(S) == 1.0, 'supply voltage goes 33%-200%, defaults to 100%, automatable')
    ok(b.text(S, .33) == '33 % (3.0 V)' and b.text(S, .5) == '50 % (4.5 V)' and b.text(S, 1.0) == '100 % (9.0 V)' and b.text(S, 2.0) == '200 % (18.0 V)', f'formatted with volts: {b.text(S, .33)}, {b.text(S, .5)}, {b.text(S, 1.0)}, {b.text(S, 2.0)}')
    v = dbl()
    ok(b.params.parse(b.p, q.id, b'33 %', C.byref(v)) and abs(v.value-.33) < 1e-12, 'parsed by percent')
    ok(b.params.parse(b.p, q.id, b'3 V', C.byref(v)) and abs(v.value-1/3) < 1e-12, 'parsed 3 V')
    ok(b.params.parse(b.p, q.id, b'18 V', C.byref(v)) and abs(v.value-2.0) < 1e-12, 'parsed by volts')
    b.close()
    for n in ('Fuzz Face', 'TS9', '1959 Super Lead'):
        nom = one(n, 1.0)
        for sup in (0.33, 2.0):
            y = one(n, sup)
            ref, st = render_ref(n, sup)
            e = diff(y[31:], ref[31:]/top(n))
            ok(e < 1e-9 and not st['stuck'] and diff(y, nom) > 1e-4, f'{n} at {sup:.0%}: matches render.exe ({e:.1e}), differs from 100% by {diff(y, nom):.2e}')
    # Changed while playing: settles without a loud cap-discharge thump
    nom, low, hi = one('TS9', 1.0), one('TS9', 0.33), one('TS9', 2.0)
    y = one('TS9', 1.0, moves=[(10000, S, 0.33), (28000, S, 2.0)])
    jump = lambda a: float(np.abs(np.diff(a)).max())
    ok(diff(y[20000:27000], low[20000:27000]) < 1e-3 and diff(y[38000:], hi[38000:]) < 1e-3, f'changed live while playing: {diff(y[20000:27000], low[20000:27000]):.1e}, {diff(y[38000:], hi[38000:]):.1e}')
    ok(max(jump(y[9900:15000]), jump(y[27900:33000])) < 1.5*max(jump(nom), jump(low), jump(hi)), 'no cap-discharge thump when switching 100% -> 33% -> 200%')
    # State save/load (1-slot and 2-slot)
    b = Box(); b.load(pedal('Fuzz Face')); b.put(Supply_voltage=0.33); s = b.save(); c = Box()
    ok(c.load(s) and abs(c.get(S)-0.33) < 1e-12 and c.save() == s, '1-slot voltage saved and restored byte-exact')
    c.load(pedal('Fuzz Face')); ok(c.get(S) == 1.0, 'old project without voltage opens at 100%')
    c.load(s.replace(b'voltage 0.33', b'voltage 99')); ok(c.get(S) == 2.0, 'clamped above 200%')
    c.load(s.replace(b'voltage 0.33', b'voltage 0.1')); ok(c.get(S) == 0.33, 'clamped below 33%')
    c.load(s.replace(b'voltage 0.33', b'voltage nan')); ok(c.get(S) == 1.0, 'nan falls back to 100%')
    b.close(); c.close()
    # Per-slot chain independence
    d2 = chain('TS9', '1959 Super Lead')
    b = Box(); assert b.load(d2); b.put(**{'1:_Supply_voltage': 0.33, '2:_Supply_voltage': 1.5}); s2 = b.save()
    c = Box(); ok(c.load(s2) and abs(c.get('1: Supply voltage')-0.33) < 1e-12 and abs(c.get('2: Supply voltage')-1.5) < 1e-12 and c.save() == s2, '2-slot independent supply voltages save/load byte-exact')
    b.close(); c.close()
    # UI interaction + screenshots with Supply strip enabled
    DOWN, UP, DOUBLE, MOVE = 0x201, 0x202, 0x203, 0x200
    CHOICES.parent.mkdir(parents=True, exist_ok=True); CHOICES.write_text('guitar 0\nvoltage 1\n')
    b, send, shot, (w, h), end = window('TS9'); sc = h/726; W_ = w/sc; sy = 687*sc
    send(DOWN, (W_-162)*sc, sy, 1); send(UP, (W_-162)*sc, sy); ok(abs(b.get(S)-0.33) < 1e-9, '33% preset button sets supply to 33%')
    send(DOWN, (W_-120)*sc, sy, 1); send(UP, (W_-120)*sc, sy); ok(abs(b.get(S)-0.5) < 1e-9, '50% preset button sets supply to 50%')
    send(DOWN, (W_-28)*sc, sy, 1); send(UP, (W_-28)*sc, sy); ok(abs(b.get(S)-2.0) < 1e-9, '200% preset button sets supply to 200%')
    send(DOWN, (W_-76)*sc, sy, 1); send(UP, (W_-76)*sc, sy); ok(abs(b.get(S)-1.0) < 1e-9, '100% preset button resets supply to 100%')
    send(DOWN, 70*sc, sy, 1); send(MOVE, 70*sc, sy+55*sc, 1); send(UP, 70*sc, sy+55*sc); ok(0.50 < b.get(S) < 0.65, f'dragging supply dial down: {b.text(S)}')
    send(DOUBLE, 70*sc, sy, 1); ok(abs(b.get(S)-1.0) < 1e-9, 'double-clicking supply dial resets to 100%')
    b.put(Supply_voltage=0.33); send(0x113); shot('window-voltage-pedal'); end()
    b, send, shot, (w, h), end = window('1959 Super Lead'); b.put(Supply_voltage=0.75); send(0x113); shot('window-voltage-amp'); end()
    b, send, shot, (w, h), end = window('Plate Reverb'); send(0x113); shot('window-voltage-none'); end()
    CHOICES.write_text('guitar 1\nvoltage 1\n')
    b, send, shot, (w, h), end = window('TS9'); b.put(Supply_voltage=2.0); send(0x113); shot('window-voltage-guitar'); end()
    CHOICES.unlink(missing_ok=True)

def window(folder='FZ-2', size=None, off=False, hover=None):
    from PIL import Image
    u, g = C.WinDLL('user32'), C.WinDLL('gdi32'); u.SetProcessDpiAwarenessContext.argtypes = [vp]; u.SetProcessDpiAwarenessContext(vp(-4 & (2**64-1)))
    u.CreateWindowExW.restype = u.GetDC.restype = u.FindWindowExW.restype = g.CreateCompatibleDC.restype = g.CreateCompatibleBitmap.restype = vp; u.CreateWindowExW.argtypes = [W.DWORD, W.LPCWSTR, W.LPCWSTR, W.DWORD, C.c_int, C.c_int, C.c_int, C.c_int, vp, vp, vp, vp]
    u.FindWindowExW.argtypes = [vp, vp, W.LPCWSTR, W.LPCWSTR]; u.SendMessageW.argtypes = [vp, C.c_uint, C.c_size_t, C.c_ssize_t]; u.GetDC.argtypes = [vp]; u.PrintWindow.argtypes = [vp, vp, C.c_uint]; u.DestroyWindow.argtypes = [vp]
    g.CreateCompatibleDC.argtypes = [vp]; g.CreateCompatibleBitmap.argtypes = [vp, C.c_int, C.c_int]; g.SelectObject.argtypes = [vp, vp]; g.GetDIBits.argtypes = [vp, vp, C.c_uint, C.c_uint, vp, vp, C.c_uint]
    b = Box(); assert b.load(pedal(folder)), 'pedal refused'; assert b.gui.create(b.p, b'win32', False); w, h = u32(), u32(); assert b.gui.get_size(b.p, C.byref(w), C.byref(h))
    if size: w.value, h.value = size; b.gui.adjust(b.p, C.byref(w), C.byref(h)); b.gui.set_size(b.p, w, h)
    parent = u.CreateWindowExW(0x08000080, 'Static', 'check', 0x80000000, -4000, 0, w.value, h.value, None, None, None, None); assert b.gui.set_parent(b.p, C.byref(Window(b'win32', parent))); u.ShowWindow(vp(parent), 4)   # off screen, takes no focus
    child = u.FindWindowExW(parent, None, 'PcbstuffPedalBox', None); assert child; at = lambda x, y: (int(y)&0xffff)<<16 | (int(x)&0xffff); send = lambda m, x=0, y=0, k=0: u.SendMessageW(child, m, k, at(x, y))
    u.GetClientRect.argtypes = [vp, vp]
    def shot(name):
        r = (C.c_long*4)(); u.GetClientRect(child, r); w.value, h.value = r[2], r[3]; d = g.CreateCompatibleDC(None); s = u.GetDC(child); m = g.CreateCompatibleBitmap(s, w.value, h.value); g.SelectObject(d, m); u.PrintWindow(child, d, 0); head = (C.c_int32*10)(40, w.value, -h.value, 1|32<<16, 0, 0, 0, 0, 0, 0); q = C.create_string_buffer(w.value*h.value*4); g.GetDIBits(d, m, 0, h.value, q, head, 0)
        f = OUT/f'{name}.png'; Image.frombuffer('RGB', (w.value, h.value), q.raw, 'raw', 'BGRX', 0, 1).save(f); print(f, w.value, h.value)
    return b, send, shot, (w.value, h.value), lambda: (b.gui.destroy(b.p), b.close(), u.DestroyWindow(parent))

def hands():
    """A hand in the window: drag, wheel, double click, toggle, footswitch, and what the host hears of it."""
    ok = lambda y, t: print('ok ' if y else 'BAD', t); DOWN, UP, DOUBLE, MOVE = 0x201, 0x202, 0x203, 0x200
    CHOICES.unlink(missing_ok=True); b, send, shot, (w, h), end = window(); s = h/700; W, X = w/s, w/s/2; at = {'Level': (X-106, 155), 'Gain': (X, 155), 'Mode': (X+106, 155), 'Bass': (X-106, 288), 'Treble': (X, 288), 'Balance': (X+106, 288), 'Bypass': (X, 589), 'Stereo': (W-33, 687), 'Gate': (W-90, 687), 'Double rate': (W-136, 687)}; at = {k: (x*s, y*s) for k, (x, y) in at.items()}
    def heard(): b.told.clear(); b.params.flush(b.p, None, C.byref(b.out)); return [t for t, _, _ in b.told]
    x, y = at['Treble']; send(DOWN, x, y, 1); send(MOVE, x, y-55*s, 1); send(UP, x, y-55*s); ok(abs(b.get('Treble')-.75) < .01, f"dragged Treble up: {b.text('Treble')}"); t = heard(); ok(t[0] == 7 and t[-1] == 8 and 5 in t, 'the host hears touch, value, release')
    send(DOUBLE, x, y, 1); ok(b.get('Treble') == .5, 'double click puts it back'); send(DOWN, x, y, 1); send(MOVE, x, y-55*s, 5); send(UP, x, y); ok(.52 < b.get('Treble') < .55, f"with Shift it moves finely: {b.text('Treble')}")
    m = [];
    for _ in range(3): send(DOWN, *at['Mode'], 1); send(UP, *at['Mode']); m.append(b.text('Mode'))
    ok(m == ['Fuzz II', 'Boost', 'Fuzz I'], f'clicks on the toggle: {m}'); send(DOWN, *at['Bypass'], 1); send(UP, *at['Bypass']); ok(b.get('Bypass') == 1, 'footswitch bypasses'); b.put(Level=.2, Balance=.8, Bass=.35, Mode=.5); shot('window-off'); send(DOWN, *at['Bypass'], 1); send(UP, *at['Bypass']); shot('window'); heard()
    send(MOVE, *at['Stereo']); shot('window-mono'); send(DOWN, *at['Stereo'], 1); send(UP, *at['Stereo']); ok(b.get('Stereo') == 1 and heard() == [7, 5, 8], 'the button in the corner turns stereo on, and the host hears of it'); shot('window-stereo'); b.start(); z = np.sin(np.arange(4000)/20)/9; y = b.run(z, right=.5*z); ok(not np.array_equal(y[0], y[1]), 'the sides differ'); send(DOWN, *at['Stereo'], 1); send(UP, *at['Stereo']); y = b.run(np.tile(z, 3), right=.5*np.tile(z, 3))[:, 4000:]; ok(b.get('Stereo') == 0 and np.array_equal(y[0], y[1]), 'another click while it plays: mono'); send(MOVE, *at['Gate']); b.put(Input_gate=3); shot('window-gate'); send(MOVE, X, 60*s); b.put(Pickup_loading=2); shot('window-hidden'); end()
    b, send, shot, (w, h), end = window(); b.put(Pickup_loading=0); heard(); two = at['Double rate']; send(MOVE, *two); shot('window-2x-off'); send(DOWN, *two, 1); send(UP, *two); ok(b.get('Double rate') == 1 and heard() == [7, 5, 8] and b.get('Stereo') == b.get('Input gate') == 0, 'the 2x button turns the double rate on and nothing else, and the host hears of it'); shot('window-2x-on'); send(DOWN, *two, 1); send(UP, *two); ok(b.get('Double rate') == 0, 'another click turns it off'); end()
    b, send, shot, (w, h), end = window('Muffin Factory'); s = h/700; m = 612/(111.7+6.7); place = lambda x, y: ((w/s/2+x*m)*s, (354-y*m)*s); dips = [k for k in re.findall(r'\.dip +"(.*?)"', pedal('Muffin Factory').decode())]; on = lambda: [k for k in dips if b.text(k) == 'On']; b.put(**dict.fromkeys(dips, 0)); x, y = place(10.17, -6.8); seen = [on()]
    for _ in range(2): send(DOWN, x, y, 1); send(UP, x, y); seen.append(on())
    for turn in (120, 120, -120): send(0x20a, x-4000, y, (turn & 0xffff)<<16); seen.append(on())     # the wheel tells the place on the screen, and the window is at -4000
    send(DOWN, x+2.54*m*s, y, 1); send(UP, x+2.54*m*s, y); one = ['Clip 1 Comp']; ok(len(dips) == 20 and seen == [[], one, [], one, one, []] and on() == ['Clip 1 Depth'], 'a click flips one DIP lever and no other, the wheel turns it on and off'); shot('window-dip'); end()
    b, send, shot, size, end = window('Fuzz Face', (900, 1000)); shot('window-plain'); ok(abs(size[1]-1000) < 2, f'resized to {size}'); b.load(pedal('FZ-2').replace(b'\nD3 ', b'\n* D3 ')); send(0x113); shot('window-changed'); old = pedal('Fuzz Face'); looks = []
    for s in (old, old.replace(b'\ntext\n', b'\ntext\n* another comment\n'), old.replace(b'C2 FUZZ_W 0 20u', b'C2 FUZZ_W 0 2u')): b.load(s); send(0x113); shot('window-compare'); looks.append((OUT/'window-compare.png').read_bytes())
    ok(looks[0] == looks[1] != looks[2], 'another comment in the pedal file gives no notice, another part does'); end()
    b, send, shot, (w, h), end = window(); s = h/700
    def grown(c, send, shot, size): send(0x113); ok(c.resized == (size[0], round(size[1]*726/700)), f'Advanced in the menu shows the guitar, and the window grows from {size} to {c.resized}'); shot('window-guitar-off')
    *_, listed, _ = menu([0x26, 0x27, 0x0d], then=grown); more = lambda q: [(t, s) for t, s, _ in q][-1]; ok(more(listed)[0] == 'Advanced' and [t for t, *_ in more(listed)[1]] == ['Show the guitar: pickup, volume and tone', 'Show supply voltage (50% - 200%)', 'Auto-reload when pedal file changes', 'Multi-core pipeline (2+ slots)'] and not any(k for *_, k in more(listed)[1][:2]), f'neither it nor the supply voltage is shown at first: {more(listed)}'); (OUT/'menu.png').replace(OUT/'menu-advanced.png'); ok(CHOICES.read_text() == 'guitar 1\n', 'the choice is kept in a file of the user')
    b.resized = None; send(0x113); ok(b.resized == (w, round(h*726/700)), f'a window that was open already follows: {b.resized}'); b.put(Pickup_loading=0); heard(); at |= {'Pickup': (108*s, 687*s), 'Volume': ((W-150)*s, 687*s), 'Guitar tone': ((W-40)*s, 687*s)}
    def drag(n, by): x, y = at[n]; send(DOWN, x, y, 1); send(MOVE, x, y+by*s, 1); send(UP, x, y+by*s)
    drag('Volume', 66); drag('Guitar tone', 66); send(MOVE, *at['Volume']); send(0x20a, at['Volume'][0]-4000, at['Volume'][1], -120 << 16 & 0xffffffff); ok(b.get('Guitar volume') == b.get('Guitar tone') == 1 and not heard(), 'without a pickup the volume and tone do not turn'); shot('window-guitar-none')
    b.put(Pickup_loading=2); heard(); drag('Volume', 66); t = heard(); ok(abs(b.get('Guitar volume')-.7) < .01 and t[0] == 7 and t[-1] == 8 and 5 in t, f"with one the volume does: {b.text('Guitar volume')}, and the host hears of it"); drag('Guitar tone', 132); ok(abs(b.get('Guitar tone')-.4) < .01, f"so does the tone: {b.text('Guitar tone')}"); send(MOVE, *at['Volume']); shot('window-guitar')
    v = b.get('Guitar volume'); send(0x20a, at['Volume'][0]-4000, at['Volume'][1], 120 << 16); ok(v < b.get('Guitar volume') < v+.1, f"the wheel turns it too: {b.text('Guitar volume')}"); send(DOUBLE, *at['Volume'], 1); ok(b.get('Guitar volume') == 1, 'double click: full up'); send(DOWN, (W-33)*s, 713*s, 1); send(UP, (W-33)*s, 713*s); ok(b.get('Stereo') == 1, 'the bottom line works at its new place'); end()
    b, send, shot, size, end = window('Fuzz Face', (900, 1000)); ok(abs(size[1]-1000) < 2, f'a new window shows it at once, resized to {size}'); shot('window-guitar-plain')
    def shrunk(c, q, shot, z): q(0x113); ok(c.resized == (z[0], round(z[1]*700/726)), f'Advanced hides it again: {z} to {c.resized}')
    _, listed, got = menu([0x28]*3+[0x0d], at['Pickup']); names = [t for t, *_ in listed]; got = got['Pickup loading']; ok(got == 'Humbucker' and names[1:4] == ['Single coil', 'Humbucker', 'Hot humbucker'] and [k for *_, k in listed] == [True]+4*[False], f'the pickup button has a menu: {names}; chosen: {got}'); (OUT/'menu.png').replace(OUT/'menu-pickup.png')
    *_, listed, _ = menu([0x26, 0x27, 0x0d], then=shrunk); ok(more(listed)[1][0][2], 'and has its mark while it is shown'); ok(CHOICES.read_text() == 'guitar 0\n', 'that is kept too'); send(0x113); z = b.resized; ok(z == (size[0], round(size[1]*700/726)), f'a window of another size follows: {size} to {z}'); end()
    _, listed, got = menu([0x28]*4+[0x0d], at['Gate']); names = [t for t, *_ in listed]; got = got['Input gate']; ok(got == '-60 dB' and names[:6] == ['Off', '-80 dB', '-70 dB', '-60 dB', '-50 dB', '-40 dB'] and [k for *_, k in listed] == [True]+6*[False], f'so has the gate button: {names}; chosen: {got}'); (OUT/'menu.png').replace(OUT/'menu-gate.png')
    amp = '1959 Super Lead'; b, send, shot, (w, h), end = window(amp); s = h/700; m = 612/(94+6.7); f = pedal(amp).decode(); x, y = map(float, re.search(r'(?m)^\.menu Speaker (\S+) (\S+)', f).groups()); at['Speaker'] = ((w/s/2+x*m)*s, (354-y*m)*s); shot('window-amp'); send(MOVE, *at['Speaker']); shot('window-speaker'); b.put(Load=0); shot('window-resistor'); end()
    marked = lambda q: [(t, [p for p, _, k in s if k]) for t, s, _ in q]; two = dict(at=at['Speaker'], folder=amp, more=('Load', 'Cabinet')); down, right, enter = 0x28, 0x27, 0x0d
    _, listed, got = menu([down, right, down, down, down, enter], **two); ok(marked(listed) == [('Load', ['Guitar 12 inch']), ('Cabinet', ['Closed back'])] and len(listed[0][1]) == 10, f"the speaker button has a menu with two lists: {[p for p, *_ in listed[0][1]]} and {[p for p, *_ in listed[1][1]]}"); ok(got['Load'] == 'Veteran 30' and got['Cabinet'] == 'Closed back', f"chosen from the first: {got['Load']}"); (OUT/'menu.png').replace(OUT/'menu-speaker.png')
    got = menu([down, down, right, enter], Load=place_of(f, 'Load', 'Veteran 30'), **two)[2]; ok(got['Cabinet'] == 'Open back' and got['Load'] == 'Veteran 30', f"from the second: {got['Cabinet']}"); got = menu([down, down, right, enter], Load=0, **two)[2]; ok(got['Cabinet'] == 'Closed back', 'with a resistor the cabinet cannot be chosen'); (OUT/'menu.png').replace(OUT/'menu-resistor.png')
    shut, listed, _ = menu([]); names = [t for t, *_ in listed]; groups = {t: [q for q, *_ in s] for t, s, _ in listed if s and t != 'Advanced'}; here = {d.name: sorted(p.name for p in d.iterdir() if p.is_dir()) for d in (HERE/'pedals').iterdir() if any(d.glob('*/pedal.txt'))}   # not library, which holds parts
    ok(list(groups) == sorted(here) and all(len(groups[g]) == len(here[g]) for g in here), f"the menu has a sub-menu for each category: {', '.join(f'{g} {len(q)}' for g, q in groups.items())}"); ok([(t, [q for q, _, k in s if k]) for t, s, k in listed if k] == [('Fuzzes', ['FZ-2'])], 'the pedal that is on has its mark, and so has its category'); ok(shut == 'Fuzzes/FZ-2', 'closing the menu leaves the pedal')
    at = names.index('Distortions'); got, *_ = menu([0x28]*(at+1)+[0x27, 0x28, 0x0d]); ok(got == 'Distortions/'+here['Distortions'][1], f'chosen from a sub-menu: {got}')

def place_of(text, switch, position):
    """The value of a switch in this position, as the host sees it."""
    p = re.findall('"(.*?)"', re.search(rf'(?m)^\.switch {switch} (.*)', text)[1])[1:]; return p.index(position)/(len(p)-1)

def menu(keys, at=(20, 10), then=None, folder='FZ-2', more=(), **put):
    """Opens the menu under this place, reads it, presses these keys in it and tells which pedal, pickup, gate and more are on after that; then() looks at the window before it closes. A picture of the menu is taken before the last key."""
    from PIL import Image
    from threading import Thread
    b, send, shot, size, end = window(folder); b.put(**put); u, g = C.WinDLL('user32'), C.WinDLL('gdi32'); u.GetWindowThreadProcessId.argtypes = [vp, vp]; u.GetMenuStringW.argtypes = [vp, C.c_uint, W.LPWSTR, C.c_int, C.c_uint]; u.GetSubMenu.argtypes = [vp, C.c_int]; u.GetSubMenu.restype = vp; u.GetMenuState.argtypes = [vp, C.c_uint, C.c_uint]; u.GetMenuItemCount.argtypes = [vp]; u.PostMessageW.argtypes = [vp, C.c_uint, C.c_size_t, C.c_ssize_t]; u.GetWindowRect.argtypes = [vp, vp]; u.IsWindowVisible.argtypes = [vp]
    seen, main = [], C.WinDLL('kernel32').GetCurrentThreadId()
    def read(m):
        r = []
        for k in range(u.GetMenuItemCount(m)): t = C.create_unicode_buffer(300); u.GetMenuStringW(m, k, t, 300, 0x400); s = u.GetSubMenu(m, k); r += [(t.value, read(s) if s else None, bool(u.GetMenuState(m, k, 0x400) & 8))] if t.value else []
        return r
    def menus():                                                             # the menu windows of this program, the first one first
        r, h = [], None
        while h := u.FindWindowExW(None, h, '#32768', None):
            if u.GetWindowThreadProcessId(h, None) == main and u.IsWindowVisible(h): r.append(h)
        return r[::-1]
    def picture():
        shots = []
        for h in menus():
            r = (C.c_long*4)(); u.GetWindowRect(h, r); w, q = r[2]-r[0], r[3]-r[1]; s = u.GetDC(h); d = g.CreateCompatibleDC(None); m = g.CreateCompatibleBitmap(s, w, q); g.SelectObject(d, m); u.PrintWindow(h, d, 2); head = (C.c_int32*10)(40, w, -q, 1|32<<16, 0, 0, 0, 0, 0, 0); o = C.create_string_buffer(w*q*4); g.GetDIBits(d, m, 0, q, o, head, 0); shots.append((r[0], r[1], Image.frombuffer('RGB', (w, q), o.raw, 'raw', 'BGRX', 0, 1)))
        if shots: x, y = min(s[0] for s in shots), min(s[1] for s in shots); im = Image.new('RGB', (max(s[0]-x+s[2].width for s in shots), max(s[1]-y+s[2].height for s in shots)), 'white'); [im.paste(s[2], (s[0]-x, s[1]-y)) for s in shots]; im.save(OUT/'menu.png')
    def hand():
        try:
            end = time.time()+5
            while not menus() and time.time() < end: time.sleep(.05)
            u.SendMessageW.restype = C.c_ssize_t; time.sleep(.6); m = menus()[0]; seen.extend(read(vp(u.SendMessageW(m, 0x1e1, 0, 0))))
            for k, key in enumerate(keys):
                if k == len(keys)-1: time.sleep(.6); picture()
                u.PostMessageW(m, 0x100, key, 1); time.sleep(.05)
        finally:
            time.sleep(.1); end = time.time()+10
            while menus() and time.time() < end: [u.PostMessageW(h, 0x100, 0x1b, 1) for h in menus()]; time.sleep(.2)   # a key can come too early on a busy computer, and an open menu would wait for ever
    t = Thread(target=hand); t.start(); send(0x201, *at, 1); t.join(); chosen = {q: b.text(q) for q in ('Pickup loading', 'Input gate', *more)}; r = re.search(rb'\nfile (.*)\n', b.save())[1].decode(); then and then(b, send, shot, size); end(); return r, seen, chosen

def processor():
    """On a processor without AVX2 the plugin must be refused before any of its AVX2 code runs. A build whose guard always says no stands for such a processor."""
    from build import dll, VCVARS
    import subprocess
    old = dll('pedal-box-old', '/DPRETEND_OLD'); fine = lambda ok: 'ok ' if ok else 'BAD'
    try: C.CDLL(str(old)); code = 0
    except OSError as e: code = e.winerror
    print(fine(code == 1114), f'refused without a crash: Windows error {code}')
    r = subprocess.run(f'"{VCVARS}" >nul && dumpbin /disasm pedal-box-guard.obj', shell=True, cwd=OUT, capture_output=True, text=True, errors='replace').stdout
    code = [m[1] for m in re.finditer(r'(?m)^  [0-9A-F]{16}: (?:[0-9A-F]{2} )+ *(\w+)', r)]; print(fine(len(code) > 20 and not [c for c in code if c[0] == 'v']), f'the guard itself has no AVX instruction among its {len(code)}')
    t = (OUT/'pedal-box.map').read_text(errors='replace'); entry = re.search(r'entry point at +(\S+)', t)[1]; first = re.findall(rf'(?m)^ {entry} +(\S+)', t); print(fine(first == ['guard']), f'the first code to run is {first}'); print(fine(True), 'and this processor is let through: the plugin is loaded here')

def reaper():
    """In REAPER itself, in a setup of its own: put on by a script, played in stereo with a pickup in front, the guitar shown from its menu, saved, then opened again and played."""
    import base64, subprocess, warnings
    from scipy.io import wavfile; warnings.filterwarnings('ignore', message='Chunk')
    from PIL import Image
    ok = lambda y, t: print('ok ' if y else 'BAD', t); d = OUT/'reaper'; d.mkdir(exist_ok=True); none = d/'no plugins'; none.mkdir(exist_ok=True); ini = d/'reaper.ini'
    if not ini.exists(): ini.write_text(f'[REAPER]\nvstpath64={none}\nclap_path_win64={CLAP.parent}\nsplash=0\nofflineinact=0\nverchk=0\nerrnowarn=65535\nrenderclosewhendone=4\nvstfullstate=49989\n[audioconfig]\nmode=4\n')
    sys.path.insert(0, str(HERE)); from check import feed, SPANS
    x = (feed(SPANS['second chord'])[:144000]/5).astype(np.float32); z = .6*x[::-1]; wavfile.write(d/'in.wav', 48000, np.stack([x, z], 1)); log = d/'log.txt'
    for f in ('one.wav', 'two.wav', 'log.txt'): (d/f).unlink(missing_ok=True)
    rpp = lambda out: f'<REAPER_PROJECT 0.1 "7.39/win64" 0\nSAMPLERATE 48000 0 0\nRENDER_FILE "{d/out}"\nRENDER_FMT 0 2 48000\nRENDER_1X 0\nRENDER_RANGE 0 0 3 0 0\nRENDER_ADDTOPROJ 0\nRENDER_DITHER 0\n<RENDER_CFG\nZXZhdyAAAA==\n>\n<TRACK\nNAME "t"\n<ITEM\nPOSITION 0\nLENGTH 3\nLOOP 1\n<SOURCE WAVE\nFILE "in.wav"\n>\n>\n>\n>\n'
    (d/'t.RPP').write_text(rpp('one.wav')); q = str(log).replace('\\', '/')
    (d/'go.lua').write_text(f"""local f = io.open('{q}', 'w'); local tr = reaper.GetTrack(0, 0); local fx = reaper.TrackFX_AddByName(tr, 'Pedal Box', false, -1); f:write('fx ', fx, '\\n'); f:write('put on ', tostring(reaper.TrackFX_SetNamedConfigParm(tr, fx, 'clap_chunk', '{base64.b64encode(pedal('FZ-2')).decode()}')), '\\n')
local set = {{Gain = .9, Bass = .3, Mode = 1, Stereo = 1, ['Pickup loading'] = 2, ['Guitar volume'] = .7, ['Guitar tone'] = .4}}
for i = 0, reaper.TrackFX_GetNumParams(tr, fx)-1 do local _, n = reaper.TrackFX_GetParamName(tr, fx, i); if set[n] then reaper.TrackFX_SetParam(tr, fx, i, set[n]) end end
reaper.TrackFX_Show(tr, fx, 3); local t = reaper.time_precise()
function go() if reaper.time_precise()-t < 7 then reaper.defer(go) else for i = 0, reaper.TrackFX_GetNumParams(tr, fx)-1 do local _, n = reaper.TrackFX_GetParamName(tr, fx, i); local _, v = reaper.TrackFX_GetFormattedParamValue(tr, fx, i); if v ~= '-' then f:write(n, ' = ', v, '\\n') end end; f:close(); reaper.Main_SaveProject(0, false); reaper.Main_OnCommand(42230, 0); reaper.Main_OnCommand(40004, 0) end end
go()
""")
    exe = 'C:/Program Files/REAPER (x64)/reaper.exe'; (d/'Pedal Box/settings.txt').unlink(missing_ok=True); env = os.environ | {'__COMPAT_LAYER': 'RunAsInvoker', 'APPDATA': str(d)}; p = subprocess.Popen([exe, '-newinst', '-nosplash', '-cfgfile', str(ini), str(d/'t.RPP'), str(d/'go.lua')], env=env)
    u, g = C.WinDLL('user32'), C.WinDLL('gdi32'); u.SetProcessDpiAwarenessContext.argtypes = [vp]; u.SetProcessDpiAwarenessContext(vp(-4 & (2**64-1))); E = F(C.c_bool, vp, vp); found = []; u.EnumWindows.argtypes = [E, vp]; u.EnumChildWindows.argtypes = [vp, E, vp]; u.GetClassNameW.argtypes = [vp, W.LPWSTR, C.c_int]; u.GetWindowRect.argtypes = [vp, vp]
    u.GetWindowThreadProcessId.argtypes = [vp, vp]; whose = u32()
    def child(h, top): n = C.create_unicode_buffer(64); u.GetClassNameW(h, n, 64); u.GetWindowThreadProcessId(h, C.byref(whose)); found.append((top, h)) if n.value == 'PcbstuffPedalBox' and whose.value == p.pid else None; return True   # only in the REAPER started here: the user may have one open too
    end = time.time()+40
    while not found and time.time() < end and p.poll() is None: time.sleep(.3); u.EnumWindows(E(lambda h, _: bool(u.EnumChildWindows(h, E(lambda c, t: child(c, t)), h)) or True), None)
    if found:
        time.sleep(.8); top, view = found[0]; r = (C.c_long*4)(); u.PostMessageW.argtypes = [vp, C.c_uint, C.c_size_t, C.c_ssize_t]; u.FindWindowExW.argtypes = [vp, vp, W.LPCWSTR, W.LPCWSTR]; u.FindWindowExW.restype = vp; u.IsWindowVisible.argtypes = [vp]
        def size(h): u.GetWindowRect(h, r); return r[2]-r[0], r[3]-r[1]
        def menus():
            q, h = [], None
            while h := u.FindWindowExW(None, h, '#32768', None):
                if u.GetWindowThreadProcessId(h, None) == u.GetWindowThreadProcessId(view, None) and u.IsWindowVisible(h): q.append(h)
            return q
        a, b = size(view), size(top); u.PostMessageW(view, 0x201, 1, 10 << 16 | 20); t = time.time()+3
        while not menus() and time.time() < t: time.sleep(.05)
        time.sleep(.4); m = menus()
        for k in (0x26, 0x27, 0x0d) if m else (): u.PostMessageW(m[-1], 0x100, k, 1); time.sleep(.2)
        time.sleep(.6); v, q = size(view), size(top); ok(v == (a[0], round(a[1]*726/700)) and q == (b[0], b[1]+v[1]-a[1]), f'Advanced in its menu shows the guitar, and REAPER makes its window as much taller: {a} in {b}, then {v} in {q}'); u.GetWindowRect(top, r); w, h = r[2]-r[0], r[3]-r[1]; u.GetDC.restype = g.CreateCompatibleDC.restype = g.CreateCompatibleBitmap.restype = vp; g.CreateCompatibleDC.argtypes = [vp]; g.CreateCompatibleBitmap.argtypes = [vp, C.c_int, C.c_int]; g.SelectObject.argtypes = [vp, vp]; g.GetDIBits.argtypes = [vp, vp, C.c_uint, C.c_uint, vp, vp, C.c_uint]; u.PrintWindow.argtypes = [vp, vp, C.c_uint]
        m = g.CreateCompatibleDC(None); b = g.CreateCompatibleBitmap(u.GetDC(None), w, h); g.SelectObject(m, b); u.PrintWindow(top, m, 2); head = (C.c_int32*10)(40, w, -h, 1|32<<16, 0, 0, 0, 0, 0, 0); q = C.create_string_buffer(w*h*4); g.GetDIBits(m, b, 0, h, q, head, 0); Image.frombuffer('RGB', (w, h), q.raw, 'raw', 'BGRX', 0, 1).save(d/'window.png')
    ok(found, f"its window opens in REAPER: {d/'window.png'}")
    try: p.wait(40)
    except subprocess.TimeoutExpired: p.kill(); print('BAD REAPER did not finish')
    print('    '+log.read_text().replace('\n', ' | '))
    (d/'again.RPP').write_text((d/'t.RPP').read_text().replace('one.wav', 'two.wav')); subprocess.run([exe, '-newinst', '-nosplash', '-cfgfile', str(ini), '-renderproject', str(d/'again.RPP')], env=env, timeout=40)
    b = Box(); b.load(pedal('FZ-2')); b.put(Gain=.9, Bass=.3, Mode=1, Stereo=1, Pickup_loading=2, Guitar_volume=.7, Guitar_tone=.4); b.start(); late = np.zeros(31, np.float32); ref = b.run(np.append(x, late), right=np.append(z, late))[:, 31:]; b.close()
    for f, t in (('one.wav', 'played by REAPER'), ('two.wav', 'project saved, opened again and played')): y = wavfile.read(d/f)[1].T; n = min(y.shape[1], ref.shape[1]); e = [diff(y[s][:n], ref[s][:n]) for s in (0, 1)]; ok(max(e) < 1e-6 and diff(ref[0], ref[1]) > .1, f'{t}: left and right differ from the test host by {e[0]:.1e} and {e[1]:.1e}, delay made up for')

if __name__ == '__main__':
    OUT.mkdir(parents=True, exist_ok=True)
    if sys.argv[1] == 'window':
        b, send, shot, size, end = window(*sys.argv[2:3]); shot('window'); end()
    else: globals()[sys.argv[1]]()
