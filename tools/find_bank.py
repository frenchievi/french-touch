"""Finds which streamed bank of an archive a recording was made over, without an in-game capture.

    python -I tools/find_bank.py <recording> --game "<game folder>" --rpf pack/story000/story000.rpf
           --index <index dir> [--work work] [--top 5]

The recording's accompaniment (Demucs, no voice) is cut into CHUNK_S pieces, each one is matched against the mix of
every bank of the index (whitened cross-correlation at RATE Hz), and the pieces' scores are summed at equal offset:
in the right bank they all point to the same place, in a wrong one their best matches fall anywhere. A bank's score
is how far that sum's peak stands above its noise (robust z). Banks are decoded in memory; the archive is only read.

The index is streamed.csv, made by index_audio.py then index_streamed.py on the archive. A run reads every streamed
bank: about 15 to 25 minutes for story000. On the six chapter-1 recordings the right bank comes first, from barely
(a quiet room with no music track) to 9 times above the next one; under MARGIN the result is only a short list, to check by aligning the recording on each.

It needs the game's sound under the voices, over at least about 20 s: a single short line, or a voice-only file,
cannot be found this way.
"""
import argparse, csv, os, sys, time, zlib
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import streamed_exact as S
from align_dub import whiten
from place_dub import load
from build_scene import demucs

RATE = 4000
CHUNK_S = 15
MARGIN = 1.5


def down(x):
    q = 48000 // RATE
    m = len(x) // q
    return np.fft.irfft(np.fft.rfft(x)[:m // 2 + 1], m) / q


def bank_score(mix, chunks, span):
    b = whiten(down(mix))
    ch = len(chunks[0][1])
    if len(b) < ch:
        return 0.0
    e2 = np.concatenate([[0], np.cumsum(b ** 2)])
    nfft = 1 << (len(b) + ch - 1).bit_length()
    B = np.fft.rfft(b, nfft)
    loc = np.sqrt(np.maximum(e2[ch:] - e2[:-ch], 1e-12))
    tot = np.zeros(len(b) + span)               # index: offset (bank - recording) + span
    for st, c in chunks:
        cc = np.fft.irfft(B * np.conj(np.fft.rfft(c, nfft)), nfft)[:len(b) - ch + 1]
        tot[span - st:span - st + len(cc)] += cc / (loc[:len(cc)] * np.sqrt((c ** 2).sum()) + 1e-12)
    cov = tot[tot != 0]
    if len(cov) < 100:
        return 0.0
    med = np.median(cov)
    return float((tot.max() - med) / (np.median(np.abs(cov - med)) * 1.4826 + 1e-12))


def search(accomp, rpf, index, top=5):
    rw = whiten(down(load(accomp)))
    ch = CHUNK_S * RATE
    if len(rw) < ch:
        ch = len(rw)
    chunks = [(s, rw[s:s + ch]) for s in range(0, len(rw) - ch + 1, max(ch // 2, 1)) if np.abs(rw[s:s + ch]).max() > 0]
    span = chunks[-1][0] + ch
    rows = list(csv.DictReader(open(os.path.join(index, 'streamed.csv'))))
    found, t0 = [], time.time()
    with open(rpf, 'rb') as f:
        for i, r in enumerate(rows):
            off, size = int(r['awc_off']), int(r['bank_size'])
            f.seek(off)
            d = f.read(size)
            try:
                lay = S.read_layout(d)
                mix = sum(S.decode_track(d, lay, k)[0].astype(np.float64) for k in range(len(lay['tracks']))) / 32768
            except Exception:
                continue
            found.append((bank_score(mix, chunks, span), off, size, zlib.crc32(d), r))
            if i % 100 == 99:
                print(f'{i + 1}/{len(rows)} banks, {time.time() - t0:.0f} s', flush=True)
    found.sort(key=lambda x: -x[0])
    return found[:top]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('recording')
    ap.add_argument('--game', required=True, help='game folder (the one that contains pack/)')
    ap.add_argument('--rpf', default='pack/story000/story000.rpf')
    ap.add_argument('--index', required=True, help='folder with the streamed.csv of that archive')
    ap.add_argument('--work', default='work')
    ap.add_argument('--top', type=int, default=5)
    a = ap.parse_args()
    accomp = os.path.join(demucs(a.recording, os.path.join(a.work, 'find_bank')), 'no_vocals.wav')
    best = search(accomp, os.path.join(a.game, a.rpf), a.index, a.top)
    print('\nscore  bank_offset   bank_size  bank_crc32  tracks  seconds')
    for z, off, size, crc, r in best:
        print(f'{z:5.1f}  {off:#011x}  {size:10d}  {crc:08x}  {r["n_tracks"]:>6}  {float(r["seconds"]):7.1f}')
    if len(best) > 1 and best[0][0] >= MARGIN * best[1][0]:
        print(f'\nclear match: "rpf": "{a.rpf}", "bank_offset": "{best[0][1]:#x}", "bank_size": {best[0][2]}, '
              f'"bank_crc32": "{best[0][3]:08x}"')
    else:
        print(f'\nno clear winner (under {MARGIN}x the next one): align the recording on each of the first banks, '
              'or find the bank with a capture (docs/CAPTURE.md)')


if __name__ == '__main__':
    main()
