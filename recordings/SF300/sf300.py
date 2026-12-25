"""Recordings of a Behringer SF300 for comparing it with ../../pedals/Fuzzes/Boss FZ-2. Usage: python sf300.py make | check [folder]
make writes the two files to play, check looks through the takes in this folder and tells which ones to record again. See README.md."""
import sys
from pathlib import Path
import numpy as np, soundfile as sf
from scipy.signal import resample_poly

HERE = Path(__file__).resolve().parent; DI = HERE.parents[2]/'PCBstuff/Silicon-Bender-R1__Neon-05b/soundtest/Pedaltest v2 - Clean DI.wav'
SR = 48000; VOLTS = 5.                                                    # the Quad Cortex's send at digital full scale, fitted to the breadboard recordings
LEVELS = (-60, -50, -40, -30, -20, -10, 0)                                # dBV rms
PASSAGES = {'low E': (4, 9), 'notes': (22, 25.5), 'high note': (33.5, 38.5), 'second chord': (55.8, 60.8), 'riff': (70, 73.5), 'riff ending': (77, 82)}
TAKES = ('01 cable', '02 off', '03 boost level max', '04 boost level min', '05 boost gain max', '06 fuzz1 gain max', '07 fuzz1 gain min', '08 fuzz1 tone min', '09 fuzz2 gain max', '10 fuzz2 gain min', '11 fuzz1 noon',
         '12 fuzz1 gain max again')

def parts():
    """name: volts, in the order they are played"""
    quiet = lambda s: np.zeros(round(s*SR)); edge = lambda y, s=.005: y*np.minimum(1, np.minimum(np.arange(len(y)), np.arange(len(y))[::-1])/(s*SR)); out = {}
    click = quiet(.5); click[SR//4:SR//4+5] = .5; out['click'] = click; out['silence'] = quiet(1.5)
    t = np.arange(6*SR)/SR; k = np.log(1000)
    for mv in (10, 100): out[f'sweep {mv} mV'] = edge(mv/1e3*np.sin(2*np.pi*20*6/k*(np.exp(t/6*k)-1))); out[f'rest {mv}'] = quiet(.4)
    t = np.arange(round(.6*SR))/SR
    for f in (640, 160):
        for l in LEVELS: out[f'{f} Hz {l} dBV'] = 10**(l/20)*2**.5*np.sin(2*np.pi*f*t)
        out[f'rest {f}'] = quiet(.4)
    x, rate = sf.read(DI); x = x[:, 0]; assert rate == 44100
    for n, (a, b) in PASSAGES.items(): out[n] = edge(resample_poly(x[round((a-.5)*rate):round(b*rate)], 160, 147), .05)*VOLTS   # half a second of lead-in each
    out['last rest'] = quiet(.5); out['last click'] = click; out['end'] = quiet(1); return out

def where():
    at, r = 0, {}
    for n, y in parts().items(): r[n] = (at, at+len(y)); at += len(y)
    return r

def make():
    y = np.concatenate(list(parts().values()))/VOLTS; sf.write(HERE/'SF300 test file.wav', y, SR, 'PCM_24')
    t = np.arange(30*SR)/SR; sf.write(HERE/'1 volt tone.wav', 2**.5/VOLTS*np.sin(2*np.pi*200*t), SR, 'PCM_24'); print(f'test file: {len(y)/SR:.1f} s, peak {20*np.log10(abs(y).max()):.1f} dBFS')

def shift(y, x):
    """By how many samples y comes after x, from their plain correlation."""
    n = 2**int(np.ceil(np.log2(len(x)+len(y)))); k = int(np.fft.irfft(np.fft.rfft(y, n)*np.fft.rfft(x, n).conj(), n).argmax()); return k-n if k > n//2 else k

def start(y, x, step=240):
    """Where the test file starts in a take. A fuzz changes the wave but not when it is loud, so loudness finds the place and the first click the sample."""
    def loud(z): e = np.sqrt((z[:len(z)//step*step].reshape(-1, step)**2).mean(1)); e = np.log(np.maximum(e, e.max()/300)); return e-e.mean()
    near = shift(loud(y), loud(x))*step; a = near+SR//4-2*step; b = a+4*step
    if a < SR//20: return near
    before = y[a-SR//20:a]; q = abs(y[a:b]-before.mean()); over = np.flatnonzero(q > max(q.max()/20, 6*before.std())); return a+int(over[0])-SR//4 if len(over) else near

def load(f):
    y, rate = sf.read(f, always_2d=True); y = y[:, abs(y).max(0).argmax()]; top = abs(y).max(); flat = int((abs(y) > .9999*top).sum())
    if rate != SR: g = np.gcd(rate, SR); y = resample_poly(y, SR//g, rate//g)
    return y, rate, top, flat

def level(y, spans, n):
    a, b = spans[n]; q = y[b-round(.3*SR):b-round(.05*SR)]; return 20*np.log10(q.std()+1e-9)

def check(folder=HERE):
    spans = where(); x = np.concatenate(list(parts().values()))/VOLTS; got, bad = {}, []
    for n in TAKES:
        f = Path(folder)/f'{n}.wav'
        if not f.exists(): bad.append(f'{n}: not there'); continue
        y, rate, top, flat = load(f); k = start(y, x); y = np.concatenate([np.zeros(max(-k, 0)), y[max(k, 0):]]); info = sf.info(f); a, b = spans['silence']; noise = 20*np.log10(y[a+SR//2:b].std()+1e-9)
        want = [f'{n}: '+w for w, q in (('clipped: turn the return down, and record 01 cable again too', top > .98), (f'{info.subtype} instead of 24 bits', info.subtype == 'PCM_16'), ('stops too early', len(y) < spans['last click'][1])) if q]
        bad += want; y = np.append(y, np.zeros(max(len(x)-len(y), 0)))[:len(x)]; got[n] = y
        print(f"{n:26s} peak {20*np.log10(top+1e-9):6.1f} dBFS, noise {noise:6.1f}, starts at {k/SR:.4f} s, 640 Hz:", *(f'{level(y, spans, f"640 Hz {l} dBV"):6.1f}' for l in LEVELS))
    a, b = spans['640 Hz -60 dBV'][0], spans['riff ending'][1]
    esr = lambda p, q: (lambda p, q: float(((p-q*(p@q)/(q@q))**2).sum()/(p@p)))(got[p][a:b], got[q][a:b]); both = lambda *q: all(n in got for n in q)
    if both('01 cable'): print(f"\nThe loop gives back {level(got['01 cable'], spans, '640 Hz 0 dBV')-20*np.log10(1/VOLTS):+.1f} dB of what is sent")
    if both('03 boost level max', '04 boost level min'):
        d = level(got['04 boost level min'], spans, '640 Hz -20 dBV')-level(got['03 boost level max'], spans, '640 Hz -20 dBV'); print(f'Level from max to min in Boost: {d:+.1f} dB. '+('It does nothing, as on the FZ-2' if abs(d) < .5 else 'It works, unlike on the FZ-2'))
    if both('06 fuzz1 gain max', '12 fuzz1 gain max again'):
        n = '12 fuzz1 gain max again'; got[n] = np.roll(got[n], -shift(got[n], got['06 fuzz1 gain max'])); e = esr(n, '06 fuzz1 gain max'); print(f'The same setting twice: {100*e:.2f} % apart. No comparison can be better than that')
    print('\n'+('Record again:\n  '+'\n  '.join(bad) if bad else 'All takes are good')); return not bad

if __name__ == '__main__': sys.exit(0 if dict(make=make, check=check)[sys.argv[1]](*sys.argv[2:]) in (None, True) else 1)
