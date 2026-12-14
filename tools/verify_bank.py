"""Checks a rebuilt bank: decodes each track the way the game does (a block with an overlap starts a fresh
decoder and drops the overlap; a block without one goes on with the same decoder, as a game capture shows) and compares it with the intended track. Prints overall SNR, worst block and block-join error.

Usage: python -I verify_bank.py <bank.awc> <k=intended track.wav> [...] [--dump dir]
"""
import os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from streamed_exact import read_layout, write_wav
from awc_extract import opus_packets
from rebuild_streamed import load_wav
import opus_ct as O


def decode_game(d, lay, k):
    parts, bounds, pos, dec = [], [], 0, None
    for per in lay['blocks']:
        b = per[k]
        if dec is None or b['skip']:
            dec = O.Decoder()
        pcm = dec.decode(opus_packets(d, b['data'], b['pages'] * 2048))[b['skip']:]
        bounds.append(pos)
        pos += len(pcm)
        parts.append(pcm)
    return np.concatenate(parts)[:lay['tracks'][k]['samples']], bounds


def snr(ref, x):
    e = ((ref - x) ** 2).sum()
    return 10 * np.log10(max((ref ** 2).sum(), 1e-30) / max(e, 1e-30))


def main(bank, targets, dump=None):
    d = open(bank, 'rb').read()
    lay = read_layout(d)
    for k, p in targets.items():
        x, bounds = decode_game(d, lay, k)
        ref = load_wav(p)[:len(x)].astype(np.float64)
        x = x.astype(np.float64)
        per_block = []
        for i, a in enumerate(bounds):
            b = bounds[i + 1] if i + 1 < len(bounds) else len(x)
            if (ref[a:b] ** 2).mean() > 1e-2 * 32768 ** 2 * 1e-4:
                per_block.append((snr(ref[a:b], x[a:b]), i))
        edge = [float(np.abs(ref[a:a + 240] - x[a:a + 240]).max()) / 32768 for a in bounds[1:]]
        worst = min(per_block) if per_block else (float('nan'), -1)
        print(f'track {k}: SNR {snr(ref, x):.1f} dB; worst block {worst[1]} at {worst[0]:.1f} dB; '
              f'max error at block joins {20 * np.log10(max(edge) + 1e-9):.1f} dBFS')
        if dump:
            os.makedirs(dump, exist_ok=True)
            write_wav(os.path.join(dump, f't{k}_decoded.wav'), x.astype(np.int16))


if __name__ == '__main__':
    args = [a for a in sys.argv[2:] if '=' in a]
    dump = sys.argv[sys.argv.index('--dump') + 1] if '--dump' in sys.argv else None
    main(sys.argv[1], {int(a.split('=')[0]): a.split('=', 1)[1] for a in args}, dump)
