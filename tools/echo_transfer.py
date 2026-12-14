"""Replaces, in an echo track (t1, t5...), the echo of the old voice with the echo of the new one.

Model: a time-varying convolutive transfer function (CTF) from t0 to the track,
    Y(f, m) ~ sum_l H_b(f, l) X(f, m - l)      (b = 4 s window, re-estimated every 2 s)
then new_track = track + ISTFT(sum_l H(f, l) D(f, m - l)), with D = STFT(new_t0 - t0).
Where the original track is digitally silent the game muted the echo, so none is added there.

With replace=True (scene option "echo": "replace"), the dubbed span holds only the prediction from the new t0,
    new_track = ISTFT(sum_l H(f, l) NEW(f, m - l))
so nothing of the original track (the echo of the English voice) is left there; outside it, the track is unchanged.

Usage: python -I echo_transfer.py <t0.wav> <new t0.wav> <echo track.wav> <output.wav> [--replace]
Tuning (env): CTF_L lags (48), CTF_BLOCK frames per window (188 ~ 4 s), CTF_LAM regularisation (1e-2).
"""
import os, sys, wave
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from place_dub import limit_peaks
import numpy as np

SR, NFFT, HOP = 48000, 4096, 1024
L = int(os.environ.get('CTF_L', 48))
BLOCK = int(os.environ.get('CTF_BLOCK', 188))
STEP = BLOCK // 2
WIN = np.hanning(NFFT + 1)[:-1]


def load(p):
    w = wave.open(p)
    return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64) / 32768


def save(p, x):
    with wave.open(p, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(np.clip(np.round(x * 32768), -32768, 32767).astype(np.int16).tobytes())


def stft(x):
    n = 1 + (len(x) + NFFT) // HOP
    xp = np.concatenate([np.zeros(NFFT), x, np.zeros(NFFT * 2)])
    frames = np.lib.stride_tricks.sliding_window_view(xp, NFFT)[::HOP][:n] * WIN
    return np.fft.rfft(frames, axis=1).T


def istft(S, n):
    frames = np.fft.irfft(S.T, NFFT, axis=1) * WIN
    out = np.zeros(NFFT + HOP * len(frames))
    norm = np.zeros_like(out)
    for m, f in enumerate(frames):
        out[m * HOP:m * HOP + NFFT] += f
        norm[m * HOP:m * HOP + NFFT] += WIN ** 2
    return (out / np.maximum(norm, 1e-8))[NFFT:NFFT + n]


def lagged(X, m0, m1):
    """(F, m1 - m0, L): X[f, m - l] for m in [m0, m1), l in [0, L)."""
    out = np.zeros((X.shape[0], m1 - m0, L), dtype=complex)
    for l in range(L):
        a, b = m0 - l, m1 - l
        src = X[:, max(a, 0):max(b, 0)]
        out[:, max(a, 0) - a:max(a, 0) - a + src.shape[1], l] = src
    return out


def main(t0p, newp, trackp, outp, replace=False):
    t0, new, y = load(t0p), load(newp), load(trackp)
    n = len(y)
    d = new[:n] - t0[:n]
    X, Y, D = stft(t0), stft(y), stft(d)
    F, M = X.shape
    act = np.nonzero(np.abs(D).sum(0) > 1e-6)[0]
    if not len(act):
        save(outp, y)
        print('no difference: track unchanged')
        return
    m_lo, m_hi = max(0, act[0] - BLOCK), min(M, act[-1] + L + BLOCK)
    add, pred, wsum = np.zeros_like(Y), np.zeros_like(Y), np.zeros(M)
    pxx = (np.abs(X[:, m_lo:m_hi]) ** 2).mean(1)
    rel = float(os.environ.get('CTF_LAM', 1e-2))
    pred_e = res_e = tot_e = 0.0
    for b0 in range(m_lo, m_hi, STEP):
        b1 = min(M, b0 + BLOCK)
        if b1 - b0 < L * 2:
            continue
        w = np.bartlett(b1 - b0 + 2)[1:-1]
        H = np.zeros((F, L), dtype=complex)
        for f0 in range(0, F, 256):
            f1 = min(F, f0 + 256)
            Xl = lagged(X[f0:f1], b0, b1)
            A = np.conj(np.transpose(Xl, (0, 2, 1))) @ Xl
            rhs = np.einsum('fml,fm->fl', np.conj(Xl), Y[f0:f1, b0:b1])
            # floor on the average t0 power keeps near-silent windows from overfitting
            lam = rel * np.maximum(np.trace(A, axis1=1, axis2=2).real / L, (b1 - b0) * pxx[f0:f1]) + 1e-10
            A = A + lam[:, None, None] * np.eye(L)[None]
            H[f0:f1] = np.linalg.solve(A, rhs[..., None])[..., 0]
            P = np.einsum('fml,fl->fm', Xl, H[f0:f1])
            pred[f0:f1, b0:b1] += P * w
            yy = Y[f0:f1, b0:b1]
            pred_e += float((np.abs(P) ** 2 * w).sum())
            res_e += float((np.abs(yy - P) ** 2 * w).sum())
            tot_e += float((np.abs(yy) ** 2 * w).sum())
            add[f0:f1, b0:b1] += np.einsum('fml,fl->fm', lagged(D[f0:f1], b0, b1), H[f0:f1]) * w
        wsum[b0:b1] += w
    if replace:
        span = np.zeros(M)
        span[act[0]:min(M, act[-1] + L)] = 1
        span = np.convolve(span, np.hanning(15) / np.hanning(15).sum(), 'same')
        new_y = (pred + add) / np.maximum(wsum, 1e-9)
        out = istft(Y * (1 - span) + new_y * span, n)
        out, nfix = limit_peaks(out, max(np.abs(y).max(), 10 ** (-1 / 20)), where=np.repeat(span[:-1], HOP)[:n] > 0)
        save(outp, out)
        print(f'{trackp}: replaced by the echo of the new t0 over {(act[-1] - act[0]) * HOP / SR:.1f} s; '
              f'explained by t0 {pred_e / max(tot_e, 1e-30) * 100:.1f}%; output peak {20 * np.log10(np.abs(out).max()):.1f} dBFS; '
              f'limited peaks {nfix}')
        return
    echo = istft(add / np.maximum(wsum, 1e-9), n)
    f = 480
    nf = n // f + 1
    env = np.sqrt(np.add.reduceat(np.concatenate([y, np.zeros(nf * f - n)]) ** 2, np.arange(0, nf * f, f)) / f)
    gate = np.convolve((env > 10 ** (-75 / 20)).astype(float), np.ones(5) / 5, 'same')
    echo *= np.repeat(gate, f)[:n]
    out, nfix = limit_peaks(y + echo, max(np.abs(y).max(), 10 ** (-1 / 20)), where=np.abs(echo) > 0)
    save(outp, out)
    print(f'{trackp}: explained by t0 {pred_e / max(tot_e, 1e-30) * 100:.1f}%; '
          f'residual {10 * np.log10(max(res_e, 1e-30) / max(tot_e, 1e-30)):.1f} dB; '
          f'output peak {20 * np.log10(np.abs(out).max()):.1f} dBFS; limited peaks {nfix}')


if __name__ == '__main__':
    main(*sys.argv[1:5], replace='--replace' in sys.argv)
