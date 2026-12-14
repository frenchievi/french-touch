"""Reduces game music/SFX left in a dub voice that Demucs separated from a mixed recording,
using the exact game tracks as references. Experimental: only used when a scene sets "leak_refs".

Per ~8 s window and frequency: V(f, m) ~ sum_r sum_l H_r(f, l) R_r(f, m - l), l in [-LAG, LAG].
The prediction only drives an attenuation mask, so no energy is ever added.
Tuning (env): LEAK_LAG (2 frames), LEAK_BLOCK (375 frames), LEAK_GMIN (0.25), LEAK_ALPHA (1.0).
"""
import os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from echo_transfer import stft, istft

LAG = int(os.environ.get('LEAK_LAG', 2))
BLOCK = int(os.environ.get('LEAK_BLOCK', 375))
GMIN = float(os.environ.get('LEAK_GMIN', 0.25))
ALPHA = float(os.environ.get('LEAK_ALPHA', 1.0))


def shifted(X, m0, m1, lags):
    """(F, m1 - m0, len(lags)): X[f, m - l]."""
    F, M = X.shape
    out = np.zeros((F, m1 - m0, len(lags)), dtype=complex)
    for j, l in enumerate(lags):
        a, b = m0 - l, m1 - l
        lo, hi = max(a, 0), min(b, M)
        if hi > lo:
            out[:, lo - a:hi - a, j] = X[:, lo:hi]
    return out


def cancel(voice, refs, active=None, lam_rel=1e-2):
    """Returns (cleaned voice, share of energy removed)."""
    n = len(voice)
    V = stft(voice)
    Rs = [stft(r[:n]) for r in refs]
    F, M = V.shape
    lags = list(range(-LAG, LAG + 1))
    act = np.nonzero(np.abs(V).sum(0) > 1e-6)[0]
    if not len(act):
        return voice, 0.0
    P, wsum = np.zeros_like(V), np.zeros(M)
    step = BLOCK // 2
    for b0 in range(max(0, act[0] - step), min(M, act[-1] + 1), step):
        b1 = min(M, b0 + BLOCK)
        if b1 - b0 < 4 * len(lags):
            continue
        w = np.bartlett(b1 - b0 + 2)[1:-1]
        for f0 in range(0, F, 256):
            f1 = min(F, f0 + 256)
            X = np.concatenate([shifted(R[f0:f1], b0, b1, lags) for R in Rs], axis=2)
            A = np.conj(np.transpose(X, (0, 2, 1))) @ X
            lam = lam_rel * np.trace(A, axis1=1, axis2=2).real / X.shape[2] + 1e-10
            A = A + lam[:, None, None] * np.eye(X.shape[2])[None]
            rhs = np.einsum('fmk,fm->fk', np.conj(X), V[f0:f1, b0:b1])
            H = np.linalg.solve(A, rhs[..., None])[..., 0]
            P[f0:f1, b0:b1] += np.einsum('fmk,fk->fm', X, H) * w
        wsum[b0:b1] += w
    P = P / np.maximum(wsum, 1e-9)
    G = np.clip(np.abs(V - ALPHA * P) / np.maximum(np.abs(V), 1e-12), GMIN, 1.0)
    out = istft(G * V, n)
    if active is not None:
        out = active * out + (1 - active) * voice
    return out, float(((voice - out) ** 2).sum() / max((voice ** 2).sum(), 1e-30))
