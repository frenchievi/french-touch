"""Refines a segmented alignment from align_dub.py: per-segment offset to the sample (48 kHz),
and exact cut positions (where the next segment's offset fits better than the previous one).

Usage: python -I refine_cuts.py <align.json> <recording accompaniment.wav> <segments.json> <ref1.wav> [...]
"""
import json, subprocess, sys
import numpy as np

SR = 48000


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


def refine_offset(rec, ref, a, b, off, span=0.010):
    """Exact offset (s) over recording span [a, b], searched within +-span around off."""
    b = min(b, a + 10.0)
    x = rec[int(a * SR):int(b * SR)]
    k0 = int(round(off * SR))
    best, bk = -1e18, k0
    for k in range(k0 - int(span * SR), k0 + int(span * SR) + 1):
        y = ref[int(a * SR) + k:int(a * SR) + k + len(x)]
        if len(y) < len(x):
            continue
        c = float(np.dot(x, y)) / (np.linalg.norm(y) + 1e-12)
        if c > best:
            best, bk = c, k
    return bk / SR


def cut_point(rec, ref, lo, hi, offA, offB, win=0.25):
    """Recording time between lo and hi where offB starts explaining the signal better than offA."""
    w = int(win * SR)
    kA, kB = int(round(offA * SR)), int(round(offB * SR))
    ts, diff = [], []
    for s in range(int(lo * SR), int(hi * SR) - w, int(0.005 * SR)):
        x = rec[s:s + w]

        def score(k):
            y = ref[s + k:s + k + w]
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
