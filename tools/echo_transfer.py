"""Replaces, in an echo track (t1, t5...), the echo of the old voice with the echo of the new one.

Model: a time-varying convolutive transfer function (CTF) from t0 to the track,
    Y(f, m) ~ sum_l H_b(f, l) X(f, m - l)      (b = 4 s window, re-estimated every 2 s)
then new_track = track + ISTFT(sum_l H(f, l) D(f, m - l)), with D = STFT(new_t0 - t0).
Where the original track is digitally silent the game muted the echo, so none is added there.

With replace=True (the default of build_scene.py; a scene can set "echo": "add" for the mode above), the English voice is taken out of the echo track instead of
being predicted: over the dubbed span
    new_track = track - track_voice + ISTFT(sum_l H(f, l) V(f, m - l))
with track_voice the Demucs voice of the echo track and V = STFT(new voice alone, below 120 Hz cut: the echo of a
voice has next to nothing there, a recording may have rumble), so the sound effects the echo track carries stay.
The English voice is only taken out where t0 changed, plus the echo tail, so an English line kept in t0 keeps its
echo. Without track_voice, the span holds only the prediction from the new t0 (effects are lost).

In a window where the track holds a sound that t0 only carries faintly (an engine heard in the reverb), the fit gives
a large gain that would blow the new voice up: each window's gain, per frequency, is kept within CTF_CAP_DB (6) of
the track/t0 power ratio of the whole span.

Usage: python -I echo_transfer.py <t0.wav> <new t0.wav> <echo track.wav> <output.wav> [--replace]
           [--voice <new voice.wav> --track-voice <Demucs voice of the echo track.wav>]
Tuning (env): CTF_L lags (48), CTF_BLOCK frames per window (188 ~ 4 s), CTF_LAM regularisation (1e-2), CTF_CAP_DB (6).
"""
import os, sys, wave
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from place_dub import limit_peaks, load as load_any
import numpy as np

SR, NFFT, HOP = 48000, 4096, 1024
L = int(os.environ.get('CTF_L', 48))
BLOCK = int(os.environ.get('CTF_BLOCK', 188))
STEP = BLOCK // 2
WIN = np.hanning(NFFT + 1)[:-1]


def load(p):
    w = wave.open(p)
    x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64) / 32768
    return x.reshape(-1, w.getnchannels()).mean(1)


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


def mute_gate(y, f=480):
    """0 where the game muted the track (digital silence), 1 elsewhere, in 10 ms steps."""
    n = len(y)
    nf = n // f + 1
    env = np.sqrt(np.add.reduceat(np.concatenate([y, np.zeros(nf * f - n)]) ** 2, np.arange(0, nf * f, f)) / f)
    return np.repeat(np.convolve((env > 10 ** (-75 / 20)).astype(float), np.ones(5) / 5, 'same'), f)[:n]


def fit(a, n):
    return np.concatenate([a[:n], np.zeros(max(0, n - len(a)))])


def main(t0p, newp, trackp, outp, replace=False, voicep=None, track_voicep=None):
    t0, new, y = load(t0p), load(newp), load(trackp)
    n = len(y)
    d = new[:n] - t0[:n]
    X, Y, D = stft(t0), stft(y), stft(d)
    sep = replace and voicep and track_voicep
    if sep:
        V, TV = stft(fit(load_any(voicep), n)), stft(fit(load_any(track_voicep), n))
        f_hz = np.fft.rfftfreq(NFFT, 1 / SR)
        V *= np.clip((f_hz - 80) / 40, 0, 1)[:, None]
        vadd = np.zeros_like(Y)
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
    # reference gain: track/t0 power over the whole span, smoothed over about a third of an octave
    ratio = (np.abs(Y[:, m_lo:m_hi]) ** 2).sum(1) / np.maximum((np.abs(X[:, m_lo:m_hi]) ** 2).sum(1), 1e-20)
    k = np.arange(F)
    lo, hi = np.maximum(k - k // 12 - 1, 0), np.minimum(k + k // 12 + 2, F)
    c = np.concatenate([[0], np.cumsum(ratio)])
    cap = (c[hi] - c[lo]) / (hi - lo) * 10 ** (float(os.environ.get('CTF_CAP_DB', 6)) / 10)
    pred_e = res_e = tot_e = 0.0
    capped = 0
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
            xe = (np.abs(X[f0:f1, b0:b1]) ** 2 * w).sum(1)
            # gain on t0 itself, or of the filter alone: lags that cancel out on t0 may not on the new voice
            g = np.maximum((np.abs(P) ** 2 * w).sum(1) / np.maximum(xe, 1e-20), (np.abs(H[f0:f1]) ** 2).sum(1))
            s = np.where((g > cap[f0:f1]) & (xe > 0), np.sqrt(cap[f0:f1] / np.maximum(g, 1e-20)), 1.0)
            capped += int((s < 1).sum())
            H[f0:f1] *= s[:, None]
            P *= s[:, None]
            pred[f0:f1, b0:b1] += P * w
            yy = Y[f0:f1, b0:b1]
            pred_e += float((np.abs(P) ** 2 * w).sum())
            res_e += float((np.abs(yy - P) ** 2 * w).sum())
            tot_e += float((np.abs(yy) ** 2 * w).sum())
            add[f0:f1, b0:b1] += np.einsum('fml,fl->fm', lagged(D[f0:f1], b0, b1), H[f0:f1]) * w
            if sep:
                vadd[f0:f1, b0:b1] += np.einsum('fml,fl->fm', lagged(V[f0:f1], b0, b1), H[f0:f1]) * w
        wsum[b0:b1] += w
    print(f'{trackp}: gain capped in {capped} window-frequency cells')
    if replace:
        span = np.zeros(M)
        span[act[0]:min(M, act[-1] + L)] = 1
        span = np.convolve(span, np.hanning(15) / np.hanning(15).sum(), 'same')
        if sep:
            e = np.abs(D).sum(0)
            on = (e > 1e-3 * e.max()).astype(float)
            on = np.convolve(on, np.ones(L + 1), 'full')[:M] > 0        # plus the echo tail
            on = np.convolve(on.astype(float), np.hanning(15) / np.hanning(15).sum(), 'same')
            new_y = Y - TV * on + vadd / np.maximum(wsum, 1e-9)
        else:
            new_y = (pred + add) / np.maximum(wsum, 1e-9)
        out = istft(Y * (1 - span) + new_y * span, n) * mute_gate(y)
        out, nfix = limit_peaks(out, max(np.abs(y).max(), 10 ** (-1 / 20)), where=np.repeat(span[:-1], HOP)[:n] > 0)
        save(outp, out)
        print(f'{trackp}: voice echo replaced{" (effects kept)" if sep else " by the echo of the new t0"} over {(act[-1] - act[0]) * HOP / SR:.1f} s; '
              f'explained by t0 {pred_e / max(tot_e, 1e-30) * 100:.1f}%; output peak {20 * np.log10(np.abs(out).max()):.1f} dBFS; '
              f'limited peaks {nfix}')
        return
    echo = istft(add / np.maximum(wsum, 1e-9), n) * mute_gate(y)
    out, nfix = limit_peaks(y + echo, max(np.abs(y).max(), 10 ** (-1 / 20)), where=np.abs(echo) > 0)
    save(outp, out)
    print(f'{trackp}: explained by t0 {pred_e / max(tot_e, 1e-30) * 100:.1f}%; '
          f'residual {10 * np.log10(max(res_e, 1e-30) / max(tot_e, 1e-30)):.1f} dB; '
          f'output peak {20 * np.log10(np.abs(out).max()):.1f} dBFS; limited peaks {nfix}')


if __name__ == '__main__':
    a = sys.argv
    opt = lambda k: a[a.index(k) + 1] if k in a else None
    main(*a[1:5], replace='--replace' in a, voicep=opt('--voice'), track_voicep=opt('--track-voice'))
