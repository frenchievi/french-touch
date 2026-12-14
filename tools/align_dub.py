"""Coarse alignment of a recording (e.g. a mixed dub with a few cuts) to the game timeline.

The recording's accompaniment (Demucs, no voice) is matched window by window against a reference
built from the game's music and SFX tracks, by whitened normalised cross-correlation. Each window
gives an offset (game time - recording time); a cut in the recording shows as a jump in offset.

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


def best_offset(win, ref_w, ref_e2):
    n = len(ref_w) + len(win)
    nfft = 1 << (n - 1).bit_length()
    c = np.fft.irfft(np.fft.rfft(ref_w, nfft) * np.conj(np.fft.rfft(win, nfft)), nfft)[:len(ref_w) - len(win) + 1]
    loc = np.sqrt(np.maximum(ref_e2[len(win):] - ref_e2[:-len(win)], 1e-12))[:len(c)]
    score = c / (loc * np.sqrt((win ** 2).sum()) + 1e-12)
    i = int(np.argmax(score))
    return i, float(score[i]), float(score[i] / max(np.median(np.abs(score)), 1e-9))


def main(rec_path, out_path, refs, win_s=3.0, hop_s=0.5):
    rec = load(rec_path)
    ref = sum(load(r) for r in refs)
    rec_w, ref_w = whiten(rec), whiten(ref)
    ref_e2 = np.concatenate([[0], np.cumsum(ref_w ** 2)])
    W, H = int(win_s * SR), int(hop_s * SR)
    rows = []
    for s in range(0, len(rec_w) - W, H):
        if np.sqrt((rec[s:s + W] ** 2).mean()) < 1e-4:
            continue
        i, sc, ratio = best_offset(rec_w[s:s + W], ref_w, ref_e2)
        rows.append(dict(rec_t=s / SR, game_t=i / SR, offset=(i - s) / SR, score=sc, ratio=ratio))
    json.dump(dict(win_s=win_s, hop_s=hop_s, rows=rows), open(out_path, 'w'), indent=1)
    for r in rows:
        print(f"rec {r['rec_t']:6.1f}s -> game {r['game_t']:7.2f}s  offset {r['offset']:+8.3f}s  score {r['score']:.2f}  sharpness {r['ratio']:5.1f}")


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
