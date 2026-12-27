"""What the checks compare with: ngspice, played with a recorded guitar, and how far two sounds are apart.
Needs numpy, soundfile and ngspice's shared library. KiCad has one; any other goes into the environment variable NGSPICE_LIB."""
import ctypes as C, ctypes.util, os, re, sys, time
from pathlib import Path
import numpy as np
from build import HERE, OUT

GUITAR = HERE/'tests/guitar.flac'                                         # a clean electric guitar straight into the interface
SR, VOLTS = 48000, 5.                                                     # volts at the recording's full scale
SPANS = {'second chord': (55.5, 58.5), 'riff ending': (77, 80)}           # seconds
PRE = .35                                                                 # seconds played before a span, for the circuit to settle; esr() and thirds() skip them
UNITS = {'f': 1e-15, 'p': 1e-12, 'n': 1e-9, 'u': 1e-6, 'm': 1e-3, 'k': 1e3, 'meg': 1e6}

def num(s):
    """A SPICE number: 4k7 is not one, 4.7k is."""
    m = re.match(r'([-+.\deE]*\d\.?)(meg|[fpnumk])?', s.lower()); return float(m[1])*UNITS.get(m[2], 1)

# --- The guitar --------------------------------------------------------------------------------------

def resample(x, n):
    """Band-limited resampling to n samples. Mirrors the ends so the FFT sees no step."""
    m, pad = len(x), len(x)//8; k = int(round(pad*n/m)); pad = int(round(k*m/n))
    big = np.concatenate([2*x[0]-x[pad:0:-1], x, 2*x[-1]-x[-2:-pad-2:-1]]); N = n+2*k
    X = np.fft.rfft(big); Y = np.zeros(N//2+1, complex); h = min(len(X), len(Y))-1; Y[:h] = X[:h]
    return (np.fft.irfft(Y, N)*N/len(big))[k:k+n]

def feed(span):
    """The guitar's volts at 48 kHz."""
    import soundfile
    a, b = span[0]-PRE, span[1]; rate = soundfile.info(GUITAR).samplerate; x, _ = soundfile.read(GUITAR, int((b-a)*rate), int(a*rate))
    return VOLTS*resample(x, round(len(x)*SR/rate))

# --- ngspice, one circuit at a time in each process --------------------------------------------------

class Vec(C.Structure):
    _fields_ = [('name', C.c_char_p), ('typ', C.c_int), ('flags', C.c_short), ('data', C.POINTER(C.c_double)), ('imag', C.c_void_p), ('length', C.c_int)]

UP = 16                                                                   # points between two samples, from which ngspice reads its input
lib, log, _fine = None, [], np.zeros(2)

@C.CFUNCTYPE(C.c_int, C.c_char_p, C.c_int, C.c_void_p)
def _receive(line, ident, data): log.append(line.decode(errors='replace')); return 0

@C.CFUNCTYPE(C.c_int, C.POINTER(C.c_double), C.c_double, C.c_char_p, C.c_int, C.c_void_p)
def _feed(volts, t, node, ident, data):
    i = t*SR*UP; k = min(int(i), len(_fine)-2); volts[0] = _fine[k]+(i-k)*(_fine[k+1]-_fine[k]); return 0

def kicads():
    """Folders where KiCad may keep ngspice, the newest version first."""
    if q := os.environ.get('KICAD_BIN'): yield Path(q)
    if sys.platform == 'darwin': yield Path('/Applications/KiCad/KiCad.app/Contents/PlugIns/sim')
    if sys.platform != 'win32': return
    import winreg
    found = []
    for root in (winreg.HKEY_LOCAL_MACHINE, winreg.HKEY_CURRENT_USER):
        try:
            with winreg.OpenKey(root, r'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall') as all_:
                for i in range(winreg.QueryInfoKey(all_)[0]):
                    if not (n := winreg.EnumKey(all_, i)).startswith('KiCad'): continue
                    try:
                        with winreg.OpenKey(all_, n) as k: found.append(([int(q) for q in re.findall(r'\d+', n)], winreg.QueryValueEx(k, 'InstallLocation')[0]))
                    except OSError: pass
        except OSError: pass
    for _, q in sorted(found, reverse=True): yield Path(q)/'bin'

def library():
    if q := os.environ.get('NGSPICE_LIB'): return q
    for d in kicads():
        for n in ('ngspice.dll', 'libngspice.0.dylib', 'libngspice.dylib'):
            if (d/n).is_file(): return str(d/n)
    if q := ctypes.util.find_library('ngspice'): return q
    raise RuntimeError('ngspice not found. Install KiCad, or put the full path of ngspice.dll, libngspice.so or libngspice.dylib into the environment variable NGSPICE_LIB.')

def start():
    global lib
    q = C.CDLL(library()); q.ngGet_Vec_Info.restype = C.POINTER(Vec)
    if q.ngSpice_Init(_receive, None, None, None, None, None, None): raise RuntimeError('ngspice does not start')
    for s in (b'set noaskquit', b'set nomoremode', b'version'): q.ngSpice_Command(s)
    print(next((s for s in log if 'ngspice-' in s), 'ngspice loaded'), flush=True); q.ngSpice_Init_Sync(_feed, None, None, None, None); lib = q

def simulate(lines, names):
    lib.ngSpice_Command(b'destroy all'); lib.ngSpice_Command(b'remcirc'); log.clear()
    rows = (C.c_char_p*(len(lines)+1))(*(l.encode('ascii') for l in lines), None)
    if lib.ngSpice_Circ(rows) or lib.ngSpice_Command(b'run') or any(re.search(r'error|singular matrix|too small|aborted|warning|failed', s, re.I) for s in log): raise RuntimeError('\n'.join(log+lines))
    def read(name):
        p = lib.ngGet_Vec_Info(name.lower().encode('ascii'))
        if not p or not p.contents.data: raise ValueError((name, log))
        y = np.ctypeslib.as_array(p.contents.data, (p.contents.length,)).copy()
        if not y.size or not np.isfinite(y).all(): raise ValueError(name)
        return y
    return [read(n) for n in names]

def reference(u, deck, step=8e-6, reltol=1e-3):
    """ngspice's OUT in volts at 48 kHz and the seconds it took. u: the volts of the deck's external source at 48 kHz."""
    global _fine
    if lib is None: start()
    _fine = np.append(resample(u, len(u)*UP), [0, 0])
    d = [l.replace('reltol=.001', f'reltol={reltol:g} abstol={reltol*1e-9:g} vntol={reltol*1e-3:g}') if l.startswith('.options') else l for l in deck]; t0 = time.perf_counter()
    t, y = simulate(d+['.save OUT', f'.tran {step:.9g} {len(u)/SR:.9g} 0 {step:.9g}', '.end'], ['time', 'OUT']); took = time.perf_counter()-t0
    return resample(np.interp(np.arange(len(u)*8)/(SR*8), t, y), len(u)), took

def cached(tag, u, deck, **kw):
    """The same, kept in out/reference under this name. Delete the file to have it worked out again."""
    f = OUT/'reference'/f'{tag}.npz'; f.parent.mkdir(parents=True, exist_ok=True)
    if not f.exists(): y, s = reference(u, deck, **kw); np.savez(f, y=y, s=s)
    d = np.load(f); return d['y'], float(d['s'])

# --- How far apart -----------------------------------------------------------------------------------

def band(x, lo=20, hi=20000):
    X = np.fft.rfft(x); f = np.fft.rfftfreq(len(x), 1/SR); X[(f < lo) | (f > hi)] = 0; return np.fft.irfft(X, len(x))

def esr(ref, y, skip=PRE):
    """Energy of the difference over the energy of ref, 20 Hz to 20 kHz."""
    cut = slice(int(skip*SR), -SR//50); a, b = band(ref)[cut], band(y)[cut]; return float(((a-b)**2).sum()/(a**2).sum())

def thirds(ref, y, skip=PRE, floor=-50):
    """dB by which y is louder in each third of an octave, leaving out bands that are floor dB below the loudest."""
    n = len(ref)-int(skip*SR); w = np.hanning(n); f = np.fft.rfftfreq(n, 1/SR); A, B = (abs(np.fft.rfft(x[-n:]*w))**2 for x in (ref, y)); out = {}
    for k in range(-13, 14): c = 1000*2**(k/3); m = (f >= c*2**(-1/6)) & (f < c*2**(1/6)); out[round(c)] = (A[m].sum(), B[m].sum())
    top = max(a for a, _ in out.values()); return {c: 10*np.log10(b/a) for c, (a, b) in out.items() if a > top*10**(floor/10)}

def worst(ref, y): d = thirds(ref, y); d.pop(20159, 0); return float(max(map(abs, d.values())))
