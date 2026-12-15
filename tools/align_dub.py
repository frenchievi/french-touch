"""Coarse alignment of a recording (e.g. a mixed dub with a few cuts) to the game timeline.

The recording's accompaniment (Demucs, no voice) is matched window by window against a reference
built from the game's music and SFX tracks, by whitened normalised cross-correlation. Each window
gives a score for every offset (game time - recording time); a cut in the recording shows as a jump in offset.

A quiet take (a voice over a silent room) leaves most windows without a clear match, each pointing somewhere
else. So the offsets are not taken window by window: a Viterbi path over all windows keeps one offset as long as
nothing better holds, and a jump costs JUMP, so only a jump that many windows confirm is kept. The offset only
moves forward: a take skips parts of the game, it does not replay them.

Usage: python -I align_dub.py <recording accompaniment.wav> <output.json> <ref1.wav> [ref2.wav ...]
"""
import json, subprocess, sys
import numpy as np

SR = 8000


def load(path):
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-ac', '1', '-ar', str(SR), '-f', 'f32le', '-'],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=np.float32).astype(np.float64)


def whiten(x):
    X = np.fft.rfft(x)
    return np.fft.irfft(X / np.maximum(np.abs(X), 1e-9) ** 0.7, len(x))


JUMP = 2.0        # in summed window scores; 1 to 4 all align the five chapter-1 scenes
BIN = 80          # 10 ms at SR


def scores(win, ref_w, ref_e2):
    n = len(ref_w) + len(win)
    nfft = 1 << (n - 1).bit_length()
    c = np.fft.irfft(np.fft.rfft(ref_w, nfft) * np.conj(np.fft.rfft(win, nfft)), nfft)[:len(ref_w) - len(win) + 1]
    loc = np.sqrt(np.maximum(ref_e2[len(win):] - ref_e2[:-len(win)], 1e-12))[:len(c)]
    return c / (loc * np.sqrt((win ** 2).sum()) + 1e-12)


def viterbi(E, jump):
    """E: (windows, offset bins) scores. Best path where the offset only moves forward (a take skips parts of
    the game, never replays them); staying costs nothing, moving costs jump."""
    n, k = E.shape
    ar = np.arange(k)
    acc, back = E[0].copy(), np.zeros((n, k), dtype=np.int32)
    for t in range(1, n):
        run = np.maximum.accumulate(acc)
        arg = np.maximum.accumulate(np.where(acc >= run, ar, 0))
        cand = np.r_[-np.inf, run[:-1]] - jump        # best bin strictly below each bin
        moved = cand > acc
        back[t] = np.where(moved, np.r_[0, arg[:-1]], ar)
        acc = np.where(moved, cand, acc) + E[t]
    path = [int(np.argmax(acc))]
    for t in range(n - 1, 0, -1):
        path.append(int(back[t, path[-1]]))
    return path[::-1]


def main(rec_path, out_path, refs, win_s=3.0, hop_s=0.5):
    rec = load(rec_path)
    ref = sum(load(r) for r in refs)
    rec_w, ref_w = whiten(rec), whiten(ref)
    ref_e2 = np.concatenate([[0], np.cumsum(ref_w ** 2)])
    W, H = int(win_s * SR), int(hop_s * SR)
    # offsets from -len(rec) to +len(ref), in BIN steps, so every window scores the same offset grid
    lo = -(len(rec_w) // BIN + 1)
    nb = len(ref_w) // BIN - lo + 1
    starts, E, peaks = [], [], []
    for s in range(0, len(rec_w) - W, H):
        if np.sqrt((rec[s:s + W] ** 2).mean()) < 1e-4:
            continue
        sc = scores(rec_w[s:s + W], ref_w, ref_e2)
        m = len(sc) // BIN
        pooled = np.zeros(nb)
        b0 = -s // BIN - lo         # offset bin of game position 0 for this window
        pooled[max(b0, 0):b0 + m] = sc[:m * BIN].reshape(m, BIN).max(1)[max(-b0, 0):nb - b0]
        starts.append(s)
        E.append(pooled)
        i = int(np.argmax(sc))
        peaks.append((i, float(sc[i]), float(sc[i] / max(np.median(np.abs(sc)), 1e-9))))
    E = np.array(E)
    path = viterbi(E, JUMP)
    rows = []
    for s, b, e, (i, sc, ratio) in zip(starts, path, E, peaks):
        # fine offset: the window's own peak if it falls in the chosen bin, else the bin centre
        off = (i - s) / SR if abs((i - s) // BIN - (b + lo)) <= 1 else ((b + lo) * BIN + BIN // 2) / SR
        rows.append(dict(rec_t=s / SR, game_t=s / SR + off, offset=off, score=float(e[b]), ratio=ratio))
    json.dump(dict(win_s=win_s, hop_s=hop_s, rows=rows), open(out_path, 'w'), indent=1)
    for r in rows:
        print(f"rec {r['rec_t']:6.1f}s -> game {r['game_t']:7.2f}s  offset {r['offset']:+8.3f}s  score {r['score']:.2f}  sharpness {r['ratio']:5.1f}")


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
