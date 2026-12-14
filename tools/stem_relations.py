"""Measures how much of each track is a linear function of a source track (track 0 by default).

Welch estimate: H(f) = Sxy / Sxx, coherence g2 = |Sxy|^2 / (Sxx Syy); explained share = sum(g2 Syy) / sum(Syy).
From the impulse response IFFT(H): peak delay, gain and reverb length (-30 dB). Used to find echo tracks.

Usage: python -I stem_relations.py <stems dir> [source index] [start_s end_s]
"""
import glob, os, sys, wave
import numpy as np


def load(p):
    w = wave.open(p)
    return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64) / 32768


def welch(x, y, n=65536):
    win, hop = np.hanning(n), n // 2
    sxx = syy = sxy = 0
    for s in range(0, len(x) - n, hop):
        X, Y = np.fft.rfft(x[s:s + n] * win), np.fft.rfft(y[s:s + n] * win)
        sxx = sxx + (X * X.conj()).real
        syy = syy + (Y * Y.conj()).real
        sxy = sxy + Y * X.conj()
    return sxx, syy, sxy


def main(folder, src=0, t0=None, t1=None):
    fs = sorted(glob.glob(os.path.join(folder, 't*.wav')))
    xs = [load(f) for f in fs]
    if t0 is not None:
        xs = [x[int(t0 * 48000):int(t1 * 48000)] for x in xs]
    x = xs[src]
    print(f'source: {os.path.basename(fs[src])} ({len(x) / 48000:.1f} s)')
    print(f'{"track":18} {"level":>8} {"from t%d" % src:>9} {"gain":>7} {"delay":>8} {"reverb":>8}')
    for f, y in zip(fs, xs):
        sxx, syy, sxy = welch(x, y)
        g2 = np.abs(sxy) ** 2 / np.maximum(sxx * syy, 1e-30)
        share = float((g2 * syy).sum() / max(syy.sum(), 1e-30))
        h = np.fft.irfft(sxy / np.maximum(sxx, 1e-30))
        h = np.concatenate([h[-4800:], h[:len(h) // 2]])
        pk = int(np.argmax(np.abs(h)))
        env = np.abs(h) / max(np.abs(h).max(), 1e-12)
        above = np.nonzero(env > 10 ** (-30 / 20))[0]
        tail = (above[-1] - pk) / 48 if len(above) else 0
        lvl = 20 * np.log10(max(np.sqrt((y ** 2).mean()), 1e-9))
        print(f'{os.path.basename(f)[:18]:18} {lvl:6.1f}dB {share * 100:8.1f}% {np.abs(h).max():7.3f} {(pk - 4800) / 48:6.1f}ms {tail:6.0f}ms')


if __name__ == '__main__':
    a = sys.argv[1:]
    main(a[0], int(a[1]) if len(a) > 1 else 0, *((float(a[2]), float(a[3])) if len(a) > 3 else (None, None)))
