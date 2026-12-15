"""Refines a segmented alignment from align_dub.py: per-segment offset to the sample (48 kHz),
and exact cut positions (where the next segment's offset fits better than the previous one).

Usage: python -I refine_cuts.py <align.json> <recording accompaniment.wav> <segments.json> <ref1.wav> [...]
"""
import json, subprocess, sys
import numpy as np

SR = 48000
MIN_PEAK = 5.0


def load(path, sr=SR):
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-ac', '1', '-ar', str(sr), '-f', 'f32le', '-'],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=np.float32).astype(np.float64)


def segments(rows, tol=0.05):
    segs = []
    for r in rows:
        if segs and abs(r['offset'] - segs[-1]['offset']) < tol:
            segs[-1]['last'] = r['rec_t']
            segs[-1]['n'] += 1
        else:
            segs.append(dict(offset=r['offset'], first=r['rec_t'], last=r['rec_t'], n=1))
    return [s for s in segs if s['n'] >= 3]


def chunk_offset(rec, ref, a, b, off, span):
    k0, S = int(round(off * SR)), int(span * SR)
    i, j = int(a * SR), min(int(b * SR), len(rec), len(ref) - k0 - S)
    lo = max(i + k0 - S, 0)
    i = lo - k0 + S
    if j - i < SR:
        return None
    x, y = rec[i:j], ref[lo:j + k0 + S]
    n = 1 << (len(y) + len(x)).bit_length()
    R = np.fft.rfft(y, n) * np.conj(np.fft.rfft(x, n))
    # phase-weighted cross-correlation: a sharp peak even when low-frequency rumble dominates
    c = np.fft.irfft(R / np.maximum(np.abs(R), 1e-20) ** 0.7, n)[:2 * S + 1]
    m = int(np.argmax(c))
    return (lo - i + m) / SR, float((c[m] - np.median(c)) / (np.std(c) + 1e-20))


def refine_offset(rec, ref, a, b, off, span=0.030, chunk=6.0):
    """Exact offset (s) over recording span [a, b], searched within +-span around off: the median of the offsets
    found on chunk-second pieces with a clear peak (MIN_PEAK standard deviations), so a piece with nothing to match
or fooled by a repeating sound (an engine) does not count."""
    found = [chunk_offset(rec, ref, t, min(t + chunk, b), off, span) for t in np.arange(a, max(b - chunk / 2, a + 1e-9), chunk)]
    found = [f for f in found if f is not None]
    clear = [o for o, p in found if p >= MIN_PEAK] or [o for o, p in found]
    return float(np.median(clear)) if clear else off


def cut_point(rec, ref, lo, hi, offA, offB, win=0.25):
    """Recording time between lo and hi where offB starts explaining the signal better than offA."""
    w = int(win * SR)
    kA, kB = int(round(offA * SR)), int(round(offB * SR))
    ts, diff = [], []
    for s in range(int(lo * SR), int(hi * SR) - w, int(0.005 * SR)):
        x = rec[s:s + w]

        def score(k):
            y = ref[max(s + k, 0):s + k + w]
            if len(y) < w:      # this offset points outside the game audio
                return -1.0
            return float(np.dot(x, y)) / (np.linalg.norm(x) * np.linalg.norm(y) + 1e-12)
        ts.append(s / SR)
        diff.append(score(kB) - score(kA))
    cs = np.concatenate([[0], np.cumsum(diff)])
    gain = [-cs[i] + (cs[-1] - cs[i]) for i in range(len(diff) + 1)]
    i = int(np.argmax(gain))
    return (ts[i] if i < len(ts) else hi) + win / 2


def main(align_json, rec_path, out_path, refs):
    rows = json.load(open(align_json))['rows']
    rec = load(rec_path)
    ref = sum(load(r) for r in refs)
    segs = segments(rows)
    for s in segs:
        s['offset'] = refine_offset(rec, ref, s['first'], s['last'] + 3.0, s['offset'])
    for A, B in zip(segs, segs[1:]):
        A['rec_end'] = B['rec_start'] = cut_point(rec, ref, A['last'], B['first'] + 3.0, A['offset'], B['offset'])
    segs[0]['rec_start'] = 0.0
    segs[-1]['rec_end'] = len(rec) / SR
    out = [dict(rec_start=round(s['rec_start'], 4), rec_end=round(s['rec_end'], 4), offset=round(s['offset'], 6),
                game_start=round(s['rec_start'] + s['offset'], 4), game_end=round(s['rec_end'] + s['offset'], 4)) for s in segs]
    json.dump(out, open(out_path, 'w'), indent=1)
    for s in out:
        print(f"rec {s['rec_start']:7.3f} -> {s['rec_end']:7.3f} s   offset {s['offset']:+.6f} s   game {s['game_start']:8.3f} -> {s['game_end']:8.3f} s")


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:])
