"""Recordings of an Echo Dream 2 (or its clone Drömtydning) for comparing it with ../../pedals/Delays and reverbs/Echo Dream 2. Usage: python echo.py make | check [folder]
make writes the two files to play, check looks through the takes in this folder and tells which ones to record again. See README.md."""
import sys
from pathlib import Path
import numpy as np, soundfile as sf
from scipy.signal import resample_poly

HERE = Path(__file__).resolve().parent; sys.path.insert(0, str(HERE.parent/'SF300'))
from sf300 import DI, PASSAGES, SR, VOLTS, load

LEVELS = (-40, -30, -20, -10, 0)                                          # dBV rms
TAKES = ('01 cable', '02 dry', '03 dry fuzz max', '04 echo time min', '05 echo time max', '06 echo noon', '07 echo fuzz max', '08 sine fast', '09 square fast', '10 sine noon', '11 runaway', '12 echo time min again')
STILL, SWEPT = ('04 echo time min', '05 echo time max', '06 echo noon', '12 echo time min again'), ('08 sine fast', '09 square fast', '10 sine noon')

def parts():
    """name: volts, in the order they are played"""
    quiet = lambda s: np.zeros(round(s*SR)); edge = lambda y, s=.005: y*np.minimum(1, np.minimum(np.arange(len(y)), np.arange(len(y))[::-1])/(s*SR)); out = {}
    click = quiet(.5); click[SR//4:SR//4+5] = .5; out['click'] = click; out['silence'] = quiet(3)
    t = np.arange(round(.02*SR))/SR; out['burst'] = np.concatenate([.3*np.sin(np.pi*t/.02)**2*np.sin(2*np.pi*800*t), quiet(3)])
    t = np.arange(4*SR)/SR; k = np.log(1000); out['sweep'] = edge(.1*np.sin(2*np.pi*20*4/k*(np.exp(t/4*k)-1))); out['rest 1'] = quiet(3)
    t = np.arange(round(.6*SR))/SR
    for l in LEVELS: out[f'640 Hz {l} dBV'] = edge(10**(l/20)*2**.5*np.sin(2*np.pi*640*t))
    out['rest 2'] = quiet(3); t = np.arange(12*SR)/SR; out['steady'] = edge(.1*2**.5*np.sin(2*np.pi*640*t)); out['rest 3'] = quiet(2)
    x, rate = sf.read(DI); x = x[:, 0]; assert rate == 44100
    for n in ('notes', 'second chord'): a, b = PASSAGES[n]; out[n] = edge(resample_poly(x[round((a-.5)*rate):round(b*rate)], 160, 147), .05)*VOLTS; out[f'rest after {n}'] = quiet(3)
    out['last click'] = click; out['end'] = quiet(2); return out

def where():
    at, r = 0, {}
    for n, y in parts().items(): r[n] = (at, at+len(y)); at += len(y)
    return r

def make():
    y = np.concatenate(list(parts().values()))/VOLTS; sf.write(HERE/'Echo test file.wav', y, SR, 'PCM_24')
    t = np.arange(30*SR)/SR; sf.write(HERE/'1 volt tone.wav', 2**.5/VOLTS*np.sin(2*np.pi*200*t), SR, 'PCM_24'); print(f'test file: {len(y)/SR:.1f} s, peak {20*np.log10(abs(y).max()):.1f} dBFS')

def start(y):
    """Where the test file starts in a take: a quarter of a second before the first sound. The loudest place would not do, because an echo can be louder than what it repeats."""
    q = abs(y-y[:SR//5].mean()); over = np.flatnonzero(q > max(2*q[:SR//5].max(), q.max()/300)); return int(over[0])-SR//4

def delay(y, x, spans):
    """Milliseconds from the dry burst to its first echo."""
    a, b = spans['burst']; h = x[a:a+round(.02*SR)]; c = abs(np.fft.irfft(np.fft.rfft(y[a:b], 2*(b-a))*np.conj(np.fft.rfft(h, 2*(b-a)))))[:b-a]; c = np.sqrt(np.convolve(c**2, np.ones(121)/121, 'same')); dry = c[:SR//200].argmax(); return 1000*(c[SR//40:].argmax()+SR//40-dry)/SR

def swing(y, spans):
    """How far the steady tone's pitch is swept, in cents, and how often a second."""
    a, b = spans['steady']; q = y[a+2*SR:b-SR//10]; t = np.arange(len(q))/SR; f = np.fft.fftfreq(len(q), 1/SR); z = np.fft.fft(q); z[(f < 200) | (f > 1100)] = 0; z = np.fft.ifft(z); p = np.unwrap(np.angle(z)); d = np.diff(p[::48])/(2*np.pi)*1000
    cents = 1200*np.log2(np.clip(d, 200, 1100)/640); s = abs(np.fft.rfft((cents-cents.mean())*np.hanning(len(cents)), 1<<17)); g = np.fft.rfftfreq(1<<17, 1e-3); s[g < .15] = 0; return np.percentile(cents, 2), np.percentile(cents, 98), g[s.argmax()]

def check(folder=HERE):
    spans = where(); x = np.concatenate(list(parts().values()))/VOLTS; got, bad = {}, []
    for n in TAKES:
        f = Path(folder)/f'{n}.wav'
        if not f.exists(): bad.append(f'{n}: not there'); continue
        y, rate, top, flat = load(f); k = start(y); y = np.concatenate([np.zeros(max(-k, 0)), y[max(k, 0):]]); info = sf.info(f); a, b = spans['silence']; noise = 20*np.log10(y[b-SR//2:b].std()+1e-9)
        bad += [f'{n}: '+w for w, q in (('clipped: turn the return down, and record 01 cable again too', top > .98), (f'{info.subtype} instead of 24 bits', info.subtype == 'PCM_16'), ('stops too early', len(y) < spans['last click'][1])) if q]
        got[n] = y = np.append(y, np.zeros(max(len(x)-len(y), 0)))[:len(x)]; more = ''
        if n in STILL: more = f', echo after {delay(y, x, spans):.1f} ms'
        if n in SWEPT: more = ', pitch swept from {:+.0f} to {:+.0f} cents, {:.2f} times a second'.format(*swing(y, spans))
        print(f'{n:24s} peak {20*np.log10(top+1e-9):6.1f} dBFS, noise {noise:6.1f}'+more)
    if {'04 echo time min', '12 echo time min again'} <= set(got):
        p, q = (got[n][:spans['last click'][0]] for n in ('04 echo time min', '12 echo time min again')); print(f'The same setting twice: {100*float(((p-q*(p@q)/(q@q))**2).sum()/(p@p)):.2f} % apart. No comparison can be better than that')
    print('\n'+('Record again:\n  '+'\n  '.join(bad) if bad else 'All takes are good')); return not bad

if __name__ == '__main__': sys.exit(0 if dict(make=make, check=check)[sys.argv[1]](*sys.argv[2:]) in (None, True) else 1)
